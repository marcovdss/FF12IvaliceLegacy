from __future__ import annotations

import ctypes
import hashlib
import json
import os
import random
import struct
import tempfile
import time
import unittest
import zlib
from pathlib import Path

from coop_native_support import native_test
from test_coop_input_service import fresh_test_dll

u8, u32, u64, f64 = ctypes.c_uint8, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_double
P = ctypes.POINTER
GAME = os.environ.get('IVALICE_LEGACY_GAME')
VBF = str(Path(GAME) / 'FFXII_TZA.vbf') if GAME else None
NEED_GAME = unittest.skipUnless(VBF and Path(VBF).is_file(), 'set IVALICE_LEGACY_GAME to the game folder')


class View(ctypes.Structure):
    _fields_ = [('name', ctypes.c_char * 16), ('eye', f64 * 3), ('target', f64 * 3), ('fov_deg', f64),
                ('near_z', f64), ('far_z', f64)]


class Info(ctypes.Structure):
    _fields_ = [(n, u32) for n in ('code', 'detail', 'sub', 'index', 'ms', 'files', 'size', 'draws', 'materials',
                                   'textures', 'culled', 'cut_triangles', 'polls', 'reserved', 'ps2_state',
                                   'ps2_objects', 'ps2_joined', 'ps2_alt', 'ps2_refused', 'pad')] + \
               [(n, u64) for n in ('bytes_read', 'bytes_out', 'peak')]


class PackStatus(ctypes.Structure):
    _fields_ = [(n, u32) for n in ('state', 'gen', 'why', 'detail', 'ms', 'size', 'draws', 'textures', 'texture_bytes',
                                   'camera_source')] + [('map', ctypes.c_char * 16)]


class PackCounters(ctypes.Structure):
    _fields_ = [(n, u64) for n in ('wanted', 'dropped', 'started', 'loaded', 'refused', 'discarded', 'freed')]


class BuildView(ctypes.Structure):
    _fields_ = [(n, u32) for n in ('source', 'code', 'detail', 'sub', 'index', 'ms', 'files', 'reused', 'kept')] + \
        [('bytes_read', u64)]


SIG = {
    'ILCT_MbInflate': ([ctypes.c_char_p, u32, ctypes.c_void_p, u32, P(u32)], u32),
    'ILCT_MbAdler': ([ctypes.c_char_p, u32], u32),
    'ILCT_MbMd5': ([ctypes.c_char_p, u32, ctypes.c_void_p], None),
    'ILCT_MbVbfRead': ([ctypes.c_wchar_p, ctypes.c_char_p, u64, u64, ctypes.c_void_p, u64, P(u64), P(u32)], u32),
    'ILCT_MbClusterParse': ([ctypes.c_char_p, u64, u64, u32, P(u64)], u32),
    'ILCT_MbSceneLoad': ([ctypes.c_char_p, u64, P(u32)], u32),
    'ILCT_MbBuild': ([ctypes.c_wchar_p, ctypes.c_char_p, ctypes.c_char_p, u32, u32, P(f64), u32, P(View), u32,
                      ctypes.c_char_p, u32, ctypes.c_void_p, u32, P(Info)], u32),
    'ILCT_MbBuildEx': ([ctypes.c_wchar_p, ctypes.c_char_p, ctypes.c_char_p, u32, u32, P(f64), u32, P(View), u32,
                        ctypes.c_char_p, u32, ctypes.c_char_p, u32, ctypes.c_void_p, u32, P(Info)], u32),
    'ILCT_MbBuildZone': ([ctypes.c_wchar_p, ctypes.c_char_p, ctypes.c_void_p, u32, P(Info)], u32),
    'ILCT_MbBuildZoneAt': ([ctypes.c_wchar_p, u32, ctypes.c_void_p, u32, P(Info)], u32),
    'ILCT_MbZoneCount': ([], u32),
    'ILCT_MbZoneRow': ([u32, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, P(u32)], u32),
    'ILCT_MbZoneOfLocation': ([u32], ctypes.c_int32),
    'ILCT_MbPs2Objects': ([ctypes.c_char_p, u64, P(u32), u32], u32),
    'ILCT_MbInfoSize': ([], u32),
    'ILCT_MbFault': ([u64, u8, u32], None),
    'ILCT_BdParse': ([ctypes.c_char_p, u32, ctypes.c_char_p, u32, ctypes.c_void_p], u32),
    'ILCT_MbPackReset': ([], None), 'ILCT_MbPackWant': ([u32], None), 'ILCT_MbPackDrop': ([], None),
    'ILCT_MbPackTake': ([u32, ctypes.c_void_p], u32), 'ILCT_MbPackBuildStatus': ([P(BuildView)], None),
    'ILCT_BdPackRoot': ([ctypes.c_wchar_p], None), 'ILCT_BdPackInline': ([ctypes.c_int32], None),
    'ILCT_BdPackStep': ([u64], None), 'ILCT_BdPackWanted': ([], u32), 'ILCT_BdPackResident': ([], u32),
    'ILCT_BdPackBusy': ([], u32), 'ILCT_BdPackStatus': ([P(PackStatus)], None),
    'ILCT_BdPackStats': ([P(PackCounters)], None),
    'ILCT_MbGuardedBuild': ([ctypes.c_wchar_p, ctypes.c_char_p, u32, P(u32)], ctypes.c_int32),
    'ILCT_MbFaultStage': ([u32], None), 'ILCT_MbGuardFilter': ([u64], u32), 'ILCT_MbForgetIndex': ([], None),
    'ILCT_MbIndexCached': ([], u32), 'ILCT_MbGuardBoth': ([], u32), 'ILCT_MbOwnCode': ([], u64),
    'ILCT_MbTrace': ([u32], None), 'ILCT_MbTracedNames': ([ctypes.c_wchar_p, ctypes.c_void_p, u32], u32),
}

(BD_OK, BD_SPEC, BD_ARCHIVE, BD_FILE, BD_READ, BD_FILE_SIZE, BD_SCENE, BD_TEXTURE_PATH, BD_TEXTURE, BD_TABLE,
 BD_SHADER, BD_GEOMETRY, BD_LIMIT, BD_BUDGET, BD_MEMORY, BD_CANCELLED) = range(16)
RD_OK, RD_OPEN, RD_IO, RD_HEADER, RD_BLOCK, RD_RANGE = range(6)
PS_IDLE, PS_READING, PS_READY, PS_FAILED = range(4)
PW_NO_ZONE, PW_BUILD = 8, 10
BD_BUSY, BD_FAULT, BD_GUARD = 16, 17, 18
G_RETURNED, G_FAULTED = 0, 1
KEEP_MS = 120000
IN_OK, IN_OUTPUT = 0, 7
PACK_MAX = 50 << 20
RBN1009_CUT = (63.6, 0.03, 42.2, 67.2, 1.6, 45.8)
MENU = ('menu', (65.948, 1.820, 45.809), (61.069, 0.780, 45.468), 56.0, 0.1, 200.0)
BAR = ('bar', (67.2, 1.6, 46.2), (61.0, 1.5, 44.6), 46.0, 0.1, 200.0)

# The offline extractor's packs (stock VBF, Steam depot 595521 build 4484113): map, folder, options -> SHA-256.
REFERENCE = [
    ('rbn1009', 'rbn10/rbn1009', dict(max_tex=1024, cuts=[RBN1009_CUT], views=[BAR, MENU]),
     'bc62dbe95896c674e9bc6c277a5844e1a903e1ab4ac6c9402bb81d0068938260'),
    ('grm0118', 'grm01/grm0118', dict(max_tex=1024), '1b1266649c51eaec5d8662cac0e89b11f60d585f16f22b1bf14906f1f8e78720'),
    ('dst0101', 'dst01/dst0101', dict(max_tex=1024), 'cde622038a50784f517d3c45565ac1fe984049741d9f295f313a15bfda58b962'),
    ('pla0102', 'pla01/pla0102', dict(max_tex=1024), 'f224db71824d87a857de0fa3f322e55c0862d6a2f5807c2146349b62589a96ab'),
    ('byu2001', 'byu20/byu2001', dict(max_tex=512), '7cff8d5683a2ebcb29596eee92e0b485c34903f470e10090b100450a6887198d'),
    ('rbn1009', 'rbn10/rbn1009', dict(max_tex=1024, cuts=[RBN1009_CUT], views=[BAR, MENU], cull='menu'),
     '921d21ef442d97fbc236485976d2eecedea8f517c7ea523c319e551c14b24c4f'),
    ('grm0118', 'grm01/grm0118', dict(max_tex=512, bgnpc=False, cull='wide,scene_persp',
                                      views=[('wide', (20.5, 3.0, 10.0), (25.0, 1.0, 30.0), 70.0, 0.2, 500.0)]),
     'bd5c2f7e5cab6eb79afb860f23d9db8bcad673808c6ea8e24e705a7cfe7ff298'),
]
RBN1009_PACK = REFERENCE[0][3]

ZONE_REFERENCE = {
    'alc0101': ('35d266e4161d39ce7dd11f382e1a98be8a534bc96cb396e77ca978032a07daaf', 34092496),
    'alc2001': ('9eb5903a6772868cc581e5681546d4ff43a6e135da0a269dffff9c1e7816fa67', 19190800),
    'alc1004': ('2f25f1ca123a68d78e130b5b65496fdbb5aa07a71a371f0f61e6019dbea677de', 33245536),
    'alc0203': ('c1d0d18316939949fb98d36e1b5c5ff7b978c685b0c11b6f18315f4a7b8010a3', 34809504),
    'ald0101': ('29be85319c59921d09810f776a7739c8953ee5488d8332a2a3af6f5f1013bb53', 40255024),
    'asp0101': ('01ff5169916e5a2f7c07b7f90c0b247428fe4a5b89e53bf98120dc62af2f3e98', 45652224),
    'bds0101': ('4853fdd256c87a07a390bf4bc98cfe6b9f4b3cc865b592cdaa3b80fb25c4eaef', 43911664),
    'bhm0104': ('c0d271b1f90432796c8dfa124031cf5ef94782196cd038a01df5a5e05987f876', 33670976),
    'bog0111': ('1dfd9b307f079e5c660fa5ff8e7883126652003c88e1ddd9dc0486b2ce777297', 20198048),
    'bul0301': ('87e348fd8d35e59a74caf728647562d68e6eb7c506c4e88a9c7a61b3fd3f3789', 50515840),
    'bul0101': ('f61e01fbc78f5a20874e2585f259747f2f001b1c558d74bddcc8b9207187fd91', 28517280),
    'byu0104': ('3da428d74104df955d83a620b90887f01dbb5c6599bb3907a29601de02bbe0fc', 40372480),
    'byu2001': ('9f011af774e5400399b8831e5389a9eeb6c1534577e1403a0323ce9ef8cac747', 36901376),
    'byu1008': ('091c12cb4986945ec2b4a6b3169b40eef69bff2b1abea2d6654194933bda8476', 31053568),
    'dor0101': ('076afad410f53f6b1d45d5e8ae336834022bbb8775022f90ceccfab3f9f1e158', 38213312),
    'dst0101': ('129deb7482c93ee2f5260a0d6919e8298dfbab02a4b36294fc7d754478123133', 25086096),
    'dst0105': ('5f2f3e16eb2ca40139e86bb88d86a0dc539bc62b1dfe8dd3b5294729434cdc79', 27290144),
    'ene0102': ('bcda29a9cdec40011653512cbd5e2bcf060791c91ad1daa1b787fb44f668435f', 37012048),
    'enw0102': ('48ed7f31a99e902d6d7e21a4437e3ab4c0895ffe0bccfc0be356705bfaca3aae', 30114048),
    'fon0102': ('475e86cdb25507c90f825ac96b622e374ad3368691b0e766074c35c5c4feda2a', 20796176),
    'frs0106': ('4d54e9f27bff5cd5dc1651a9087e2b6edf6154a6ff8a41d3fe23b776dd8de116', 19496832),
    'gil0201': ('57903c32351de04d223df93b3b12d46f043d737bfe38717ff4cad07d47978469', 33130240),
    'gil0302': ('84d02b7192232311ba6ed65375aaf7d3c274e6917b435ac59c5ef65a154496a3', 17227792),
    'glf0102': ('dc1dbcbad097621738e1051fc7f24d41771bfb46739ab2eb1cd97e81c98231de', 40416672),
    'gol0101': ('51cfd095e299b468b11114b4bac8cafbc3fef831039d3e4d074753a90b22d1eb', 22134560),
    'grm0118': ('1ddce2b3447b28fb8db03c0fa9f5a95a383b5e0b1d39ee15b3226df188bf5aec', 31023056),
    'hne0104': ('98d1af7f9aacf432d8ee09d762bc9623863d0747ff9981df93508c4311213f7c', 20353216),
    'lus0103': ('fb7b6718278b6104dc80f87110e1780d8ddd706ec70efcffd37f6d1ec04e1e38', 23465488),
    'mfr0101': ('e4f529815cec02e4fb175fb791c96d7ef5e7badd826108495fec7e2220d2e521', 23750480),
    'mic0102': ('617655a8e6fec1ebf2a39c4fbdcf63a7a7ee2fe5b1121df50cd308dbbfcc43a0', 25769776),
    'mnt0109': ('4f5fb74c7452a1cb67e82059150d24f3afcb01468908dcc171c7b794a456ecaa', 22476720),
    'mrm0101': ('abff5f7ed5ee2c2fc1a3f741383c086cba0d6c65a5eb3489873daf0942c17acb', 30417872),
    'nac0102': ('6fb9bd5ccf5183915cb65b2a03aaa82dd4233f2a3e7a830fed5653dec41db752', 29963280),
    'naf0101': ('597c1461370c7b02c2a723d4a680b52ee0d6993b7649dc687e8f2c640d4bb270', 50892544),
    'nal0101': ('5ef0d50564a6a4f631848380bcb588eea41e3960fa092cc92979a9b2f8869b48', 22382736),
    'ous0101': ('5f205360d36e5464e700c3c411882d90b6252fd008b5302bcb2374c4a7d8ec01', 12587616),
    'ozm0101': ('690e8aa9b15b5c9d47081b9f5cb43659a47425d19b8b179bf3eb8c1cea730398', 39952224),
    'pbc0102': ('25dd770c8ca92a24a6335c3ec5d4bd565896547673b1fa4606a0c4e5ece10a10', 30759584),
    'pla0102': ('0609eda3becab9708cd125c8fe43a03681518410a72f7ee957b616b3ee58b9eb', 20615264),
    'rbl0101': ('1729ae8d593b99bda0c3b0050ff8de84bcac084e7e38ce5c9de4ae112b3f183f', 19862608),
    'rbl0125': ('459365a31e3e2b2feb8994d155813f2136e21af8b6e424d41d688c912f9cc993', 23128032),
    'rbn0201': ('0f9f05fb8eeb4a5227e883cd5e54cce12d40b3c94e00cee47fd0743a7e94f260', 31273584),
    'rbn2001': ('9a3c25c1fe63a050461af355af639719606c4e96c58b4c2d96a1725986177336', 51758608),
    'rbn1008': ('ac329d30ff5e8d64b39e35057854a69a7c03071686cf36ce65ec77e626fb779d', 32569776),
    'rbn1009': ('341e18664aebadf894e67fe5705075fc0a094d270e33a81820f354e48aafe44c', 37191536),
    'rbn1003': ('720aa5eaf6be71851fd6bb7dac040a28f13816f5a2b01f3e26c3fd134261b963', 27444432),
    'rrp0103': ('2faa27e627af34e6ffa76384ca8dd644bbe2809e51807e884ed033281cf83c8c', 24306496),
    'rsn0102': ('7dd243c668f41dbec3a7cb036adcd51747110a8158d22b8fe3baa1d06bfdf9a9', 45046896),
    'rui0105': ('dda648b54c4cfd9e30f13ecbd64a3c7f00538f4db1527b7466ac414530de12fe', 41282416),
    'rwf0106': ('4198b5a8484c5c92a09e370aa10cea7f7f8fa59535d9af2abd1acf5024bcfc48', 38907040),
    'rwg0201': ('87adf3a216beebe72b824da08f06124775c69db9a97fe37ee9c97ae890b99197', 27209200),
    'rwg0101': ('862bed5da7de2f2a1056d4c302eda979e5b86a72b99d9d1d49d14526d938f839', 35714992),
    'sav0103': ('0ec9143b0b339a1cf217b6ce7b2adbd55411550533b2322b9cdb4d94bba44665', 39078384),
    'sav0203': ('588d1d021ac4be7f66f942548ed17919d062178fa17ce8fe9030ee35de67fc48', 28836864),
    'slm0101': ('16ea9678b74d776c6e643858678b0dc5cef4b28788553f24017d23fef3277065', 43516720),
    'slm1001': ('a4249543c18dba4dc319cee6a3856f53f9e231cb7e6447fa757f1d8bdc51f6f9', 28315120),
    'srb0108': ('d6f4c235ac7d833369fac36e7d9d2901c57e4fcaabc6ae7b299587b332debd12', 27000528),
    'var0103': ('1cb8f7d62fb32619a9c29d51bad09e8e0851a3575232f246483cd35d51646c65', 39926640),
    'var2001': ('68301fc0bd9e2a0d0b1d1ea99e3c01d64d320806d6b60f73e36a67146dc66e16', 51007488),
    'var1004': ('6e91d136fc9e0f43e868fef500142a85e30367608d456ffaec07a7cbaa66f156', 30426016),
    'vic0101': ('b2be3f0b4e63970abfc26953c9ab590589bd058b4ef485916abada58e16ee0e7', 37787568),
    'wdl0101': ('2ae5b2d3ab71fe444fd12e4295ac4cfa0f830adf364a05db1dfd4f7724d6c0b3', 17109440),
    'ztc0102': ('de31aa00fadb9363cc3809d29a8f0d9f94b385152a129464785326453bddde04', 22898720),
}
RBN1009_V2, RBN1009_V2_SIZE = ZONE_REFERENCE['rbn1009']
LOC_RBN1009, LOC_RBN1008, NO_ZONE_LOCATION = 304, 302, 7
# Game place and character names that must not appear in the zone table or these tests (case-insensitive).
PROPER_NOUNS = ('Tomaj', 'Sandsea', 'Rabanastre', 'Lowtown', 'Dalan', 'Clan Hall', 'Clanhall', 'Muthru', 'Migelo',
                'Archades', 'Tsenoble', 'Charlotte', 'Draklor', 'Bhujerba', 'Lhusu', 'Cloudborne', 'Balfonheim',
                'Whitecap', 'Nalbina', 'Estersand', 'Westersand', 'Giza', 'Nomad', 'Ozmone', 'Golmore', 'Jahara',
                'Eruyt', 'Salikawood', 'Feywood', 'Giruvegan', 'Garamsythe', 'Barheim', 'Raithwall', 'Ridorana',
                'Pharos', 'Subterra', 'Penumbra', 'Mosphoran', 'Paramina', 'Tchita', 'Cerobi', 'Phon', 'Mt Bur',
                'Omisace', 'Nabudis', 'Nabreus', 'Sochen', 'Zertinan', 'Henne', 'Miriam', 'Bahamut', 'Leviathan',
                'Ogir', 'Yensa', 'Aerodrome', 'Sandsea', 'Great Crystal', 'Stockade', 'Valley of the Dead')
# end of the list
ZONES_JSON = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'tools' / 'backdrop_zones.json'


def bind(d):
    for name, (args, res) in SIG.items():
        fn = getattr(d, name)
        fn.argtypes, fn.restype = args, res
    return d


# ---- the PS2 map pack (.mpk) object table, as the extractor reads it: the oracle for the builder's reader ------------
def ps2_objects(data):
    try:
        n = struct.unpack_from('<I', data, 0)[0]
        if not 0 < n <= 64 or 4 + 4 * n > 0x100:
            return None
        at, base, end = 0x100, -1, 0
        for size in struct.unpack_from(f'<{n}I', data, 4):
            if size:
                if at + size > len(data):
                    return None
                k = data.find(b'YM00', at, at + size)
                if k >= 0:
                    base, end = k, at + size
                    break
                at += size
        if base < 0:
            return None
        cnt = struct.unpack_from('<I', data, base + 0x10)[0]
        if cnt > 64 or base + 0x14 + 4 * (cnt + 1) > end:
            return None
        ent = struct.unpack_from(f'<{cnt + 1}I', data, base + 0x14)
        for k in range(cnt):
            if ent[k] >> 24 != 30:
                continue
            o, nx = ent[k] & 0xFFFFFF, ent[k + 1] & 0xFFFFFF
            s_at, s_size = base + 0x10 + o * 16, (nx - o) * 16
            count = struct.unpack_from('<I', data, s_at)[0]
            if nx < o or s_at + s_size > end or s_size < 16 + count * 0x30:
                return None
            out = []
            for i in range(count):
                r = s_at + 16 + i * 0x30
                out.append((struct.unpack_from('<I', data, r + 0x0C)[0],
                            data[r + 0x17] | data[r + 0x1C] << 8 | data[r + 0x1E] << 16 | data[r + 0x1F] << 24))
            return out
        return None
    except struct.error:
        return None


def make_mpk(objects, pad=64, slot=1, types=(10, 30)):
    recs = b''.join(struct.pack('<12sI7sB4sBxBB16s', b'\x11' * 12, f, b'\x22' * 7, b17, b'\x33' * 4, b1c, b1e, b1f,
                                b'\x44' * 16) for f, b17, b1c, b1e, b1f in objects)
    section = struct.pack('<I12x', len(objects)) + recs
    other = b'\x55' * 32
    head_units = (0x14 + 4 * (len(types) + 1) + 15) // 16 + 1
    entries, body, at = [], b'', head_units
    for t in types:
        part = section if t == 30 else other
        entries.append(t << 24 | at)
        body += part
        at += len(part) // 16
    entries.append(at)
    ym = b'YM00' + b'\0' * 12 + struct.pack('<I', len(types)) + struct.pack(f'<{len(entries)}I', *entries)
    ym = ym.ljust(0x10 + head_units * 16, b'\0')
    ym = ym[:0x10] + ym[0x10:] + body
    slots = [pad] * slot + [len(ym)]
    head = struct.pack('<I', len(slots)) + struct.pack(f'<{len(slots)}I', *slots)
    return head.ljust(0x100, b'\0') + b''.join(b'\x66' * pad for _ in range(slot)) + ym


# ---- a synthetic archive in the game's VBF layout ---------------------------------------------------------------
def make_vbf(files, compress=True, offsets=None):
    names = list(files)
    blob = b''
    name_at = []
    for n in names:
        name_at.append(len(blob))
        blob += n.encode() + b'\0'
    blocks, lengths, firsts = [], [], []
    for n in names:
        firsts.append(len(lengths))
        data = files[n]
        for at in range(0, len(data), 65536):
            chunk = data[at:at + 65536]
            packed = zlib.compress(chunk, 6) if compress else chunk
            if len(packed) >= len(chunk):
                packed = chunk
            blocks.append(packed)
            lengths.append(len(packed) if len(packed) < 65536 else 0)
    count = len(names)
    header_size = 16 + 16 * count + 32 * count + 4 + len(blob) + 2 * len(lengths)
    data_at = header_size
    records = []
    block_at = 0
    sizes = []
    for k, n in enumerate(names):
        nb = (len(files[n]) + 65535) // 65536
        comp = sum(len(b) for b in blocks[firsts[k]:firsts[k] + nb])
        records.append((firsts[k], 0, len(files[n]), data_at + block_at, name_at[k]))
        if offsets is not None:
            offsets[n] = data_at + block_at
        sizes.append(comp)
        block_at += comp
    head = struct.pack('<4sIQ', b'SRYK', header_size, count)
    head += b''.join(hashlib.md5(n.encode()).digest() for n in names)
    head += b''.join(struct.pack('<IIQQQ', *r) for r in records)
    head += struct.pack('<I', 4 + len(blob)) + blob
    head += struct.pack(f'<{len(lengths)}H', *lengths)
    assert len(head) == header_size
    body = b''.join(blocks)
    return head + body + hashlib.md5(head).digest()


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = bind(fresh_test_dll())
        cls.d.ILCT_MbFault(2 ** 64 - 1, 0, 0)

    def tearDown(self):
        self.d.ILCT_MbFault(2 ** 64 - 1, 0, 0)
        self.d.ILCT_MbFaultStage(0)

    def inflate(self, data, cap=65536):
        out = ctypes.create_string_buffer(max(cap, 1))
        n = u32()
        e = self.d.ILCT_MbInflate(data, len(data), out, cap, ctypes.byref(n))
        self.assertNotEqual(e, 0xFFFFFFFF)
        return e, out.raw[:n.value]

    def vbf_read(self, vbf, name, off=0, n=2 ** 64 - 1, cap=64 << 20):
        buf = ctypes.create_string_buffer(cap)
        size, has = u64(), u32()
        e = self.d.ILCT_MbVbfRead(vbf, name.encode(), off, n, buf, cap, ctypes.byref(size), ctypes.byref(has))
        length = size.value - off if n == 2 ** 64 - 1 else n
        return e, buf.raw[:length] if e == RD_OK else b'', size.value, has.value

    def build(self, vbf, map_name, folder, max_tex=1024, bgnpc=True, cuts=(), views=(), cull='', cancel_at=0,
              out=True, fmt=2, drop=''):
        cut_arr = (f64 * (6 * max(1, len(cuts))))(*[v for c in cuts for v in c])
        view_arr = (View * max(1, len(views)))()
        for k, (name, eye, target, fov, near, far) in enumerate(views):
            view_arr[k] = View(name.encode(), (f64 * 3)(*eye), (f64 * 3)(*target), fov, near, far)
        buf = ctypes.create_string_buffer(PACK_MAX) if out else None
        info = Info()
        e = self.d.ILCT_MbBuildEx(vbf, map_name.encode(), folder.encode(), max_tex, 1 if bgnpc else 0, cut_arr,
                                  len(cuts), view_arr, len(views), cull.encode(), fmt, drop.encode(), cancel_at, buf,
                                  PACK_MAX if out else 0, ctypes.byref(info))
        self.assertEqual(e, info.code)
        return e, info, (buf.raw[:info.size] if out and e == BD_OK else b'')


# ---- the block decoder against zlib ---------------------------------------------------------------------------
@native_test
class InflateTest(Base):
    def corpus(self, rng):
        texts = [b'', b'a', bytes(range(256)) * 9, b'hello world ' * 400, os.urandom(5000),
                 bytes(rng.randrange(4) for _ in range(30000)), b'\0' * 65536]
        out = []
        for t in texts:
            for level in (0, 1, 6, 9):
                for wbits in (9, 12, 15):
                    for strategy in (zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE,
                                     zlib.Z_FIXED):
                        c = zlib.compressobj(level, zlib.DEFLATED, wbits, 9, strategy)
                        out.append((t, c.compress(t) + c.flush()))
        return out

    def test_every_zlib_stream_decodes_exactly(self):
        for plain, packed in self.corpus(random.Random(1)):
            e, got = self.inflate(packed, max(len(plain), 1))
            self.assertEqual(e, IN_OK)
            self.assertEqual(got, plain)

    def test_output_cap_is_hard(self):
        plain = b'xyz' * 30000
        packed = zlib.compress(plain)
        for cap in (0, 1, 100, len(plain) - 1):
            e, got = self.inflate(packed, cap)
            self.assertEqual(e, IN_OUTPUT, cap)
            self.assertLessEqual(len(got), cap)
        self.assertEqual(self.inflate(packed, len(plain)), (IN_OK, plain))

    def test_trailing_bytes_are_ignored_like_zlib(self):
        packed = zlib.compress(b'abc' * 100) + b'garbage'
        self.assertEqual(self.inflate(packed)[1], zlib.decompress(packed))

    def test_layouts(self):
        self.assertEqual(self.d.ILCT_MbInfoSize(), ctypes.sizeof(Info) | (ctypes.sizeof(View) << 12) |
                         (ctypes.sizeof(BuildView) << 24))

    def test_adler_and_md5(self):
        rng = random.Random(2)
        for n in list(range(0, 130)) + [1000, 5552, 5553, 70000]:
            data = bytes(rng.randrange(256) for _ in range(n))
            self.assertEqual(self.d.ILCT_MbAdler(data, n), zlib.adler32(data))
            out = ctypes.create_string_buffer(16)
            self.d.ILCT_MbMd5(data, n, out)
            self.assertEqual(out.raw, hashlib.md5(data).digest(), n)

    def test_mutations_agree_with_zlib(self):
        rng = random.Random(3)
        cases = 0
        for plain, packed in self.corpus(rng)[::7]:
            for _ in range(12):
                m = bytearray(packed)
                kind = rng.randrange(3)
                if kind == 0 and m:
                    m = m[:rng.randrange(len(m))]
                elif m:
                    for _ in range(1 + rng.randrange(3)):
                        m[rng.randrange(len(m))] ^= 1 << rng.randrange(8)
                m = bytes(m)
                try:
                    want = zlib.decompress(m)
                except zlib.error:
                    want = None
                e, got = self.inflate(m, 65536)
                if want is None or len(want) > 65536:
                    self.assertNotEqual(e, IN_OK, m.hex()[:80])
                else:
                    self.assertEqual((e, got), (IN_OK, want), m.hex()[:80])
                cases += 1
        self.assertGreater(cases, 600)

    def test_random_bytes_never_fault(self):
        rng = random.Random(4)
        for n in range(0, 400):
            data = bytes([0x78, 0x9C]) + bytes(rng.randrange(256) for _ in range(n))
            e, _ = self.inflate(data, 65536)
            self.assertIn(e, range(9))


# ---- the archive reader on synthetic archives -------------------------------------------------------------------
@native_test
class ReaderTest(Base):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='ilc-vbf-')
        rng = random.Random(5)
        self.files = {
            'gamedata/a.txt': b'hello\n' * 10,
            'gamedata/big.bin': bytes(rng.randrange(256) for _ in range(200000)),
            'gamedata/zero.bin': b'\0' * 140000,
            'gamedata/one.bin': b'x' * 65536,
            'gamedata/empty.bin': b'',
        }

    def tearDown(self):
        super().tearDown()
        self.tmp.cleanup()

    def write(self, blob, name='t.vbf'):
        p = Path(self.tmp.name) / name
        p.write_bytes(blob)
        return str(p)

    def test_reads_whole_files_and_ranges(self):
        for compress in (True, False):
            vbf = self.write(make_vbf(self.files, compress))
            for name, data in self.files.items():
                e, got, size, has = self.vbf_read(vbf, name)
                self.assertEqual((e, size, has), (RD_OK, len(data), 1), name)
                self.assertEqual(got, data, name)
            data = self.files['gamedata/big.bin']
            rng = random.Random(6)
            for _ in range(60):
                off = rng.randrange(len(data))
                n = rng.randrange(len(data) - off + 1)
                e, got, _, _ = self.vbf_read(vbf, 'gamedata/big.bin', off, n)
                self.assertEqual((e, got), (RD_OK, data[off:off + n]))
            self.assertEqual(self.vbf_read(vbf, 'gamedata/big.bin', 10, len(data))[0], RD_RANGE)

    def test_lookup_is_the_archives_own(self):
        vbf = self.write(make_vbf(self.files))
        e, got, _, has = self.vbf_read(vbf, 'GameData/A.TXT')
        self.assertEqual((e, got, has), (RD_OK, self.files['gamedata/a.txt'], 1))
        self.assertEqual(self.vbf_read(vbf, 'gamedata/missing.txt')[0], 0x100)

    def test_refusals(self):
        good = make_vbf(self.files)
        self.assertEqual(self.vbf_read(str(Path(self.tmp.name) / 'none.vbf'), 'gamedata/a.txt')[0], RD_OPEN)
        bad_sum = good[:-1] + bytes([good[-1] ^ 1])
        self.assertEqual(self.vbf_read(self.write(bad_sum), 'gamedata/a.txt')[0], RD_HEADER)
        bad_magic = b'XRYK' + good[4:]
        self.assertEqual(self.vbf_read(self.write(bad_magic), 'gamedata/a.txt')[0], RD_HEADER)
        huge = bytearray(good)
        struct.pack_into('<Q', huge, 8, 10 ** 7)
        self.assertEqual(self.vbf_read(self.write(bytes(huge)), 'gamedata/a.txt')[0], RD_HEADER)
        header_size = struct.unpack_from('<I', good, 4)[0]
        cut = good[:header_size + 100] + hashlib.md5(good[:header_size]).digest()
        self.assertIn(self.vbf_read(self.write(cut), 'gamedata/big.bin')[0], (RD_RANGE, RD_IO))
        # a compressed block with a flipped byte: inflate error or Adler-32, never wrong bytes
        body = bytearray(good)
        body[header_size + 5] ^= 0x40
        e, got, _, _ = self.vbf_read(self.write(bytes(body)), 'gamedata/a.txt')
        self.assertEqual(e, RD_BLOCK)
        # every truncation of the header region refused
        for n in list(range(0, 64)) + list(range(64, header_size + 16, 97)):
            blob = good[:n]
            e = self.vbf_read(self.write(blob, f'n{n}.vbf'), 'gamedata/a.txt')[0]
            self.assertIn(e, (RD_HEADER, RD_IO, RD_RANGE), n)

    def test_random_header_mutations_never_fault(self):
        good = bytearray(make_vbf(self.files))
        header_size = struct.unpack_from('<I', good, 4)[0]
        rng = random.Random(7)
        for k in range(120):
            m = bytearray(good)
            for _ in range(1 + rng.randrange(4)):
                m[rng.randrange(header_size)] = rng.randrange(256)
            m[-16:] = hashlib.md5(bytes(m[:header_size])).digest()
            for name in ('gamedata/a.txt', 'gamedata/big.bin'):
                e, got, size, _ = self.vbf_read(self.write(bytes(m), f'm{k}.vbf'), name)
                if e == RD_OK:
                    self.assertEqual(len(got), size)


# ---- decoders on the player's own map files, fuzzed with guard pages ---------------------------------------------
@native_test
@NEED_GAME
class ClusterFuzzTest(Base):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        t = cls()
        e, cls.cluster, _, _ = t.vbf_read(VBF, 'gamedata/d3d11/artdata/map/rbn10/rbn1009/rbn1009.dae.phyre')
        assert e == RD_OK, e
        out = (u64 * 6)()
        assert cls.d.ILCT_MbClusterParse(cls.cluster, len(cls.cluster), len(cls.cluster), 1, out) == 0
        cls.links_end = out[0]
        e, cls.texture, _, _ = t.vbf_read(VBF, 'gamedata/d3d11/artdata/map/rbn10/rbn1009/tex/rbn1009_wall_1.dds.phyre')
        assert e == RD_OK, e

    def parse(self, data, file_size=None, buffers=1):
        out = (u64 * 6)()
        e = self.d.ILCT_MbClusterParse(data, len(data), len(data) if file_size is None else file_size, buffers, out)
        self.assertNotEqual(e, 0xFFFFFFFF)
        return e, out

    def scene(self, data):
        out = (u32 * 8)()
        e = self.d.ILCT_MbSceneLoad(data, len(data), out)
        self.assertNotEqual(e, 0xFFFFFFFF)
        return e, out

    def test_the_real_cluster_loads(self):
        e, out = self.scene(self.cluster)
        self.assertEqual(e, 0)
        self.assertEqual((out[3], out[4], out[6], out[7]), (402, 402, 190, 1))

    def test_every_truncation_is_refused(self):
        lengths = sorted(set(list(range(0, 300)) + list(range(300, self.links_end, self.links_end // 150))))
        for n in lengths:
            e, _ = self.parse(self.cluster[:n])
            self.assertNotEqual(e, 0, n)
        for n in range(self.links_end, len(self.cluster), len(self.cluster) // 12):
            self.assertNotEqual(self.scene(self.cluster[:n])[0], 0, n)

    def test_the_prefix_is_enough_for_a_texture(self):
        e, out = self.parse(self.texture, buffers=0)
        self.assertEqual(e, 0)
        prefix = self.texture[:out[0]]
        e2, out2 = self.parse(prefix, len(self.texture), 0)
        self.assertEqual((e2, out2[0], out2[4], out2[5]), (0, out[0], 1, out[0]))

    def test_structure_mutations_never_fault(self):
        rng = random.Random(8)
        accepted = 0
        for _ in range(400):
            m = bytearray(self.cluster[:self.links_end])
            for _ in range(1 + rng.randrange(3)):
                m[rng.randrange(len(m))] = rng.randrange(256)
            e, _ = self.parse(bytes(m) + self.cluster[self.links_end:])
            accepted += e == 0
        self.assertLess(accepted, 400)

    def test_scene_mutations_never_fault(self):
        rng = random.Random(9)
        for k in range(60):
            m = bytearray(self.cluster)
            span = self.links_end if k % 2 == 0 else len(m)
            for _ in range(1 + rng.randrange(4)):
                m[rng.randrange(span)] = rng.randrange(256)
            self.scene(bytes(m))

    def test_texture_mutations_never_fault(self):
        rng = random.Random(10)
        end = self.parse(self.texture, buffers=0)[1][0]
        for _ in range(300):
            m = bytearray(self.texture[:end])
            for _ in range(1 + rng.randrange(3)):
                m[rng.randrange(len(m))] = rng.randrange(256)
            self.parse(bytes(m), len(self.texture), 0)


# ---- whole builds from the player's archive -------------------------------------------------------------------
@native_test
@NEED_GAME
class BuildTest(Base):
    def check_parse(self, pack, map_name):
        out = ctypes.create_string_buffer(256)
        return self.d.ILCT_BdParse(pack, len(pack), map_name.encode(), 1, out)

    def test_byte_equal_with_the_reference(self):
        for map_name, folder, opts, want in REFERENCE:
            o = dict(opts)
            e, info, pack = self.build(VBF, map_name, folder, max_tex=o.get('max_tex', 1024),
                                       bgnpc=o.get('bgnpc', True), cuts=o.get('cuts', ()), views=o.get('views', ()),
                                       cull=o.get('cull', ''), fmt=1)
            self.assertEqual(e, BD_OK, (map_name, opts, info.detail, info.sub, info.index))
            self.assertEqual(hashlib.sha256(pack).hexdigest(), want, (map_name, opts))
            print(f'\n  {map_name} {opts.get("max_tex")} {opts.get("cull", "")}: {len(pack)} bytes, {info.draws} draws, '
                  f'{info.textures} textures, culled {info.culled}, cut {info.cut_triangles}, {info.ms} ms, '
                  f'{info.files} reads, {info.bytes_read / 1e6:.1f} MB read, {info.bytes_out / 1e6:.1f} MB inflated, '
                  f'peak {info.peak / 1e6:.1f} MB', end='')

    def test_the_zone_row_builds_rbn1009(self):
        buf = ctypes.create_string_buffer(PACK_MAX)
        info = Info()
        times = []
        for _ in range(3):
            e = self.d.ILCT_MbBuildZone(VBF, b'rbn1009', buf, PACK_MAX, ctypes.byref(info))
            self.assertEqual(e, BD_OK)
            self.assertEqual(hashlib.sha256(buf.raw[:info.size]).hexdigest(), RBN1009_V2)
            times.append(info.ms)
        self.assertEqual((info.ps2_state, info.ps2_objects, info.ps2_joined, info.ps2_refused), (1, 758, 400, 0))
        self.assertEqual(self.check_parse(buf.raw[:info.size], 'rbn1009'), 0)
        print(f'\n  rbn1009 zone build {times} ms', end='')
        self.assertLess(sorted(times)[1], 1000)

    def test_the_v1_layout_is_still_built_for_the_same_row(self):
        e, info, pack = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cuts=[RBN1009_CUT], views=[BAR, MENU], fmt=1)
        self.assertEqual((e, hashlib.sha256(pack).hexdigest(), info.ps2_state), (BD_OK, RBN1009_PACK, 0))
        e, info, pack = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cuts=[RBN1009_CUT], views=[BAR, MENU], fmt=2)
        self.assertEqual((e, hashlib.sha256(pack).hexdigest()), (BD_OK, RBN1009_V2))
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', fmt=3, out=False)[0], BD_SPEC)

    def test_every_zone_row_against_the_extractor(self):
        n = self.d.ILCT_MbZoneCount() & 0xFFFF
        rows = json.loads(ZONES_JSON.read_text(encoding='utf-8'))['zones']
        self.assertEqual((n, len(rows), len(ZONE_REFERENCE)), (63, 63, 63))
        buf = ctypes.create_string_buffer(PACK_MAX)
        equal, bad, peak = [], [], 0
        for z in range(n):
            key = rows[z]['key']
            info = Info()
            e = self.d.ILCT_MbBuildZoneAt(VBF, z, buf, PACK_MAX, ctypes.byref(info))
            if e != BD_OK:
                bad.append((key, 'build', e, info.detail, info.sub, info.index))
                continue
            pack = buf.raw[:info.size]
            pe = self.check_parse(pack, rows[z]['map'])
            if pe != 0:
                bad.append((key, 'parse', pe))
            peak = max(peak, info.peak)
            if (hashlib.sha256(pack).hexdigest(), len(pack)) == ZONE_REFERENCE[key]:
                equal.append(key)
            else:
                bad.append((key, 'differs', len(pack), ZONE_REFERENCE[key][1]))
        print(f'\n  {n} zone rows: {len(equal)} byte-equal with the extractor, peak working memory '
              f'{peak / 1e6:.1f} MB, problems {bad}', end='')
        self.assertEqual(bad, [])
        self.assertEqual(len(equal), n)

    def test_v2_with_a_texture_drop(self):
        rwg = json.loads(ZONES_JSON.read_text(encoding='utf-8'))['zones']
        row = next(z for z in rwg if z['key'] == 'rwg0101')
        views = [(v[0], tuple(v[1:4]), tuple(v[4:7]), v[7], v[8], v[9]) for v in row['views']]
        e, kept, full = self.build(VBF, 'rwg0101', 'rwg01/rwg0101', views=views, fmt=2)
        e2, dropped, pack = self.build(VBF, 'rwg0101', 'rwg01/rwg0101', views=views, fmt=2, drop='B0019')
        self.assertEqual((e, e2), (BD_OK, BD_OK))
        self.assertGreater(dropped.culled, 0)
        self.assertLess(dropped.draws, kept.draws)
        self.assertLess(dropped.textures, kept.textures)
        e3, _, same = self.build(VBF, 'rwg0101', 'rwg01/rwg0101', views=views, fmt=2, drop='b0019')
        self.assertEqual(same, pack, 'the prefix compares case folded')
        e4, none, _ = self.build(VBF, 'rwg0101', 'rwg01/rwg0101', views=views, fmt=2, drop='0019', out=False)
        self.assertEqual(none.draws, kept.draws, 'a prefix, not a search')
        for bad in ('a/b', ' x', 'x,'):
            self.assertEqual(self.build(VBF, 'rwg0101', 'rwg01/rwg0101', fmt=2, drop=bad, out=False)[0], BD_SPEC, bad)
        self.assertEqual((hashlib.sha256(pack).hexdigest(), len(pack)), ZONE_REFERENCE['rwg0101'])

    def test_refusals(self):
        missing = str(Path(tempfile.gettempdir()) / 'ilc-no-such' / 'FFXII_TZA.vbf')
        e, info, _ = self.build(missing, 'rbn1009', 'rbn10/rbn1009', out=False)
        self.assertEqual((e, info.detail), (BD_ARCHIVE, RD_OPEN))
        self.assertEqual(self.build(VBF, 'zzz9999', 'zzz99/zzz9999', out=False)[0], BD_FILE)
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', max_tex=2048, out=False)[0], BD_BUDGET)
        bad_views = [('menu', (0, 0, 0), (1, 0, 0), 5.0, 0.1, 200.0), ('menu', (0, 0, 0), (1, 0, 0), 56.0, 0.0, 200.0),
                     ('', (0, 0, 0), (1, 0, 0), 56.0, 0.1, 200.0),
                     ('menu', (0, 0, 0), (1, 0, 0), 56.0, 0.1, 2e5), ('menu', (0, float('nan'), 0), (1, 0, 0), 56.0, 0.1, 9.0)]
        for v in bad_views:
            self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', views=[v], out=False)[0], BD_SPEC, v)
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cull='nothere', out=False)[0], BD_SPEC)
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10\\rbn1009', out=False)[0], BD_SPEC)
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', max_tex=0, out=False)[0], BD_SPEC)
        self.assertEqual(self.build(VBF, 'rbn1009', 'rbn10/rbn1009', fmt=0, out=False)[0], BD_SPEC)

    def test_cancel_at_every_stage(self):
        _, full, _ = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cuts=[RBN1009_CUT], out=False)
        self.assertGreater(full.polls, 20)
        for at in sorted({1, 2, 3, 5, 8, full.polls // 4, full.polls // 2, full.polls - 1, full.polls}):
            t0 = time.perf_counter()
            e, info, _ = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cuts=[RBN1009_CUT], cancel_at=at, out=False)
            self.assertEqual(e, BD_CANCELLED, at)
            self.assertEqual(info.size, 0)
            self.assertLess(time.perf_counter() - t0, 2.0)

    def test_no_memory_is_kept(self):
        class Counters(ctypes.Structure):
            _fields_ = [('cb', u32), ('faults', u32)] + [(n, ctypes.c_size_t) for n in (
                'peak_ws', 'ws', 'qpp', 'qp', 'qnpp', 'qnp', 'pagefile', 'peak_pagefile', 'private')]
        k32 = ctypes.WinDLL('kernel32')
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.K32GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, P(Counters), u32]

        def private():
            c = Counters()
            c.cb = ctypes.sizeof(c)
            k32.K32GetProcessMemoryInfo(k32.GetCurrentProcess(), ctypes.byref(c), c.cb)
            return c.private
        self.build(VBF, 'rbn1009', 'rbn10/rbn1009', out=False)
        before = private()
        for k in range(6):
            self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cancel_at=10 + 15 * k, out=False)
            self.build(VBF, 'rbn1009', 'rbn10/rbn1009', out=False)
        self.assertLess(private() - before, 16 << 20)

    def test_read_faults_refuse(self):
        _, full, _ = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', out=False)
        fallbacks = 0
        for call in sorted(set(range(1, full.files + 1, 7)) | {1, 2, 3, full.files}):
            self.d.ILCT_MbFault(2 ** 64 - 1, 0, call)
            e, info, pack = self.build(VBF, 'rbn1009', 'rbn10/rbn1009')
            if e == BD_OK:
                self.assertEqual((info.ps2_refused, info.ps2_state, info.ps2_joined), (4, 0, 0), call)
                self.assertEqual(self.check_parse(pack, 'rbn1009'), 0)
                fallbacks += 1
            else:
                self.assertIn(e, (BD_READ, BD_FILE_SIZE), call)
        self.d.ILCT_MbFault(2 ** 64 - 1, 0, 0)
        self.assertLessEqual(fallbacks, 1, 'one .mpk read per build')

    def test_corrupt_bytes_refuse_or_build_a_checked_pack(self):
        _, full, _ = self.build(VBF, 'grm0118', 'grm01/grm0118', max_tex=256, out=False)
        rng = random.Random(11)
        outcomes = {}
        for k in range(40):
            at = rng.randrange(full.bytes_out) if k % 2 else rng.randrange(min(full.bytes_out, 64 << 20) // 8)
            self.d.ILCT_MbFault(at, 1 << rng.randrange(8), 0)
            e, info, pack = self.build(VBF, 'grm0118', 'grm01/grm0118', max_tex=256)
            outcomes[e] = outcomes.get(e, 0) + 1
            if e == BD_OK:
                self.assertIn(self.check_parse(pack, 'grm0118'), (0, 17), at)
        self.d.ILCT_MbFault(2 ** 64 - 1, 0, 0)
        print(f'\n  corrupt-byte outcomes {outcomes}', end='')

    def test_the_index_is_kept_and_the_header_read_cancels(self):
        self.d.ILCT_MbForgetIndex()
        for at in (1, 2, 3, 6):
            self.d.ILCT_MbForgetIndex()
            e, info, _ = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', cancel_at=at, out=False)
            self.assertEqual(e, BD_CANCELLED, at)
        self.d.ILCT_MbForgetIndex()
        e, cold, _ = self.build(VBF, 'rbn1009', 'rbn10/rbn1009', out=False)
        self.assertEqual((e, self.d.ILCT_MbIndexCached()), (BD_OK, 1))
        e, warm, pack = self.build(VBF, *REFERENCE[0][:2], cuts=[RBN1009_CUT], views=[BAR, MENU])
        self.assertEqual(hashlib.sha256(pack).hexdigest(), RBN1009_V2)
        self.assertLess(warm.bytes_read, cold.bytes_read - 11_000_000, 'the 12 MB header is not read again')
        print(f'\n  cold {cold.ms} ms, warm {warm.ms} ms', end='')

    def test_faults_inside_the_guarded_build_are_recovered(self):
        code = u32()
        for stage in (2, 3, 1):
            self.assertEqual(self.d.ILCT_MbGuardedBuild(VBF, b'rbn1009', stage, ctypes.byref(code)), G_FAULTED, stage)
            self.assertEqual(code.value, BD_FAULT)
        self.assertEqual(self.d.ILCT_MbGuardedBuild(VBF, b'rbn1009', 0, ctypes.byref(code)), G_RETURNED)
        self.assertEqual(code.value, BD_OK)

    def test_whole_build_mutations_over_a_synthetic_archive(self):
        self.d.ILCT_MbTrace(1)
        e, ref, pack = self.build(VBF, 'grm0118', 'grm01/grm0118', max_tex=256, fmt=2)
        self.d.ILCT_MbTrace(0)
        self.assertEqual(e, BD_OK)
        names_buf = ctypes.create_string_buffer(1 << 20)
        n = self.d.ILCT_MbTracedNames(VBF, names_buf, 1 << 20)
        names = [x for x in names_buf.raw[:n].decode().split('\n') if x]
        self.assertGreater(len(names), 20)
        self.assertIn('ps2data/plan_master/map_ctrl/grm01/grm0118/bin/grm0118.mpk', names)
        files = {name: self.vbf_read(VBF, name)[1] for name in names}
        offsets = {}
        with tempfile.TemporaryDirectory(prefix='ilc-vbf-') as tmp:
            vbf = str(Path(tmp) / 'FFXII_TZA.vbf')
            Path(vbf).write_bytes(make_vbf(files, compress=False, offsets=offsets))
            e, info, mine = self.build(vbf, 'grm0118', 'grm01/grm0118', max_tex=256, fmt=2)
            self.assertEqual((e, hashlib.sha256(mine).hexdigest()), (BD_OK, hashlib.sha256(pack).hexdigest()))
            spans = {}
            for name, data in files.items():
                out = (u64 * 6)()
                buffers = 1 if name.endswith('.dae.phyre') else 0
                if name.endswith('.phyre') and self.d.ILCT_MbClusterParse(data, len(data), len(data), buffers, out) == 0:
                    spans[name] = out[0]
                elif name.endswith('.mpk'):
                    spans[name] = len(data)
                else:
                    spans[name] = min(len(data), 4096)
            rng = random.Random(12)
            outcomes = {}
            with open(vbf, 'r+b') as f:
                for k in range(60):
                    name = rng.choice(names)
                    at = offsets[name] + rng.randrange(max(1, spans[name]))
                    f.seek(at)
                    old = f.read(1)
                    f.seek(at)
                    f.write(bytes([old[0] ^ (1 << rng.randrange(8))]))
                    f.flush()
                    if k % 3 == 0:
                        name = names[[x.endswith('.mpk') for x in names].index(True)]
                        at = offsets[name] + rng.randrange(spans[name])
                        f.seek(at)
                        old = f.read(1)
                        f.seek(at)
                        f.write(bytes([old[0] ^ (1 << rng.randrange(8))]))
                        f.flush()
                    e, info, got = self.build(vbf, 'grm0118', 'grm01/grm0118', max_tex=256, fmt=2)
                    outcomes[e] = outcomes.get(e, 0) + 1
                    if e == BD_OK:
                        self.assertIn(self.check_parse(got, 'grm0118'), (0, 17), (name, at))
                    f.seek(at)
                    f.write(old)
                    f.flush()
            print(f'\n  synthetic-archive mutation outcomes {outcomes}', end='')
        self.d.ILCT_MbForgetIndex()


# ---- the loader: the pack built on its worker thread, cancelled by a drop, kept for a reopen, the file as fallback --
class LoaderBase(Base):
    def setUp(self):
        self.d.ILCT_MbPackReset()
        self.tmp = tempfile.TemporaryDirectory(prefix='ilc-pack-')

    def tearDown(self):
        self.d.ILCT_MbPackReset()
        self.tmp.cleanup()
        super().tearDown()

    def status(self):
        st, bs, c = PackStatus(), BuildView(), PackCounters()
        self.d.ILCT_BdPackStatus(ctypes.byref(st))
        self.d.ILCT_MbPackBuildStatus(ctypes.byref(bs))
        self.d.ILCT_BdPackStats(ctypes.byref(c))
        return st, bs, c

    def take(self):
        digest = ctypes.create_string_buffer(32)
        n = self.d.ILCT_MbPackTake(self.d.ILCT_BdPackWanted() >> 1, digest)
        return n, digest.raw.hex()

    def wait(self, cond, seconds=10.0, now=0):
        t0 = time.perf_counter()
        while time.perf_counter() - t0 < seconds:
            self.d.ILCT_BdPackStep(now)
            if cond():
                return time.perf_counter() - t0
            time.sleep(0.005)
        self.fail('timed out')

    def synthetic_root(self, files, pack=None):
        x64 = Path(self.tmp.name) / 'x64'
        x64.mkdir(exist_ok=True)
        (Path(self.tmp.name) / 'FFXII_TZA.vbf').write_bytes(make_vbf(files))
        if pack is not None:
            packs = x64 / 'scripts' / 'config' / 'IvaliceLegacy' / 'backdrops'
            packs.mkdir(parents=True, exist_ok=True)
            (packs / 'rbn1009.bdpk').write_bytes(pack)
        return str(x64), str(Path(self.tmp.name) / 'FFXII_TZA.vbf')


@native_test
class OfflineTest(LoaderBase):

    def test_a_refused_build_without_a_file_says_so(self):
        x64, _ = self.synthetic_root({'gamedata/a.txt': b'x' * 10})
        self.d.ILCT_BdPackRoot(x64)
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        self.d.ILCT_BdPackStep(0)
        st, bs, _ = self.status()
        self.assertEqual((st.state, st.why, st.detail, bs.source, bs.code), (PS_FAILED, PW_BUILD, BD_FILE, 0, BD_FILE))
        self.assertEqual(self.d.ILCT_BdPackResident(), 0)

    def test_a_fault_in_the_build_falls_back_to_the_file(self):
        import test_coop_backdrop_scene as scene_tests
        pack = scene_tests.build_pack()
        x64, vbf = self.synthetic_root({'gamedata/a.txt': b'x' * 10}, pack)
        self.d.ILCT_MbFaultStage(1)
        self.d.ILCT_BdPackRoot(x64)
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        self.d.ILCT_BdPackStep(0)
        st, bs, _ = self.status()
        self.assertEqual((st.state, bs.source, bs.code), (PS_READY, 2, BD_FAULT), (st.why, st.detail))
        self.assertEqual(self.take()[0], len(pack))
        self.d.ILCT_MbFaultStage(0)
        code = u32()
        self.assertEqual(self.d.ILCT_MbGuardedBuild(vbf, b'rbn1009', 0, ctypes.byref(code)), G_RETURNED)
        self.assertEqual(code.value, BD_FILE, 'the builder is free again after recover()')

    def test_guarded_build_faults_are_recovered(self):
        _, vbf = self.synthetic_root({'gamedata/a.txt': b'x' * 10})
        code = u32()
        for _ in range(3):
            self.assertEqual(self.d.ILCT_MbGuardedBuild(vbf, b'rbn1009', 1, ctypes.byref(code)), G_FAULTED)
            self.assertEqual(code.value, BD_FAULT)
            self.assertEqual(self.d.ILCT_MbGuardedBuild(vbf, b'rbn1009', 0, ctypes.byref(code)), G_RETURNED)
            self.assertEqual(code.value, BD_FILE)

    def test_the_worker_slot_is_module_filtered(self):
        k32 = ctypes.WinDLL('kernel32')
        k32.GetModuleHandleW.restype = ctypes.c_void_p
        k32.GetModuleHandleW.argtypes = [ctypes.c_wchar_p]
        k32.GetProcAddress.restype = ctypes.c_void_p
        k32.GetProcAddress.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
        self.assertEqual(self.d.ILCT_MbGuardBoth(), (G_FAULTED << 8) | G_FAULTED, 'both slots at once')
        self.assertEqual(self.d.ILCT_MbGuardFilter(self.d.ILCT_MbOwnCode()), 1)
        exe = k32.GetModuleHandleW(None)
        self.assertEqual(self.d.ILCT_MbGuardFilter(exe + 0x1000), 1, 'the game image (the host exe here)')
        crt = k32.GetModuleHandleW('ucrtbase.dll')
        self.assertEqual(self.d.ILCT_MbGuardFilter(k32.GetProcAddress(crt, b'memcpy')), 1)
        kernel = k32.GetModuleHandleW('kernel32.dll')
        self.assertEqual(self.d.ILCT_MbGuardFilter(k32.GetProcAddress(kernel, b'GetTickCount')), 0)
        self.assertEqual(self.d.ILCT_MbGuardFilter(0x10), 0)

    def ps2(self, data):
        out = (u32 * 8192)()
        n = self.d.ILCT_MbPs2Objects(data, len(data), out, 8192)
        self.assertNotEqual(n, 0xFFFFFFFF)
        return None if n == 0xFFFFFFFE else [(out[2 * k], out[2 * k + 1]) for k in range(n)]

    def test_the_ps2_object_table_reads_as_the_extractor_reads_it(self):
        objs = [(0x07010000 | k, k & 0xFF, k % 7, 3, 4) for k in range(40)]
        mpk = make_mpk(objs)
        want = ps2_objects(mpk)
        self.assertEqual(len(want), 40)
        self.assertEqual(self.ps2(mpk), want)
        self.assertEqual(self.ps2(make_mpk(objs, slot=0)), ps2_objects(make_mpk(objs, slot=0)))
        self.assertEqual(self.ps2(make_mpk([])), [], 'an empty table still joins nothing, with the header flag')
        self.assertIsNone(self.ps2(make_mpk(objs, types=(10, 11))), 'no object section')
        for n in sorted(set(range(0, 300, 7)) | {len(mpk) - 1, len(mpk) - 48, 3, 4, 0x100}):
            self.assertEqual(self.ps2(mpk[:n]), ps2_objects(mpk[:n]), f'truncated to {n}')
        rng = random.Random(30)
        same = 0
        for _ in range(600):
            buf = bytearray(mpk)
            for _ in range(rng.randint(1, 4)):
                at = rng.choice((rng.randrange(0x100), rng.randrange(len(buf))))
                buf[at] = rng.randrange(256)
            self.assertEqual(self.ps2(bytes(buf)), ps2_objects(bytes(buf)))
            same += 1
        for _ in range(100):
            junk = bytes(rng.randrange(256) for _ in range(rng.randrange(1, 600)))
            self.assertEqual(self.ps2(junk), ps2_objects(junk))
        print(f'\n  ps2 object table: {same} mutations agree with the oracle', end='')

    def test_the_zone_table(self):
        rows = json.loads(ZONES_JSON.read_text(encoding='utf-8'))['zones']
        counts = self.d.ILCT_MbZoneCount()
        self.assertEqual((counts & 0xFFFF, counts >> 16), (len(rows), sum(len(z['locations']) for z in rows)))
        self.assertEqual(counts & 0xFFFF, 63)
        self.assertEqual(counts >> 16, 598)
        key, name, folder, opts = (ctypes.create_string_buffer(32), ctypes.create_string_buffer(16),
                                   ctypes.create_string_buffer(64), (u32 * 8)())
        for z, row in enumerate(rows):
            self.assertEqual(self.d.ILCT_MbZoneRow(z, key, name, folder, opts), 1)
            self.assertEqual((key.value.decode(), name.value.decode(), folder.value.decode()),
                             (row['key'], row['map'], row['folder']))
            self.assertEqual(tuple(opts[:7]), (row['max_tex'], int(row['bgnpc']), row['pack'], len(row['cuts']),
                                               len(row['views']), len(row['cull']), len(row['drop_tex'])))
            for loc in row['locations']:
                self.assertEqual(self.d.ILCT_MbZoneOfLocation(loc), z, (row['key'], loc))
        every = {x for z in rows for x in z['locations']}
        for loc in [x for x in range(0, 1300) if x not in every] + [0xFFFF, 0x10000, 0xFFFFFFFF]:
            self.assertEqual(self.d.ILCT_MbZoneOfLocation(loc), -1, loc)
        self.assertEqual(self.d.ILCT_MbZoneRow(len(rows), key, name, folder, opts), 0)

    def test_a_location_in_no_zone_is_refused(self):
        x64, _ = self.synthetic_root({'gamedata/a.txt': b'x' * 10})
        self.d.ILCT_BdPackRoot(x64)
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(NO_ZONE_LOCATION)
        self.d.ILCT_BdPackStep(0)
        st, bs, _ = self.status()
        self.assertEqual((st.state, st.why, bs.source), (PS_FAILED, PW_NO_ZONE, 0))

    def test_the_zone_source_is_generated(self):
        tool = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'tools' / 'gen_backdrop_zones.py'
        import subprocess
        import sys
        r = subprocess.run([sys.executable, '-I', str(tool), '--check'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        coop = Path(__file__).resolve().parents[1] / 'native' / 'coop'
        for path in (ZONES_JSON, coop / 'src' / 'overlay' / 'backdrop_zones.inc', Path(__file__)):
            text = path.read_text(encoding='utf-8').lower()
            extra = ('location_names', '"name"')
            if path == Path(__file__):
                text = text[:text.index('proper_nouns = (')] + text[text.index('# end of the list'):]
                extra = ()
            for banned in PROPER_NOUNS + extra:
                self.assertNotIn(banned.lower(), text, (path.name, banned))

    def test_static_rules(self):
        src = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'src' / 'overlay'
        for name in ('map_inflate.cpp', 'map_phyre.cpp', 'map_scene.cpp'):
            text = (src / name).read_text(encoding='utf-8')
            self.assertNotIn('windows.h', text, name)
            self.assertNotIn('malloc', text, name)
        for name in ('map_inflate.cpp', 'map_reader.cpp', 'map_phyre.cpp', 'map_scene.cpp', 'map_build.cpp'):
            text = (src / name).read_text(encoding='utf-8')
            for banned in ('WriteFile', 'CreateFileA', 'GENERIC_WRITE', 'DeleteFile', 'log::post', 'new ', 'throw',
                           'SEQUENTIAL_SCAN'):
                self.assertNotIn(banned, text, (name, banned))
        pack = (src / 'backdrop_pack.cpp').read_text(encoding='utf-8')
        self.assertIn('guard::call_filtered(guarded_build', pack)


@native_test
@NEED_GAME
class LoaderTest(LoaderBase):
    def test_inline_build_is_the_rbn1009_row_and_is_kept_for_a_reopen(self):
        self.d.ILCT_BdPackRoot(str(Path(GAME) / 'x64'))
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        self.d.ILCT_BdPackStep(1000)
        st, bs, _ = self.status()
        self.assertEqual((st.state, st.why, bs.source, bs.code), (PS_READY, 0, 1, BD_OK), (st.why, st.detail))
        self.assertEqual((st.size, st.draws, st.textures, st.camera_source), (RBN1009_V2_SIZE, 400, 71, 1))
        self.assertEqual(self.take(), (RBN1009_V2_SIZE, RBN1009_V2))
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(2000)
        self.assertEqual(self.d.ILCT_BdPackResident(), 1, 'kept after its upload')
        # a reopen in the same zone: no build, the same bytes
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        self.d.ILCT_BdPackStep(3000)
        st, bs, _ = self.status()
        self.assertEqual((st.state, bs.reused, self.d.ILCT_BdPackBusy()), (PS_READY, 1, 0))
        self.assertEqual(self.take(), (RBN1009_V2_SIZE, RBN1009_V2))
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(4000)
        # another zone: the kept pack goes, that zone's map is built
        self.d.ILCT_MbPackWant(LOC_RBN1008)
        self.d.ILCT_BdPackStep(5000)
        st, bs, _ = self.status()
        self.assertEqual((st.state, bs.reused, bs.source, st.map), (PS_READY, 1, 1, b'rbn1008'), (st.why, st.detail))
        self.d.ILCT_BdPackStep(5000)
        self.assertEqual(self.d.ILCT_BdPackResident(), 1, 'only the new pack: the kept one was freed')
        self.assertGreater(self.take()[0], 0)
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(6000)
        self.assertEqual(self.d.ILCT_BdPackResident(), 1)
        self.d.ILCT_BdPackStep(6000 + KEEP_MS + 1)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0, 'freed after KEEP_MS')

    def test_two_locations_of_one_zone_share_the_kept_pack(self):
        rows = json.loads(ZONES_JSON.read_text(encoding='utf-8'))['zones']
        shops = next(z for z in rows if z['key'] == 'rbn1003')
        a, b = shops['locations'][:2]
        self.d.ILCT_BdPackRoot(str(Path(GAME) / 'x64'))
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(a)
        self.d.ILCT_BdPackStep(1000)
        st, bs, _ = self.status()
        self.assertEqual((st.state, st.map, bs.source), (PS_READY, shops['map'].encode(), 1), (st.why, st.detail))
        first = self.take()
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(2000)
        self.d.ILCT_MbPackWant(b)
        self.d.ILCT_BdPackStep(3000)
        st, bs, _ = self.status()
        self.assertEqual((st.state, bs.reused), (PS_READY, 1), 'another location, the same zone: no build')
        self.assertEqual(self.take(), first)
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(4000)
        self.d.ILCT_BdPackStep(4000 + KEEP_MS + 1)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0)

    def test_worker_builds_and_a_drop_cancels_it(self):
        self.d.ILCT_BdPackRoot(str(Path(GAME) / 'x64'))
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        took = self.wait(lambda: self.status()[0].state == PS_READY)
        print(f'\n  worker build {took * 1000:.0f} ms', end='')
        self.assertEqual(self.take(), (RBN1009_V2_SIZE, RBN1009_V2))
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(1)
        self.assertEqual(self.d.ILCT_BdPackResident(), 1)
        self.d.ILCT_BdPackStep(KEEP_MS + 2)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0)
        for k, delay in enumerate((0.0, 0.02, 0.1, 0.25)):
            self.d.ILCT_MbPackWant(LOC_RBN1009)
            self.d.ILCT_BdPackStep(0)
            self.assertEqual(self.d.ILCT_BdPackBusy(), 1)
            time.sleep(delay)
            self.d.ILCT_MbPackDrop()
            gone = self.wait(lambda: self.d.ILCT_BdPackBusy() == 0, 5.0)
            self.assertLess(gone, 1.0)
            self.d.ILCT_BdPackStep(KEEP_MS + 1)
            st, _, c = self.status()
            self.assertEqual(self.d.ILCT_BdPackResident(), 0, delay)
            self.assertIn(st.state, (PS_IDLE,), delay)
        self.assertEqual(self.status()[2].refused, 0)

    def test_the_developer_pack_file_without_an_archive(self):
        buf = ctypes.create_string_buffer(PACK_MAX)
        info = Info()
        self.assertEqual(self.d.ILCT_MbBuildZone(VBF, b'rbn1009', buf, PACK_MAX, ctypes.byref(info)), BD_OK)
        x64 = Path(self.tmp.name) / 'x64'
        packs = x64 / 'scripts' / 'config' / 'IvaliceLegacy' / 'backdrops'
        packs.mkdir(parents=True)
        (packs / 'rbn1009.bdpk').write_bytes(buf.raw[:info.size])
        self.d.ILCT_BdPackRoot(str(x64))
        self.d.ILCT_BdPackInline(1)
        self.d.ILCT_MbPackWant(LOC_RBN1009)
        self.d.ILCT_BdPackStep(0)
        st, bs, _ = self.status()
        self.assertEqual((st.state, bs.source, bs.code, bs.detail), (PS_READY, 2, BD_ARCHIVE, RD_OPEN))
        self.assertEqual(self.take(), (RBN1009_V2_SIZE, RBN1009_V2))
        self.d.ILCT_MbPackDrop()
        self.d.ILCT_BdPackStep(0)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0, 'a file pack is not kept')

if __name__ == '__main__':
    unittest.main()
