from __future__ import annotations

import ctypes
import json
import math
import os
import random
import struct
import tempfile
import time
import unittest
import zlib
from pathlib import Path

import test_coop_backdrop as tbd
from coop_native_support import native_test
from test_coop_input_service import fresh_test_dll

u8, u32, u64, i32, i64, f32 = ctypes.c_uint8, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int32, ctypes.c_int64, ctypes.c_float
P = ctypes.POINTER
S = tbd.S
COOP_SRC = tbd.COOP_SRC

PackCounters = S('BdPackCounters', [(n, u64) for n in ('wanted', 'dropped', 'started', 'loaded', 'refused',
                                                       'discarded', 'freed')])
PackStatus = S('BdPackStatus', [('state', u32), ('gen', u32), ('why', u32), ('detail', u32), ('ms', u32),
                                ('size', u32), ('draws', u32), ('textures', u32), ('texture_bytes', u32),
                                ('camera_source', u32), ('map', ctypes.c_char * 16)])
SceneStatus = S('BdSceneStatus', [('phase', u32), ('gen', u32), ('textures', u32), ('texture_count', u32),
                                  ('upload_frames', u32), ('upload_ms', u32), ('bytes', u32), ('failed_object', u32),
                                  ('failed_hr', i32), ('failed_texture', u32), ('draws', u32), ('scenes', u32),
                                  ('scale', u32), ('soft', u32), ('ss_w', u32), ('ss_h', u32), ('sigma_x100', u32),
                                  ('taps', u32), ('anisotropy', u32), ('fallbacks', u32), ('maps', u32),
                                  ('fixed_cbs', u32), ('cache_zone', u32), ('cache_w', u32), ('cache_h', u32),
                                  ('cache_format', u32), ('cache_flat_x1000', u32), ('cache_bytes', u32), ('bakes', u32),
                                  ('bake_where', u32), ('bake_us', u32), ('bake_gpu_us', u32), ('timer', u32),
                                  ('bake_upload_frames', u32), ('bake_upload_ms', u32), ('bake_pack_ms', u32),
                                  ('bake_pack_source', u32), ('bake_pack_reused', u32), ('copies', u32),
                                  ('drops', u32), ('graded', u32), ('ovals', u32), ('compose_us', u32),
                                  ('blur_held', u32), ('blurs', u32)])
ParseOut = S('BdParseOut', [('draws', u32), ('textures', u32), ('texture_bytes', u32), ('camera_source', u32),
                            ('cot', f32), ('near_z', f32), ('far_z', f32), ('pad', f32), ('view', f32 * 16)])
SIG = dict(tbd.SIG)
SIG.update({
    'ILCT_BdWarpInit': ([u32, u32, u32, P(u64)], u64), 'ILCT_BdWarpFree': ([], None),
    'ILCT_BdWarpRead': ([P(u32), u32], u32), 'ILCT_BdWarpSentinel': ([], None), 'ILCT_BdWarpCheck': ([], u32),
    'ILCT_BdParse': ([ctypes.c_char_p, u32, ctypes.c_char_p, u32, P(ParseOut)], u32),
    'ILCT_BdCrc': ([ctypes.c_char_p, u32], u32),
    'ILCT_BdPackRoot': ([ctypes.c_wchar_p], None), 'ILCT_BdPackInline': ([i32], None), 'ILCT_BdPackStep': ([u64], None),
    'ILCT_BdPackWanted': ([], u32), 'ILCT_BdPackResident': ([], u32), 'ILCT_BdPackBusy': ([], u32),
    'ILCT_BdPackStatus': ([P(PackStatus)], None), 'ILCT_BdPackStats': ([P(PackCounters)], None),
    'ILCT_BdPackSizes': ([P(u32), u32], u32), 'ILCT_BdMenuClosed': ([], None), 'ILCT_BdForceLocation': ([i64], None),
    'ILCT_BdSceneStatus': ([P(SceneStatus)], None), 'ILCT_BdSceneFail': ([u32], None),
    'ILCT_BdSceneStates': ([u32, ctypes.c_char_p, u32], u32), 'ILCT_BdNoteFault': ([], None),
    'ILCT_BdFrameGuarded': ([u64], i32), 'ILCT_BdSceneFault': ([u32], None), 'ILCT_BdWarpRefs': ([P(u32), u32], u32),
    'ILCT_BdFocus': ([u32], None), 'ILCT_BdConfigure': ([u32, u32], u32), 'ILCT_BdSceneFailTargets': ([u32], None),
    'ILCT_BdSceneForceScale': ([u32], None), 'ILCT_BdSceneCapture': ([u32], None),
    'ILCT_BdSceneCapturedRefs': ([P(u32), u32], u32),
    'ILCT_BdForceField': ([i32], None), 'ILCT_BdBeat': ([u64], None), 'ILCT_BdAgeLoad': ([u32], None), 'ILCT_BdFade': ([u32, i64], None), 'ILCT_BdCacheDrop': ([], None),
    'ILCT_BdCacheRead': ([P(u32), u32], u32), 'ILCT_BdCacheKey': ([], u64), 'ILCT_BdKeyOf': ([u32, u32, u32], u64),
    'ILCT_BdTimer': ([u32], None), 'ILCT_BdGrade': ([u32], None), 'ILCT_BdOvals': ([P(f32), u32], None),
    'ILCT_BdOvalRead': ([P(f32), u32, P(u32)], u32), 'ILCT_BdFlatness': ([P(f32), f32], f32),
    'ILCT_BdHoldOvals': ([u32], None),
})

BLACK, PATTERN, SCENE_CHOICE = 0, 1, 2
NONE, LIVE, RELEASING = tbd.NONE, tbd.LIVE, tbd.RELEASING
RW_DESC, RW_PACK, RW_UPLOAD, RW_SCENE = 5, 11, 12, 13
SHARP, SOFT = 0, 1
TB_SS, TB_SS_1X, TB_BLUR, TB_CACHE = 1, 2, 4, 8
BW_FIELD, BW_OPEN = 1, 2
SETTLE_TICKS, FADE_MS = 20, 180
OVAL_WIDTH = 0.30
NO_ZONE_ID = 0xFFFFFFFF
SS_EDGE_MAX = 4096
PS_IDLE, PS_READING, PS_READY, PS_FAILED = 0, 1, 2, 3
PW_NO_FOLDER, PW_NO_FILE, PW_TOO_LARGE, PW_BAD = 1, 2, 4, 7
PH_NONE, PH_UPLOADING, PH_READY, PH_FAILED = 0, 1, 2, 3
SO_TEXTURE = 12
(PK_OK, PK_SHORT, PK_MAGIC, PK_VERSION, PK_HEADER, PK_FILE_SIZE, PK_CRC, PK_STRIDE, PK_COUNTS, PK_SECTION, PK_INDEX,
 PK_DRAW, PK_MATERIAL, PK_TEXTURE_FORMAT, PK_TEXTURE_SIZE, PK_MIP, PK_CAMERA, PK_NO_CAMERA, PK_BUDGET,
 PK_MAP_NAME, PK_TEXTURE_BYTES) = range(21)
NO_MEMORY = 0xFFFFFFFF
DXGI_R8G8B8A8_UNORM, FMT_BC1, FMT_BGRA8, FMT_RGBA16F = 28, 71, 87, 10
FILE_MAX = 50 << 20
CTX, SCENE_DST = tbd.CTX, tbd.SCENE
RELEASE_FRAMES = tbd.RELEASE_FRAMES
REAL_PACK = os.environ.get('ILC_BACKDROP_PACK')
PICTURE_OUT = os.environ.get('ILC_BACKDROP_OUT')
GAME = os.environ.get('IVALICE_LEGACY_GAME')
RASTER = os.environ.get('ILC_BACKDROP_RASTER')
W, H = 640, 360
PK_DRAW_STATE = 21
# Format 2 draw flags (FORMAT.md "Draw state").
NO_ZTEST, NO_ZWRITE, TWO_PASS, ALPHA_TEST, PS2_STATE, ALT_STATE = 1 << 6, 1 << 7, 1 << 8, 1 << 9, 1 << 10, 1 << 14
B_ALPHA, B_ADD, B_SUB = 1 << 4, 2 << 4, 3 << 4
G_SKY, G_OPAQUE, G_BLEND, G_ADDSUB = 0, 1 << 12, 2 << 12, 3 << 12
NO_OBJECT = 0xFFFFFFFF


# ---- a pack writer (.bdpk version 1) --------------------------------------------------------------------------------
def look_at(eye, target):
    z = [eye[k] - target[k] for k in range(3)]
    n = math.sqrt(sum(v * v for v in z))
    z = [v / n for v in z]
    x = [z[2], 0.0, -z[0]]
    n = math.sqrt(x[0] ** 2 + x[2] ** 2)
    x = [v / n for v in x]
    y = [z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]]
    d = [-sum(a[k] * eye[k] for k in range(3)) for a in (x, y, z)]
    return [x[0], y[0], z[0], 0, x[1], y[1], z[1], 0, x[2], y[2], z[2], 0, d[0], d[1], d[2], 1]


def flatness(pitch_deg, fov_deg):
    a = math.radians(pitch_deg) + math.atan(0.5 * math.tan(math.radians(fov_deg) / 2))
    return min(0.6, max(0.25, math.sin(a)))


def graded(rgb, sat=0.75, dim=0.8):
    c = [v / 255.0 for v in rgb]
    lum = 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
    return tuple(round(min(1.0, max(0.0, (lum + sat * (v - lum)) * dim)) * 255) for v in c)


def pitched(pitch_deg, eye=(0.0, 1.0, 5.0)):
    a = math.radians(pitch_deg)
    return look_at(eye, (eye[0], eye[1] - 5 * math.sin(a), eye[2] - 5 * math.cos(a)))


def align(buf):
    buf += b'\0' * (-len(buf) % 16)


def quad(verts, idx, corners, colour=0x80808080):
    base = len(verts)
    for (x, y, z), (u, v) in zip(corners, ((0, 0), (1, 0), (1, 1), (0, 1))):
        verts.append(struct.pack('<3f3f2fI', x, y, z, 0, 0, 1, u, v, colour))
    idx += [base, base + 1, base + 2, base, base + 2, base + 3]
    return len(idx) - 6, 6


def bgra_levels(w, h, mips, bgra):
    out, lw, lh = [], w, h
    for _ in range(mips):
        out.append((lw, lh, lw * 4, bytes(bgra) * (lw * lh)))
        lw, lh = max(1, lw // 2), max(1, lh // 2)
    return out


def bc1_levels(w, h, colour565):
    block = struct.pack('<HHI', colour565, colour565, 0)
    bw, bh = max(1, (w + 3) // 4), max(1, (h + 3) // 4)
    return [(w, h, bw * 8, block * (bw * bh))]


def tilted_square(cx, cy, z, half, degrees):
    a = math.radians(degrees)
    c, s = math.cos(a), math.sin(a)
    return [(cx + c * x - s * y, cy + s * x + c * y, z) for x, y in ((-half, -half), (half, -half), (half, half),
                                                                     (-half, half))]


EDGE_QUAD = (tilted_square(-2.6, 2.4, 0.3, 0.7, 25.0), 0x80808080, 2, 0)
EDGE_BOX = (60, 5, 240, 170)   # x0, y0, x1, y1 at 640 x 360


def build_pack(map_name=b'rbn1009', cameras=None, textures=None, extra_draws=(), material_textures=(0, 1, -1),
               extra_quads=()):
    verts, idx, draws = [], [], []
    s0, c0 = quad(verts, idx, [(-6, -3, 0), (6, -3, 0), (6, 5, 0), (-6, 5, 0)][::-1])
    draws.append((s0, c0, 0, 0))
    s1, c1 = quad(verts, idx, [(-0.6, 0.4, 1), (0.6, 0.4, 1), (0.6, 1.6, 1), (-0.6, 1.6, 1)][::-1])
    draws.append((s1, c1, 1, 0))
    s2, c2 = quad(verts, idx, [(2, -1, 0.5), (3, -1, 0.5), (3, 3, 0.5), (2, 3, 0.5)][::-1])
    draws.append((s2, c2, 2, 8))
    s3, c3 = quad(verts, idx, [(-3, -1, 0.6), (-2, -1, 0.6), (-2, 0, 0.6), (-3, 0, 0.6)][::-1], 0x40000000)
    draws.append((s3, c3, 2, 4 | 1))
    for corners, colour, mat, flags in extra_quads:
        sk, ck = quad(verts, idx, corners, colour)
        draws.append((sk, ck, mat, flags))
    draws += list(extra_draws)
    if textures is None:
        textures = [(FMT_BGRA8, bgra_levels(4, 4, 3, (0, 0, 255, 255))), (FMT_BC1, bc1_levels(8, 8, 0x07E0))]
    if cameras is None:
        cameras = [(b'menu', look_at((0, 1, 5), (0, 1, 0)), math.radians(60), 16 / 9, 0.1, 200.0)]
    out = bytearray(160)
    vo = len(out); out += b''.join(verts); align(out)
    io = len(out); out += struct.pack(f'<{len(idx)}I', *idx); align(out)
    do = len(out)
    for start, count, mat, flags in draws:
        out += struct.pack('<6I2HI6fif', start, count, 0, len(verts), mat, flags, 0, 0, 0, *([0.0] * 6), 0, 0.0)
    align(out)
    mo = len(out)
    for t in material_textures:
        out += struct.pack('<iI4f4fII', t, 0x8C, 1, 1, 1, 1, 0, 0.3, 0.6, 0.4, 0, 0)
    align(out)
    co = len(out)
    for name, view, fov, aspect, near, far in cameras:
        out += name.ljust(16, b'\0') + struct.pack('<16f', *view) + struct.pack('<4f', fov, aspect, near, far)
        out += b'\0' * 16
    align(out)
    to = len(out)
    out += b'\0' * (64 * len(textures))
    align(out)
    for k, (fmt, levels) in enumerate(textures):
        mt = len(out)
        out += b'\0' * (16 * len(levels)); align(out)
        name_at = len(out); out += b'tex%d\0' % k; align(out)
        dds_at = len(out)
        out += b'DDS ' + b'\0' * 144
        data_at = len(out)
        for j, (lw, lh, pitch, data) in enumerate(levels):
            struct.pack_into('<3I2H', out, mt + 16 * j, len(out), len(data), pitch, lw, lh)
            out += data
        dds_size = len(out) - dds_at
        data_size = len(out) - data_at
        align(out)
        struct.pack_into('<16I', out, to + 64 * k, fmt, levels[0][0], levels[0][1], len(levels), 0, dds_at, dds_size,
                         data_at, data_size, mt, name_at, levels[0][0], levels[0][1], 0, 1, 0)
    hdr = struct.pack('<4sIIIII', b'BDPK', 1, 160, 1, len(out), 0)
    hdr += struct.pack('<7I', 36, len(verts), len(idx), len(draws), len(material_textures), len(textures), len(cameras))
    hdr += struct.pack('<6I', vo, io, do, mo, to, co) + struct.pack('<6f', -6, -3, 0, 6, 5, 1)
    hdr += struct.pack('<4I', 64, 48, 64, 112) + map_name.ljust(16, b'\0') + b'\x11' * 8
    out[:len(hdr)] = hdr
    return seal(out)


def alpha_columns(bgr, alphas):
    rows = b''.join(bytes(bgr) + bytes([a]) for a in alphas)
    return [(4, 4, 16, rows * 4), (2, 2, 8, (bytes(bgr) + bytes([alphas[0]]) + bytes(bgr) + bytes([alphas[3]])) * 2),
            (1, 1, 4, bytes(bgr) + bytes([alphas[0]]))]


V2_TEXTURES = [(FMT_BGRA8, bgra_levels(4, 4, 3, (0, 0, 255, 255))), (FMT_BC1, bc1_levels(8, 8, 0x07E0)),
               (FMT_BGRA8, alpha_columns((255, 0, 0), (255, 255, 64, 64)))]
V2_MATERIALS = (0, 1, -1, 2)
WALL = ([(-6, -3, 0), (6, -3, 0), (6, 5, 0), (-6, 5, 0)], 0x80808080, 0)
GLASS = ([(-1, 0, 1), (1, 0, 1), (1, 2, 1), (-1, 2, 1)], 0x80808080, 3)
BEHIND = ([(-1.5, -0.5, 0.5), (1.5, -0.5, 0.5), (1.5, 2.5, 0.5), (-1.5, 2.5, 0.5)], 0x80808080, 1)
GLASS_LEFT, GLASS_RIGHT = (270, 180), (370, 180)


def build_pack_v2(draws, textures=None, materials=V2_MATERIALS, header_flags=3, cameras=None):
    verts, idx, recs = [], [], []
    for d in draws:
        corners, colour, mat, flags, ref = d[:5]
        obj = d[5] if len(d) > 5 else (0 if flags & PS2_STATE else NO_OBJECT)
        start, count = quad(verts, idx, corners, colour)
        recs.append((start, count, mat, flags, ref, obj))
    textures = V2_TEXTURES if textures is None else textures
    if cameras is None:
        cameras = [(b'menu', look_at((0, 1, 5), (0, 1, 0)), math.radians(60), 16 / 9, 0.1, 200.0)]
    out = bytearray(160)
    vo = len(out); out += b''.join(verts); align(out)
    io = len(out); out += struct.pack(f'<{len(idx)}I', *idx); align(out)
    do = len(out)
    for start, count, mat, flags, ref, obj in recs:
        ps2 = 0x07000000 if obj != NO_OBJECT else 0
        out += struct.pack('<6I2HI6fif', start, count, 0, len(verts), mat, flags, 0, 0, 0, *([0.0] * 6), 0, ref)
        out += struct.pack('<3If', obj, ps2, 0x60 if obj != NO_OBJECT else 0, 0.0)
    align(out)
    mo = len(out)
    for t in materials:
        out += struct.pack('<iI4f4fII', t, 0x8C, 1, 1, 1, 1, 0, 0.3, 0.6, 0.4, 0, 0)
    align(out)
    co = len(out)
    for name, view, fov, aspect, near, far in cameras:
        out += name.ljust(16, b'\0') + struct.pack('<16f', *view) + struct.pack('<4f', fov, aspect, near, far)
        out += b'\0' * 16
    align(out)
    to = len(out)
    out += b'\0' * (64 * len(textures))
    align(out)
    for k, (fmt, levels) in enumerate(textures):
        mt = len(out)
        out += b'\0' * (16 * len(levels)); align(out)
        name_at = len(out); out += b'tex%d\0' % k; align(out)
        dds_at = len(out)
        out += b'DDS ' + b'\0' * 144
        data_at = len(out)
        for j, (lw, lh, pitch, data) in enumerate(levels):
            struct.pack_into('<3I2H', out, mt + 16 * j, len(out), len(data), pitch, lw, lh)
            out += data
        dds_size = len(out) - dds_at
        data_size = len(out) - data_at
        align(out)
        struct.pack_into('<16I', out, to + 64 * k, fmt, levels[0][0], levels[0][1], len(levels), 1, dds_at, dds_size,
                         data_at, data_size, mt, name_at, levels[0][0], levels[0][1], 0, 1, 0)
    hdr = struct.pack('<4sIIIII', b'BDPK', 2, 160, header_flags, len(out), 0)
    hdr += struct.pack('<7I', 36, len(verts), len(idx), len(recs), len(materials), len(textures), len(cameras))
    hdr += struct.pack('<6I', vo, io, do, mo, to, co) + struct.pack('<6f', -6, -3, 0, 6, 5, 1)
    hdr += struct.pack('<4I', 80, 48, 64, 112) + b'rbn1009'.ljust(16, b'\0') + b'\x11' * 8
    out[:len(hdr)] = hdr
    return seal(out)


def seal(buf):
    buf = bytearray(buf)
    struct.pack_into('<I', buf, 20, zlib.crc32(bytes(buf[160:])) & 0xFFFFFFFF)
    return bytes(buf)


def field_offsets(pack):
    keys = ('vo', 'io', 'do', 'mo', 'to', 'co')
    return dict(zip(keys, struct.unpack_from('<6I', pack, 52)))


def patch(pack, offset, fmt, *values, reseal=True):
    buf = bytearray(pack)
    struct.pack_into(fmt, buf, offset, *values)
    return seal(buf) if reseal else bytes(buf)


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = fresh_test_dll()
        for name, (args, res) in SIG.items():
            fn = getattr(cls.d, name)
            fn.argtypes, fn.restype = args, res

    def parse(self, data, map_name=b'rbn1009', fallback=0):
        out = ParseOut()
        e = self.d.ILCT_BdParse(data, len(data), map_name, fallback, ctypes.byref(out))
        self.assertNotEqual(e, NO_MEMORY)
        return e, out


# ---- the pack check --------------------------------------------------------------------------------------------------
@native_test
class PackCheckTest(Base):
    def test_layouts(self):
        sizes = (u32 * 4)()
        n = self.d.ILCT_BdPackSizes(sizes, 4)
        self.assertEqual(tuple(sizes[:n]), (ctypes.sizeof(PackCounters), ctypes.sizeof(PackStatus),
                                            ctypes.sizeof(SceneStatus), ctypes.sizeof(ParseOut)))

    def test_the_crc_is_zlibs(self):
        data = os.urandom(1000)
        self.assertEqual(self.d.ILCT_BdCrc(data, len(data)), zlib.crc32(data) & 0xFFFFFFFF)

    def test_a_good_pack_is_accepted_with_its_menu_camera(self):
        e, out = self.parse(build_pack())
        self.assertEqual(e, PK_OK)
        self.assertEqual((out.draws, out.textures, out.camera_source), (4, 2, 1))
        self.assertAlmostEqual(out.cot, 1 / math.tan(math.radians(30)), places=4)
        self.assertEqual((round(out.near_z, 3), out.far_z), (0.1, 200.0))
        self.assertEqual(out.texture_bytes, 64 + 16 + 4 + 32)

    def test_no_menu_camera_uses_the_zone_pose_or_refuses(self):
        pack = build_pack(cameras=[(b'bar', look_at((0, 1, 5), (0, 1, 0)), 0.8, 1.7, 0.1, 200.0)])
        self.assertEqual(self.parse(pack)[0], PK_NO_CAMERA)
        e, out = self.parse(pack, fallback=1)
        self.assertEqual((e, out.camera_source), (PK_OK, 2))
        want = look_at((65.948, 1.820, 45.809), (61.069, 0.780, 45.468))
        for k in range(16):
            self.assertAlmostEqual(out.view[k], want[k], places=4, msg=f'view[{k}]')
        self.assertAlmostEqual(out.cot, 1 / math.tan(math.radians(28)), places=4)

    def test_another_map_is_refused(self):
        self.assertEqual(self.parse(build_pack(map_name=b'grm0118'))[0], PK_MAP_NAME)

    def test_every_truncation_is_refused(self):
        pack = build_pack()
        cuts = sorted(set(range(0, 200)) | set(range(0, len(pack), 97)) | {len(pack) - 1})
        for n in cuts:
            e, _ = self.parse(pack[:n])
            self.assertNotEqual(e, PK_OK, f'truncated to {n} bytes')
            self.assertIn(e, (PK_SHORT, PK_FILE_SIZE), n)

    def test_a_flipped_byte_anywhere_is_refused(self):
        pack = build_pack()
        informational = set(range(76, 100)) | set(range(132, 140))   # world bounds, the source hash prefix
        for at in [k for k in range(160) if k not in informational] + list(range(160, len(pack), 53)):
            buf = bytearray(pack)
            buf[at] ^= 0x5A
            e, _ = self.parse(bytes(buf))
            self.assertNotEqual(e, PK_OK, f'byte {at} flipped')

    def test_header_fields(self):
        pack = build_pack()
        cases = [
            (0, '<4s', (b'BDPX',), PK_MAGIC, False), (4, '<I', (3,), PK_VERSION, False),
            (4, '<I', (2,), PK_HEADER, False),
            (8, '<I', (128,), PK_HEADER, False), (12, '<I', (3,), PK_HEADER, False),
            (100, '<I', (60,), PK_HEADER, False), (140, '<B', (1,), PK_HEADER, False),
            (16, '<I', (len(pack) + 4,), PK_FILE_SIZE, False), (24, '<I', (32,), PK_STRIDE, True),
            (28, '<I', (0,), PK_COUNTS, True), (32, '<I', (7,), PK_COUNTS, True), (36, '<I', (0,), PK_COUNTS, True),
            (36, '<I', (5000,), PK_COUNTS, True), (44, '<I', (300,), PK_COUNTS, True),
            (52, '<I', (168,), PK_SECTION, True), (56, '<I', (0x7FFFFFF0,), PK_SECTION, True),
        ]
        for off, fmt, vals, want, header_only in cases:
            with self.subTest(offset=off, value=vals):
                data = patch(pack, off, fmt, *vals, reseal=header_only)
                self.assertEqual(self.parse(data)[0], want)
        self.assertEqual(self.parse(patch(pack, 76, '<f', float('inf'), reseal=False))[0], PK_HEADER, 'bounds finite')
        self.assertEqual(self.parse(patch(pack, 76, '<f', 9.0, reseal=False))[0], PK_HEADER, 'min above max')
        self.assertEqual(self.parse(patch(pack, 126, '<B', 1, reseal=False))[0], PK_HEADER, 'name padding zero')
        unterminated = patch(pack, 116, '<16s', b'rbn1009_and_more', reseal=False)
        self.assertEqual(self.parse(unterminated, map_name=None)[0], PK_HEADER)
        crc = bytearray(pack)
        crc[-1] ^= 1
        self.assertEqual(self.parse(bytes(crc))[0], PK_CRC)

    def test_record_fields(self):
        pack = build_pack()
        o = field_offsets(pack)
        to = o['to']
        mip0 = struct.unpack_from('<I', pack, to + 36)[0]
        cases = [
            ('an index past the vertices', o['io'] + 4, '<I', (9999,), PK_INDEX),
            ('a draw past the indices', o['do'] + 4, '<I', (60,), PK_DRAW),
            ('a draw of no whole triangle', o['do'] + 4, '<I', (4,), PK_DRAW),
            ('a draw with no material', o['do'] + 16, '<I', (3,), PK_DRAW),
            ('a material past the textures', o['mo'], '<i', (2,), PK_MATERIAL),
            ('a material below -1', o['mo'], '<i', (-2,), PK_MATERIAL),
            ('an unknown format', to, '<I', (28,), PK_TEXTURE_FORMAT),
            ('a cube', to + 16, '<I', (4,), PK_TEXTURE_FORMAT),
            ('two faces', to + 56, '<I', (2,), PK_TEXTURE_FORMAT),
            ('a BC edge not a multiple of 4', to + 64 + 4, '<I', (6,), PK_TEXTURE_SIZE),
            ('more mips than the chain', to + 12, '<I', (4,), PK_TEXTURE_SIZE),
            ('an edge above 4096', to + 4, '<I', (8192,), PK_TEXTURE_SIZE),
            ('data not right after its DDS header', to + 28, '<I', (struct.unpack_from('<I', pack, to + 20)[0] + 4,),
             PK_SECTION),
            ('a mip pitch', mip0 + 8, '<I', (15,), PK_MIP),
            ('a mip size', mip0 + 4, '<I', (60,), PK_MIP),
            ('a mip edge', mip0 + 12, '<H', (8,), PK_MIP),
            ('a mip outside its data', mip0, '<I', (len(pack) - 8,), PK_MIP),
            ('a camera fov of 0', o['co'] + 80, '<f', (0.0,), PK_CAMERA),
            ('a camera matrix NaN', o['co'] + 16, '<f', (float('nan'),), PK_CAMERA),
            ('a camera far before near', o['co'] + 92, '<f', (0.05,), PK_CAMERA),
            ('a camera name not terminated', o['co'], '<16s', (b'menu_camera_long',), PK_CAMERA),
        ]
        for what, off, fmt, vals, want in cases:
            with self.subTest(what):
                self.assertEqual(self.parse(patch(pack, off, fmt, *vals))[0], want)

    def test_the_budget(self):
        big = [(FMT_BC1, bc1_levels(4096, 4096, 0x001F)) for _ in range(5)]   # 40 MiB
        big.append((FMT_BC1, bc1_levels(4096, 2048, 0x001F)))   # + 4 MiB
        big.append((FMT_BC1, bc1_levels(2048, 2048, 0x001F)))   # + 2 MiB: exactly 46 MiB
        fits = build_pack(textures=big, material_textures=(0, 1, -1))
        self.assertLess(len(fits), FILE_MAX)
        self.assertEqual(self.parse(fits)[0], PK_OK, '46 MiB of textures fit')
        big.append((FMT_BGRA8, bgra_levels(4, 4, 1, (1, 2, 3, 4))))
        pack = build_pack(textures=big, material_textures=(0, 1, -1))
        self.assertLess(len(pack), FILE_MAX)
        self.assertEqual(self.parse(pack)[0], PK_BUDGET, '46 MiB of textures at most')
        one = build_pack(textures=[(FMT_BC1, bc1_levels(4096, 4096, 0x001F) + bc1_levels(2048, 2048, 0x001F)),
                                   (FMT_BC1, bc1_levels(8, 8, 0x07E0))])
        self.assertEqual(self.parse(one)[0], PK_TEXTURE_BYTES, '8 MiB per texture at most (here 10 MiB)')
        huge = bytearray(FILE_MAX + 16)
        huge[:160] = build_pack()[:160]
        struct.pack_into('<I', huge, 16, len(huge))
        self.assertEqual(self.parse(bytes(huge))[0], PK_FILE_SIZE, 'above 50 MiB')

    def test_random_body_mutations_with_a_fresh_crc_never_read_outside(self):
        rng = random.Random(1209)
        pack = build_pack()
        results = set()
        for _ in range(400):
            buf = bytearray(pack)
            for _ in range(rng.randint(1, 6)):
                at = rng.randrange(160, len(buf))
                buf[at] = rng.randrange(256)
            e, _ = self.parse(seal(buf))
            results.add(e)
        self.assertIn(PK_OK, results, 'some mutations only touch vertex data')
        self.assertGreater(len(results), 3)

    def test_a_format_2_pack_and_its_draw_states(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        glass = GLASS + (G_BLEND | B_ALPHA | TWO_PASS | PS2_STATE, 0.75)
        good = build_pack_v2([wall, glass])
        e, out = self.parse(good)
        self.assertEqual((e, out.draws), (PK_OK, 2))
        self.assertEqual(self.parse(build_pack_v2([WALL + (G_OPAQUE, 0.0)], header_flags=1))[0], PK_OK,
                         'no PS2 table: fallback states only')
        bad = {
            'an unknown flag bit': [WALL + (G_OPAQUE | (1 << 15), 0.0)],
            'groups out of order': [glass, wall],
            'a sky without NO_ZTEST': [WALL + (G_SKY | PS2_STATE, 0.0)],
            'NO_ZTEST outside the sky group': [WALL + (G_BLEND | NO_ZTEST | NO_ZWRITE | ALPHA_TEST | PS2_STATE, 0.0)],
            'NO_ZTEST that writes depth': [WALL + (G_SKY | NO_ZTEST | ALPHA_TEST | PS2_STATE, 0.0)],
            'a blended opaque draw': [WALL + (G_OPAQUE | B_ALPHA | PS2_STATE, 0.0)],
            'a two-pass opaque draw': [WALL + (G_OPAQUE | TWO_PASS | PS2_STATE, 0.0)],
            'two-pass with an alpha test': [GLASS + (G_BLEND | B_ALPHA | TWO_PASS | ALPHA_TEST | PS2_STATE, 0.75)],
            'two-pass without blend or depth write': [GLASS + (G_BLEND | TWO_PASS | NO_ZWRITE | PS2_STATE, 0.75)],
            'add outside its group': [GLASS + (G_BLEND | B_ADD | PS2_STATE, 0.0)],
            'the add group without add': [GLASS + (G_ADDSUB | B_ALPHA | PS2_STATE, 0.0)],
            'ALT_STATE without a PS2 object': [WALL + (G_OPAQUE | ALT_STATE, 0.0)],
            'a PS2 state without an object': [WALL + (G_OPAQUE | PS2_STATE, 0.0, NO_OBJECT)],
            'an object without the PS2 flag': [WALL + (G_OPAQUE, 0.0, 3)],
            'a NaN reference': [WALL + (G_OPAQUE | ALPHA_TEST | PS2_STATE, float('nan'))],
            'a negative reference': [WALL + (G_OPAQUE | ALPHA_TEST | PS2_STATE, -0.5)],
            'a huge reference': [WALL + (G_OPAQUE | ALPHA_TEST | PS2_STATE, 4096.0)],
        }
        for what, draws in bad.items():
            with self.subTest(what):
                self.assertEqual(self.parse(build_pack_v2(draws))[0], PK_DRAW_STATE)
        self.assertEqual(self.parse(build_pack_v2([wall], header_flags=1))[0], PK_DRAW_STATE,
                         'a PS2 state in a pack whose header says it has none')
        self.assertEqual(self.parse(build_pack_v2([wall], header_flags=7))[0], PK_HEADER)
        self.assertEqual(self.parse(patch(good, 100, '<I', 64, reseal=False))[0], PK_HEADER, 'v2 draws are 80 bytes')
        self.assertEqual(self.parse(patch(good, 4, '<I', 3, reseal=False))[0], PK_VERSION)
        self.assertEqual(self.parse(patch(build_pack(), 12, '<I', 3, reseal=False))[0], PK_HEADER,
                         'format 1 has no PS2 header bit')
        do = field_offsets(good)['do']
        self.assertEqual(self.parse(patch(good, do + 80 + 68, '<I', 0x12345678))[0], PK_OK, 'raw PS2 flags are data')
        self.assertEqual(self.parse(patch(good, do + 76, '<f', float('inf')))[0], PK_DRAW_STATE, 'raw threshold finite')

    def test_format_2_truncations_and_mutations(self):
        pack = build_pack_v2([WALL + (G_OPAQUE | PS2_STATE, 0.0), GLASS + (G_BLEND | B_ALPHA | TWO_PASS | PS2_STATE, 0.75),
                              BEHIND + (G_ADDSUB | B_ADD | PS2_STATE, 0.0)])
        for n in sorted(set(range(0, 200)) | set(range(0, len(pack), 61)) | {len(pack) - 1}):
            self.assertIn(self.parse(pack[:n])[0], (PK_SHORT, PK_FILE_SIZE), n)
        rng = random.Random(1210)
        do = field_offsets(pack)['do']
        results = set()
        for _ in range(400):
            buf = bytearray(pack)
            for _ in range(rng.randint(1, 4)):
                at = rng.choice((do + rng.randrange(240), rng.randrange(160, len(buf))))
                buf[at] = rng.randrange(256)
            results.add(self.parse(seal(buf))[0])
        self.assertIn(PK_DRAW_STATE, results)
        self.assertGreater(len(results), 3)

    @unittest.skipUnless(REAL_PACK, 'ILC_BACKDROP_PACK not set')
    def test_the_real_pack(self):
        data = Path(REAL_PACK).read_bytes()
        t0 = time.perf_counter()
        e, out = self.parse(data)
        ms = (time.perf_counter() - t0) * 1000
        self.assertEqual(e, PK_OK)
        self.assertEqual((out.draws, out.textures, out.camera_source), (400, 71, 1))
        self.assertLessEqual(len(data) + 0, FILE_MAX)
        self.assertLess(ms, 500, f'check took {ms:.0f} ms')
        print(f'\n  real pack: {len(data)} bytes, {out.texture_bytes} texture bytes, checked in {ms:.0f} ms')


# ---- the loader's lifetime and the scene on WARP ------------------------------------------------------------------
@native_test
class SceneTest(Base):
    def setUp(self):
        d = self.d
        d.ILCT_BdReset()
        self.tmp = tempfile.TemporaryDirectory(prefix='ilc-bdpk-')
        self.x64 = Path(self.tmp.name) / 'x64'
        self.folder = self.x64 / 'scripts' / 'config' / 'IvaliceLegacy' / 'backdrops'
        self.folder.mkdir(parents=True)
        self.texture = u64(0)
        self.renderer = d.ILCT_BdWarpInit(W, H, DXGI_R8G8B8A8_UNORM, ctypes.byref(self.texture))
        if self.renderer == 0:
            self.skipTest('no D3D11 WARP device here')
        self.tex = ctypes.create_string_buffer(0x100)
        self.handle = ctypes.create_string_buffer(0x10)
        struct.pack_into('<QB', self.handle, 0, ctypes.addressof(self.tex), 0)
        struct.pack_into('<II', self.tex, 0x28, W, H)
        struct.pack_into('<I', self.tex, 0x30, 1)
        struct.pack_into('<I', self.tex, 0x18, 0x100)
        struct.pack_into('<Q', self.tex, 0x38, self.texture.value)
        d.ILCT_BdWorld(ctypes.addressof(self.handle), self.renderer, SCENE_DST)
        d.ILCT_BdSize(W, H)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(SCENE_CHOICE)
        d.ILCT_BdForceLocation(304)
        d.ILCT_BdPackRoot(str(self.x64))
        d.ILCT_BdPackInline(1)
        d.ILCT_BdForceField(0)
        d.ILCT_BdFade(0, -1)
        d.ILCT_BdTimer(0)
        d.ILCT_BdGrade(0)   # exact image colours here; GradeOvalTest covers the grade and the ovals

    def tearDown(self):
        self.d.ILCT_BdReset()
        self.d.ILCT_BdWarpFree()
        self.tmp.cleanup()

    def write_pack(self, data, name='rbn1009.bdpk'):
        (self.folder / name).write_bytes(data)
        self.d.ILCT_BdCacheDrop()

    def pack_status(self):
        s = PackStatus()
        self.d.ILCT_BdPackStatus(ctypes.byref(s))
        return s

    def pack_stats(self):
        s = PackCounters()
        self.d.ILCT_BdPackStats(ctypes.byref(s))
        return s

    def scene(self):
        s = SceneStatus()
        self.d.ILCT_BdSceneStatus(ctypes.byref(s))
        return s

    def status(self):
        s = tbd.Status()
        self.d.ILCT_BdStatus(ctypes.byref(s))
        return s

    def stats(self):
        s = tbd.Counters()
        self.d.ILCT_BdStats(ctypes.byref(s))
        return s

    def calls(self):
        ids, a, b, c = (u32 * 64)(), (u64 * 64)(), (u64 * 64)(), (u64 * 64)()
        n = self.d.ILCT_BdCalls(ids, a, b, c, 64)
        return [(ids[k], a[k], b[k], c[k]) for k in range(n)]

    def pixels(self):
        buf = (u32 * (W * H))()
        self.assertEqual(self.d.ILCT_BdWarpRead(buf, W * H), W * H)
        return buf

    def rgb(self, buf, x, y):
        v = buf[y * W + x]
        return v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF

    def open_menu(self, frames=40):
        d = self.d
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        for _ in range(frames):
            d.ILCT_BdFrame(self.renderer)
            if self.status().ready:
                break

    def close_menu(self):
        d = self.d
        d.ILCT_BdMenuClosed()
        for _ in range(RELEASE_FRAMES + 1):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        d.ILCT_BdPackStep(0)

    # -- lifetime --
    def test_open_draws_the_scene_once_then_composites_each_frame(self):
        d = self.d
        self.write_pack(build_pack())
        self.assertEqual(d.ILCT_BdPackWanted(), 0)
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdPackWanted(), 0b11, 'no image yet: generation 1, on')
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'nothing read yet: black')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual(self.stats().scene_waits, 1, 'the render thread waits, it does not read')
        d.ILCT_BdPackStep(0)
        st = self.pack_status()
        self.assertEqual((st.state, st.why, st.draws, st.textures, st.camera_source), (PS_READY, 0, 4, 2, 1))
        self.assertEqual(d.ILCT_BdPackResident(), 1)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'uploaded, made into the image and copied')
        frames = 1
        while self.scene().phase == PH_UPLOADING and frames < 100:   # the 2 ms upload budget on a loaded host
            self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
            frames += 1
        sc = self.scene()
        self.assertEqual((sc.phase, sc.textures, sc.scenes, sc.draws, sc.bakes, sc.bake_where, sc.copies),
                         (PH_NONE, 2, 1, 4, 1, BW_OPEN, 1), 'the scene objects are freed once the image exists')
        self.assertEqual((sc.cache_w, sc.cache_h, sc.cache_format, sc.cache_flat_x1000, sc.cache_bytes),
                         (W, H, DXGI_R8G8B8A8_UNORM, round(flatness(0.0, 60.0) * 1000), W * H * 4))
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'the want ends with the image')
        s = self.status()
        self.assertEqual((s.ready, s.kind, s.why, s.width, s.height), (1, 2, 0, W, H))
        self.assertEqual((self.stats().opens_late, self.stats().opens_ready), (1, 0))
        d.ILCT_BdPackStep(0)
        self.assertEqual(d.ILCT_BdPackResident(), 0, 'the pack bytes are freed')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'a static camera: nothing more to do')
        self.calls()
        self.assertEqual(d.ILCT_BdComposite(CTX), 1)
        self.assertIn((3, CTX, ctypes.addressof(self.tex), SCENE_DST), self.calls())
        px = self.pixels()
        self.assertEqual(self.rgb(px, W // 2, H // 2), (0, 255, 0), 'the near panel, BC1 green, neutral colour')
        self.assertEqual(self.rgb(px, 40, 40), (255, 0, 0), 'the wall, B8G8R8A8 red')
        self.assertEqual(self.rgb(px, int(W * 0.79), H // 2), (255, 255, 255), 'the white strip, no texture')

    def test_a_sub_page_copies_the_image_again(self):
        d = self.d
        self.write_pack(build_pack())
        self.open_menu()
        self.assertEqual(self.status().ready, 1)
        d.ILCT_BdPage()
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        self.assertEqual(self.status().state, NONE)
        self.assertNotEqual(d.ILCT_BdCacheKey(), 0, 'the image stays while the menu is open')
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.scenes, sc.copies, self.pack_stats().started), (1, 1, 2, 1),
                         'a new handle, the image copied, the scene drawn and the file read once')
        self.assertEqual((self.stats().opens_late, self.stats().opens_ready), (1, 0), 'a sub-page is not an open')

    def test_close_keeps_only_the_image_and_reopen_copies_it(self):
        d = self.d
        self.write_pack(build_pack())
        self.open_menu()
        first = list(self.pixels())
        self.close_menu()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0)
        self.assertEqual((self.scene().phase, d.ILCT_BdPackResident()), (PH_NONE, 0))
        self.assertEqual(self.status().state, NONE)
        self.assertIn(2, [c[0] for c in self.calls()], 'the handle went back with 0x182CA0')
        self.assertNotEqual(d.ILCT_BdCacheKey(), 0)
        upload_frames = self.scene().upload_frames
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'the image is there: no pack wanted')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.upload_frames, sc.bakes, sc.copies), (1, upload_frames, 1, 2),
                         'ready on the first render frame, nothing uploaded, nothing drawn')
        self.assertEqual((self.pack_stats().started, self.pack_stats().loaded), (1, 1))
        self.assertEqual((self.stats().opens_late, self.stats().opens_ready), (1, 1))
        self.assertEqual(list(self.pixels()), first, 'the same picture')

    def test_a_close_before_the_upload_makes_the_image_in_the_field(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        self.assertEqual(d.ILCT_BdPackResident(), 1)
        d.ILCT_BdMenuClosed()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 1, 'the close does not cancel the pack')
        d.ILCT_BdForceField(1)   # back in the field: the HUD shows
        d.ILCT_BdTick()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        sc = self.scene()
        self.assertEqual((sc.bakes, sc.bake_where, sc.phase, sc.cache_w, sc.cache_h), (1, BW_FIELD, PH_NONE, W, H))
        d.ILCT_BdPackStep(0)
        self.assertEqual((d.ILCT_BdPackResident(), d.ILCT_BdPackWanted() & 1), (0, 0))

    def test_a_pack_of_an_older_open_is_handed_back_unread(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        self.assertEqual(self.pack_status().state, PS_READY)
        d.ILCT_BdForceLocation(305)
        d.ILCT_BdTick()   # another zone drops generation 1 before the co-op beat freed its pack
        d.ILCT_BdForceLocation(304)
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdPackWanted(), (3 << 1) | 1)
        d.ILCT_BdFrame(self.renderer)
        self.assertEqual(self.scene().phase, PH_NONE, 'generation 1 is not uploaded for generation 3')
        freed = self.pack_stats().freed
        d.ILCT_BdPackStep(0)
        self.assertEqual(self.pack_stats().freed, freed + 1, 'handed back to the co-op thread and freed there')
        self.open_menu()
        self.assertEqual((self.status().ready, self.pack_stats().loaded), (1, 2))

    def test_a_new_area_drops_the_pack(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdTick()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 1, 'same location: kept')
        d.ILCT_BdForceLocation(305)
        d.ILCT_BdTick()
        self.assertEqual((d.ILCT_BdPackWanted() & 1, self.stats().area_drops), (0, 1))
        d.ILCT_BdFrame(self.renderer)
        self.assertEqual((self.scene().phase, self.scene().bakes), (PH_NONE, 0))
        d.ILCT_BdPackStep(0)
        self.assertEqual(d.ILCT_BdPackResident(), 0)

    def test_another_location_of_the_same_zone_keeps_the_pack_and_the_image(self):
        d = self.d
        self.write_pack(build_pack(map_name=b'rbn1003'), name='rbn1003.bdpk')
        d.ILCT_BdForceLocation(295)
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdForceLocation(296)
        d.ILCT_BdTick()
        self.assertEqual((d.ILCT_BdPackWanted() & 1, self.stats().area_drops), (1, 0), 'same zone: kept')
        d.ILCT_BdForceLocation(295)
        self.open_menu()
        self.assertEqual(self.status().ready, 1)
        self.close_menu()
        key = d.ILCT_BdCacheKey()
        d.ILCT_BdForceLocation(296)
        d.ILCT_BdTick()
        d.ILCT_BdFrame(self.renderer)
        self.assertEqual(d.ILCT_BdCacheKey(), key, 'the image of the zone stays')
        self.open_menu()
        self.assertEqual((self.status().ready, self.pack_stats().started, self.scene().bakes), (1, 1, 1))

    def test_switching_the_option_frees_the_scene_and_takes_a_new_handle(self):
        d = self.d
        self.write_pack(build_pack())
        self.open_menu()
        d.ILCT_BdChoice(PATTERN)
        d.ILCT_BdStep(1)
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'the co-op beat drops the pack')
        d.ILCT_BdLive()
        self.assertEqual(self.status().state, RELEASING, 'the handle held the scene, not the card')
        d.ILCT_BdFrame(self.renderer)
        self.assertEqual((self.scene().phase, d.ILCT_BdCacheKey()), (PH_NONE, 0), 'the image goes with the option')
        d.ILCT_BdChoice(BLACK)
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)

    def test_the_worker_thread_reads_it(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdPackInline(0)
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        deadline = time.time() + 10
        while self.pack_status().state != PS_READY and time.time() < deadline:
            time.sleep(0.01)
            d.ILCT_BdPackStep(0)
        self.assertEqual(self.pack_status().state, PS_READY)
        self.assertEqual(d.ILCT_BdPackBusy(), 0)
        self.open_menu()
        self.assertEqual(self.status().ready, 1)

    def test_a_pack_read_after_the_option_went_off_is_discarded(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdPackInline(0)
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdChoice(BLACK)
        d.ILCT_BdStep(1)
        deadline = time.time() + 10
        while d.ILCT_BdPackBusy() and time.time() < deadline:
            time.sleep(0.01)
            d.ILCT_BdPackStep(0)
        d.ILCT_BdPackStep(0)
        st = self.pack_stats()
        self.assertEqual((st.loaded + st.discarded, d.ILCT_BdPackResident()), (1, 0))

    # -- the cached image: made in the field once the area settled, copied at the open --
    def field_tick(self):
        self.d.ILCT_BdTick()
        self.d.ILCT_BdMenuClosed()

    def settle(self, ticks=SETTLE_TICKS + 2):
        for _ in range(ticks):
            self.field_tick()

    def prebuild(self, frames=10):
        d = self.d
        d.ILCT_BdForceField(1)
        self.settle()
        d.ILCT_BdPackStep(0)
        for _ in range(frames):
            if d.ILCT_BdFrame(self.renderer) == 0:
                break
        d.ILCT_BdPackStep(0)

    def cache_pixels(self):
        buf = (u32 * (W * H))()
        self.assertEqual(self.d.ILCT_BdCacheRead(buf, W * H), W * H)
        return buf

    def test_the_image_is_made_once_the_hud_has_shown_in_the_zone_even_with_an_intermittent_beat(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdForceField(0)
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual(d.ILCT_BdPackWanted(), 0, 'not the field loop (a frontend, the menu): nothing wanted')
        d.ILCT_BdForceField(2)
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual(d.ILCT_BdPackWanted(), 0, 'the field loop, HUD never up in the zone (the load): nothing wanted')
        d.ILCT_BdForceField(1)
        self.field_tick()
        d.ILCT_BdForceField(2)   # the HUD beat drops out between frames
        self.settle(SETTLE_TICKS - 1)
        self.assertEqual(d.ILCT_BdPackWanted(), 0, 'still settling')
        self.field_tick()
        self.assertEqual((d.ILCT_BdPackWanted() & 1, self.stats().prebuilds), (1, 1), 'settled without a steady beat')
        d.ILCT_BdPackStep(0)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        sc = self.scene()
        key = d.ILCT_BdKeyOf(self.scene_zone_304(), W, H)
        self.assertEqual((sc.bakes, sc.bake_where, sc.phase, d.ILCT_BdCacheKey()), (1, BW_FIELD, PH_NONE, key))
        self.assertEqual((sc.cache_format, sc.cache_bytes), (DXGI_R8G8B8A8_UNORM, W * H * 4))
        print(f'\n  field image {W} x {H}: draw {sc.bake_us / 1000:.2f} ms on WARP, upload {sc.bake_upload_frames} frames')
        d.ILCT_BdPackStep(0)
        self.assertEqual((d.ILCT_BdPackWanted() & 1, d.ILCT_BdPackResident()), (0, 0), 'pack and want gone')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'nothing due in the field afterwards')
        self.settle(SETTLE_TICKS * 2)
        self.assertEqual((d.ILCT_BdPackWanted() & 1, self.stats().prebuilds), (0, 1), 'the image is there: no new want')
        px = self.cache_pixels()
        self.assertEqual(self.rgb(px, W // 2, H // 2), (0, 255, 0))
        self.assertEqual(self.rgb(px, 40, 40), (255, 0, 0))

    def test_a_zone_load_is_timed_from_the_location_change_to_the_hud(self):
        d = self.d
        d.ILCT_BdForceField(1)
        self.field_tick()
        self.assertEqual(self.stats().zone_loads, 0, 'the first location seen is no load')
        d.ILCT_BdForceLocation(295)
        d.ILCT_BdForceField(2)
        self.settle(5)
        self.assertEqual(self.stats().zone_loads, 0, 'loading: the HUD is not up')
        d.ILCT_BdForceField(1)
        self.field_tick()
        self.assertEqual(self.stats().zone_loads, 1, 'one load, ended by the first HUD frame')
        self.field_tick()
        self.assertEqual(self.stats().zone_loads, 1)
        d.ILCT_BdForceLocation(304)

    def test_a_zone_load_not_shown_within_60_s_is_not_reported(self):
        d = self.d
        d.ILCT_BdForceField(1)
        self.field_tick()
        d.ILCT_BdForceLocation(295)
        d.ILCT_BdForceField(2)
        self.field_tick()
        d.ILCT_BdAgeLoad(61000)
        self.field_tick()
        d.ILCT_BdForceField(1)
        self.field_tick()
        self.assertEqual(self.stats().zone_loads, 0, 'past the cutoff: dropped, not reported')
        d.ILCT_BdForceLocation(304)

    def test_a_hud_beat_from_before_the_location_change_proves_nothing(self):
        d = self.d
        d.ILCT_BdForceField(1)
        self.field_tick()
        d.ILCT_BdBeat(1)                 # the last beat is the old area's
        d.ILCT_BdForceLocation(295)
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual((d.ILCT_BdPackWanted() & 1, self.stats().zone_loads), (0, 0),
                         'no latch, no end of the load from a stale beat')
        d.ILCT_BdBeat(0)                 # a beat after the change
        self.field_tick()
        self.assertEqual(self.stats().zone_loads, 1)
        self.settle(SETTLE_TICKS + 1)
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 1)
        d.ILCT_BdForceLocation(304)

    def test_every_location_change_needs_the_hud_again(self):
        d = self.d
        self.write_pack(build_pack(map_name=b'rbn1003'), name='rbn1003.bdpk')
        d.ILCT_BdForceLocation(295)
        d.ILCT_BdForceField(1)
        self.field_tick()
        d.ILCT_BdForceField(2)
        self.settle(5)
        d.ILCT_BdForceLocation(296)      # a sibling location of the same zone, loading
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'same zone, new location: nothing during its load')
        d.ILCT_BdForceLocation(304)      # a zone where the HUD never shows
        self.settle(SETTLE_TICKS * 3)
        d.ILCT_BdForceLocation(295)      # back: the first zone loads again
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'A, B, A: nothing during the reload of A')
        d.ILCT_BdForceField(1)
        self.field_tick()
        d.ILCT_BdForceField(2)
        self.settle(SETTLE_TICKS + 1)
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 1, 'once the HUD has shown here')
        d.ILCT_BdForceLocation(304)

    def scene_zone_304(self):
        rows = json.loads((COOP_SRC.parent / 'tools' / 'backdrop_zones.json').read_text(encoding='utf-8'))['zones']
        return next(k for k, z in enumerate(rows) if 304 in z['locations'])

    def test_an_open_with_the_image_uploads_nothing_and_is_ready_at_once(self):
        d = self.d
        self.write_pack(build_pack())
        self.prebuild()
        image = list(self.cache_pixels())
        sc0, started = self.scene(), self.pack_stats().started
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'no pack wanted at the open')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        sc = self.scene()
        self.assertEqual(self.status().ready, 1, 'ready on the first render frame after the handle')
        self.assertEqual((sc.upload_frames, sc.bakes, sc.scenes, sc.copies - sc0.copies, self.pack_stats().started),
                         (sc0.upload_frames, 1, 1, 1, started), 'zero upload frames, no draw, one copy')
        self.assertEqual((self.stats().opens_ready, self.stats().opens_late, self.stats().fades), (1, 0, 0))
        self.assertEqual(d.ILCT_BdComposite(CTX), 1)
        self.assertEqual(list(self.pixels()), image, 'the pool texture holds the image exactly')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0)

    def test_the_field_image_equals_the_one_made_at_an_open(self):
        d = self.d
        self.write_pack(build_pack(extra_quads=[EDGE_QUAD]))
        self.open_menu()
        at_open = list(self.pixels())
        self.close_menu()
        d.ILCT_BdCacheDrop()
        self.prebuild()
        self.assertEqual(self.scene().bake_where, BW_FIELD)
        self.assertEqual(list(self.cache_pixels()), at_open)

    def test_the_image_goes_when_what_it_shows_changes(self):
        d = self.d
        self.write_pack(build_pack())
        self.write_pack(build_pack(map_name=b'rbn1003'), name='rbn1003.bdpk')
        changes = {
            'zone': (lambda: d.ILCT_BdForceLocation(295), lambda: d.ILCT_BdForceLocation(304)),
            'option': (lambda: d.ILCT_BdChoice(PATTERN), lambda: d.ILCT_BdChoice(SCENE_CHOICE)),
        }
        for name, (change, undo) in changes.items():
            with self.subTest(change=name):
                d.ILCT_BdCacheDrop()
                d.ILCT_BdForceField(0)
                self.field_tick()
                self.prebuild()
                self.assertNotEqual(d.ILCT_BdCacheKey(), 0)
                drops = self.scene().drops
                change()
                d.ILCT_BdTick()
                self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'due: the image is stale')
                self.assertEqual((d.ILCT_BdCacheKey(), self.scene().drops), (0, drops + 1))
                undo()
                d.ILCT_BdTick()
        with self.subTest(change='focus'):
            self.prebuild()
            key, drops = d.ILCT_BdCacheKey(), self.scene().drops
            d.ILCT_BdFocus(SOFT)
            d.ILCT_BdTick()
            self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'the focus is applied by the compose')
            self.assertEqual((d.ILCT_BdCacheKey(), self.scene().drops), (key, drops))

    def test_an_image_of_another_render_size_is_replaced_not_freed_by_a_read(self):
        d = self.d
        self.write_pack(build_pack())
        self.prebuild()
        old, drops = d.ILCT_BdCacheKey(), self.scene().drops
        d.ILCT_BdForceField(0)
        d.ILCT_BdSize(W, H + 2)
        self.field_tick()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'a size read alone frees nothing (no target reads 1920 x 1080)')
        self.assertEqual(d.ILCT_BdCacheKey(), old)
        self.prebuild()
        self.assertEqual(self.stats().prebuilds, 2, 'the key differs: the field makes it again')
        sc = self.scene()
        self.assertEqual((sc.bakes, sc.drops, sc.cache_w, sc.cache_h), (2, drops + 1, W, H + 2))
        self.assertEqual(d.ILCT_BdCacheKey(), d.ILCT_BdKeyOf(self.scene_zone_304(), W, H + 2))

    def test_an_image_of_another_device_is_dropped_at_the_open(self):
        d = self.d
        self.write_pack(build_pack())
        self.prebuild()
        fake = ctypes.create_string_buffer(64)
        real = ctypes.c_uint64.from_address(self.renderer + 0x108).value
        ctypes.c_uint64.from_address(self.renderer + 0x108).value = ctypes.addressof(fake)
        try:
            d.ILCT_BdLive()
            self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'the key still matches')
            self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
            self.assertEqual((d.ILCT_BdCacheKey(), self.status().ready), (0, 0), 'dropped, nothing copied')
        finally:
            ctypes.c_uint64.from_address(self.renderer + 0x108).value = real
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdPackWanted() & 1, 1, 'made again for this device')
        d.ILCT_BdPackStep(0)
        for _ in range(10):
            d.ILCT_BdFrame(self.renderer)
        self.assertEqual((self.status().ready, self.scene().bakes), (1, 2))

    def test_a_zone_change_while_the_pack_is_made(self):
        d = self.d
        self.write_pack(build_pack())
        self.write_pack(build_pack(map_name=b'rbn1003'), name='rbn1003.bdpk')
        for inline in (1, 0):
            with self.subTest(worker='inline' if inline else 'thread'):
                d.ILCT_BdCacheDrop()
                d.ILCT_BdForceLocation(304)
                d.ILCT_BdForceField(0)
                self.field_tick()
                d.ILCT_BdPackInline(inline)
                bakes = self.scene().bakes
                d.ILCT_BdForceField(1)
                self.settle()
                self.assertEqual(d.ILCT_BdPackWanted() & 1, 1)
                d.ILCT_BdPackStep(0)   # inline: built; thread: started
                d.ILCT_BdForceLocation(295)
                self.field_tick()
                self.assertEqual(d.ILCT_BdPackWanted() & 1, 0, 'the area change drops the want')
                for _ in range(3):
                    d.ILCT_BdFrame(self.renderer)
                deadline = time.time() + 10
                while d.ILCT_BdPackBusy() and time.time() < deadline:
                    time.sleep(0.01)
                    d.ILCT_BdPackStep(0)
                d.ILCT_BdPackStep(0)
                self.assertEqual((self.scene().bakes, d.ILCT_BdCacheKey(), d.ILCT_BdPackResident()), (bakes, 0, 0),
                                 'the first zone never became an image')
                d.ILCT_BdPackInline(1)
                self.prebuild()
                sc = self.scene()
                self.assertEqual(sc.bakes, bakes + 1)
                self.assertEqual(d.ILCT_BdCacheKey(), d.ILCT_BdKeyOf(sc.cache_zone, W, H))
                self.assertNotEqual(sc.cache_zone, self.scene_zone_304(), 'the image is the new zone\'s')
                d.ILCT_BdForceLocation(304)
                d.ILCT_BdForceField(0)
                self.field_tick()

    def test_a_refused_field_pack_is_not_tried_again_in_the_zone(self):
        d = self.d
        d.ILCT_BdForceField(1)
        self.settle()
        self.assertEqual(self.stats().prebuilds, 1)
        d.ILCT_BdPackStep(0)
        self.assertEqual(self.pack_status().why, PW_NO_FILE)
        self.settle(SETTLE_TICKS * 3)
        self.assertEqual((self.stats().prebuilds, self.stats().prebuild_refused, d.ILCT_BdPackWanted() & 1), (1, 1, 0))
        self.open_menu()
        self.assertEqual(self.pack_stats().started, 2, 'an open still tries')
        self.close_menu()
        self.write_pack(build_pack(map_name=b'rbn1003'), name='rbn1003.bdpk')
        d.ILCT_BdForceLocation(295)
        self.settle()
        self.assertEqual(self.stats().prebuilds, 2, 'another zone is prebuilt')
        d.ILCT_BdPackStep(0)
        d.ILCT_BdFrame(self.renderer)
        self.write_pack(build_pack())
        d.ILCT_BdForceLocation(304)
        self.settle()
        self.assertEqual(self.stats().prebuilds, 3, 'back in the first zone: one more try')

    def test_an_image_that_cannot_be_made_in_the_field_is_not_retried(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdSceneFailTargets(TB_CACHE)
        self.prebuild()
        sc = self.scene()
        self.assertEqual((sc.bakes, sc.phase, d.ILCT_BdCacheKey(), d.ILCT_BdPackWanted() & 1), (0, PH_NONE, 0, 0))
        self.settle(SETTLE_TICKS * 2)
        self.assertEqual(self.stats().prebuilds, 1)
        d.ILCT_BdSceneFailTargets(0)
        self.open_menu()
        self.assertEqual((self.status().ready, self.scene().bakes), (1, 1), 'the open makes it')

    def test_a_late_image_fades_in(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdFade(FADE_MS, 0)
        d.ILCT_BdWarpSentinel()
        self.open_menu()
        self.assertEqual(self.status().ready, 1)
        px = self.pixels()
        self.assertEqual(self.rgb(px, W // 2, H // 2), (0, 0, 0), 'the first frame of the fade')
        self.assertEqual(d.ILCT_BdComposite(CTX), 1, 'copied from the start: black, then the fade')
        d.ILCT_BdFade(FADE_MS, FADE_MS // 2)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'the fade keeps the render thread busy')
        r, g, b = self.rgb(self.pixels(), W // 2, H // 2)
        self.assertTrue(r == 0 and b == 0 and 120 <= g <= 135, (r, g, b))
        self.assertEqual(self.rgb(self.pixels(), 40, 40)[1:], (0, 0))
        d.ILCT_BdFade(FADE_MS, FADE_MS)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual(self.rgb(self.pixels(), W // 2, H // 2), (0, 255, 0), 'the image itself at the end')
        self.assertEqual((self.stats().fades, d.ILCT_BdFrame(self.renderer)), (1, 0))
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'every slot back after the fade passes')
        self.close_menu()
        d.ILCT_BdFade(FADE_MS, 0)
        self.open_menu()
        self.assertEqual(self.rgb(self.pixels(), W // 2, H // 2), (0, 255, 0), 'an image ready before the open: no fade')
        self.assertEqual(self.stats().fades, 1)

    def test_the_draw_gpu_time_is_read_from_timestamps(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdTimer(1)
        self.open_menu()
        deadline = time.time() + 10
        while self.scene().timer == 1 and time.time() < deadline:
            d.ILCT_BdFrame(self.renderer)
            time.sleep(0.005)
        sc = self.scene()
        print(f'\n  timer {sc.timer}: draw cpu {sc.bake_us} us, gpu {sc.bake_gpu_us} us (WARP)')
        self.assertIn(sc.timer, (2, 3), 'read, or disjoint / not there in time')
        if sc.timer == 2:
            self.assertGreater(sc.bake_gpu_us, 0)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0)

    # -- every failure ends black with its why --
    def assert_black(self, why, pack_why=None, detail=None):
        s = self.status()
        self.assertEqual((s.ready, s.why), (0, why))
        self.assertEqual(self.d.ILCT_BdComposite(CTX), 0, 'black: nothing copied')
        if pack_why is not None:
            ps = self.pack_status()
            self.assertEqual((ps.state, ps.why), (PS_FAILED, pack_why))
            if detail is not None:
                self.assertEqual(ps.detail, detail)
        self.assertEqual(self.d.ILCT_BdFrame(self.renderer), 0, 'not tried again this open')

    def test_no_pack_file(self):
        self.open_menu()
        self.assert_black(RW_PACK, PW_NO_FILE)

    def test_no_game_folder(self):
        self.d.ILCT_BdPackRoot(None)
        self.open_menu()
        self.assert_black(RW_PACK, PW_NO_FOLDER)

    def test_a_corrupt_pack_on_disk(self):
        data = bytearray(build_pack())
        data[len(data) // 2] ^= 0xFF
        self.write_pack(bytes(data))
        self.open_menu()
        self.assert_black(RW_PACK, PW_BAD, PK_CRC)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0)

    def test_a_truncated_pack_on_disk(self):
        self.write_pack(build_pack()[:-100])
        self.open_menu()
        self.assert_black(RW_PACK, PW_BAD, PK_FILE_SIZE)

    def test_a_pack_above_the_budget_is_not_read(self):
        with open(self.folder / 'rbn1009.bdpk', 'wb') as f:
            f.seek(FILE_MAX + 1)
            f.write(b'\0')
        self.open_menu()
        self.assert_black(RW_PACK, PW_TOO_LARGE)
        self.assertEqual(self.pack_status().size, FILE_MAX + 2)

    def test_a_failed_open_is_tried_again_after_the_close(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdSceneFailTargets(TB_SS | TB_SS_1X)
        self.open_menu()
        self.assert_black(RW_SCENE)
        started = self.pack_stats().started
        for _ in range(5):
            d.ILCT_BdLive()
            d.ILCT_BdPackStep(0)
            d.ILCT_BdFrame(self.renderer)
        self.assertEqual(self.pack_stats().started, started, 'no new want while the menu stays open')
        d.ILCT_BdSceneFailTargets(0)
        self.close_menu()
        self.open_menu()
        self.assertEqual((self.status().ready, self.pack_stats().started), (1, started + 1))

    def test_a_refused_pack_is_read_again_on_the_next_open(self):
        self.open_menu()
        self.assert_black(RW_PACK, PW_NO_FILE)
        self.close_menu()
        self.write_pack(build_pack())
        self.open_menu()
        self.assertEqual((self.status().ready, self.status().kind), (1, 2))

    def test_an_object_that_cannot_be_made(self):
        self.write_pack(build_pack())
        self.d.ILCT_BdSceneFail(SO_TEXTURE)
        self.open_menu()
        self.assert_black(RW_UPLOAD)
        sc = self.scene()
        self.assertEqual((sc.phase, sc.failed_object, sc.failed_texture), (PH_NONE, SO_TEXTURE, 0), 'freed at once')
        self.assertEqual(self.d.ILCT_BdPackWanted() & 1, 1, 'its want stays until the close: no new want each frame')
        self.d.ILCT_BdPackStep(0)
        self.assertEqual(self.d.ILCT_BdPackResident(), 0, 'its bytes went back for freeing')

    def test_a_texture_of_another_size(self):
        self.write_pack(build_pack())
        struct.pack_into('<II', self.tex, 0x28, W + 2, H)
        self.d.ILCT_BdSize(W + 2, H)
        self.open_menu()
        self.assert_black(RW_DESC)

    def test_after_two_faults_the_scene_is_forgotten(self):
        d = self.d
        self.write_pack(build_pack())
        self.open_menu()
        d.ILCT_BdNoteFault()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'dead: one frame to free the scene')
        self.assertEqual(self.scene().phase, PH_NONE)
        d.ILCT_BdNoteFault()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0)

    # -- the state guard --
    def test_the_save_list_covers_every_slot_the_draw_binds(self):
        buf = ctypes.create_string_buffer(2048)
        self.d.ILCT_BdSceneStates(0, buf, 2048)
        saved = set(buf.value.decode().split())
        self.d.ILCT_BdSceneStates(1, buf, 2048)
        bound = set(buf.value.decode().split())
        self.assertTrue(bound <= saved, bound - saved)
        src = (COOP_SRC / 'overlay' / 'backdrop_scene.cpp').read_text(encoding='utf-8')
        body = src[src.index('void bind('):src.index('bool draw_groups(')]
        body += src[src.index('bool draw_groups('):src.index('bool write_constants(')]
        self.assertIn('void resolve(', body, 'the resolve passes are inside the checked span')
        setters = {'IASetInputLayout': 'IA.layout', 'IASetPrimitiveTopology': 'IA.topology',
                   'IASetVertexBuffers': 'IA.vb0', 'IASetIndexBuffer': 'IA.ib', 'VSSetShader': 'VS',
                   'VSSetConstantBuffers': 'VS.cb0', 'PSSetShader': 'PS', 'PSSetConstantBuffers': 'PS.cb1',
                   'GSSetShader': 'GS', 'HSSetShader': 'HS', 'DSSetShader': 'DS',
                   'PSSetShaderResources': 'PS.srv0-15', 'PSSetSamplers': 'PS.sampler0', 'RSSetState': 'RS.state',
                   'RSSetViewports': 'RS.viewports', 'OMSetBlendState': 'OM.blend',
                   'OMSetDepthStencilState': 'OM.depth', 'OMSetRenderTargetsAndUnorderedAccessViews': 'OM.targets'}
        import re
        called = set(re.findall(r'c->(\w+)\(', body)) - {'DrawIndexed', 'Draw'}
        self.assertTrue(called <= set(setters), called - set(setters))
        self.assertEqual({setters[c] for c in called}, bound)

    def test_every_slot_is_put_back_after_the_draw(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdWarpSentinel()
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'the sentinel itself')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual(self.status().ready, 1)
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'every slot back, the target view in PS slot 2 included')

    def refs(self):
        out = (u32 * 32)()
        n = self.d.ILCT_BdWarpRefs(out, 32)
        return list(out[:n])

    def test_the_draw_keeps_no_reference(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdWarpSentinel()
        before = self.refs()
        self.assertEqual(d.ILCT_BdFrameGuarded(self.renderer), 1)
        self.assertEqual(self.status().ready, 1)
        self.assertEqual(self.refs(), before, 'every Get and QueryInterface reference released')

    def test_a_fault_between_save_and_restore_puts_every_slot_back(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdWarpSentinel()
        before = self.refs()
        d.ILCT_BdSceneFault(1)
        ran = [d.ILCT_BdFrameGuarded(self.renderer)]
        while ran[-1] == 1 and self.scene().phase == PH_UPLOADING and len(ran) < 100:
            ran.append(d.ILCT_BdFrameGuarded(self.renderer))
        self.assertEqual(ran[-1], 2, f'the drill faults after bind, before the draws (frames {ran})')
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'restore_after_fault put every slot back')
        self.assertEqual(self.refs(), before, 'the views, depth and the texture reference released after the fault')
        self.assertEqual(self.status().ready, 0)
        self.assertEqual(d.ILCT_BdFrameGuarded(self.renderer), 1, 'dead: one frame frees the scene')
        self.assertEqual(self.scene().phase, PH_NONE)
        d.ILCT_BdPackStep(0)
        self.assertEqual(d.ILCT_BdPackResident(), 0)
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'black for the rest of the run')


    # -- image quality: the supersampled offscreen target, the resolve, the soft focus --
    def redraw(self):
        d = self.d
        d.ILCT_BdCacheDrop()
        d.ILCT_BdPage()
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        self.open_menu()
        self.assertEqual(self.status().ready, 1)

    def green(self, px):
        return bytes(memoryview(px).cast('B'))[1::4]

    def edge_stats(self, g, box=EDGE_BOX):
        x0, y0, x1, y1 = box
        hard = mid = 0
        levels = set()
        for y in range(y0, y1):
            row = y * W
            for x in range(x0, x1):
                v = g[row + x]
                if 16 < v < 240:
                    mid += 1
                    levels.add(v // 16)
                if x + 1 < x1 and abs(g[row + x + 1] - v) >= 200:
                    hard += 1
                if y + 1 < y1 and abs(g[row + W + x] - v) >= 200:
                    hard += 1
        return hard, mid, len(levels)

    def test_the_scene_renders_at_2x_with_an_anisotropic_sampler(self):
        self.write_pack(build_pack())
        self.open_menu()
        sc = self.scene()
        self.assertEqual((sc.scale, sc.ss_w, sc.ss_h, sc.soft, sc.taps, sc.fallbacks), (2, 2 * W, 2 * H, 0, 0, 0))
        self.assertEqual(sc.anisotropy, 16, 'WARP runs feature level 11: the full 16x')
        px = self.pixels()
        self.assertEqual(self.rgb(px, W // 2, H // 2), (0, 255, 0), 'flat colours stay exact through the resolve')
        self.assertEqual(self.rgb(px, 40, 40), (255, 0, 0))

    def test_supersampled_edges_have_fewer_hard_steps_than_1x(self):
        d = self.d
        self.write_pack(build_pack(extra_quads=[EDGE_QUAD]))
        d.ILCT_BdSceneForceScale(1)
        self.open_menu()
        self.assertEqual(self.scene().scale, 1)
        hard1, mid1, levels1 = self.edge_stats(self.green(self.pixels()))
        d.ILCT_BdSceneForceScale(0)
        self.redraw()
        self.assertEqual(self.scene().scale, 2)
        hard2, mid2, levels2 = self.edge_stats(self.green(self.pixels()))
        print(f'\n  edge box: 1x {hard1} hard steps, {mid1} in-between pixels; 2x {hard2} hard steps, {mid2} in-between')
        self.assertGreater(hard1, 200, 'control: at 1x every row and column crossing the square steps hard twice')
        self.assertLessEqual(mid1, 4, 'control: 1x has (almost) no in-between pixels')
        self.assertLess(hard2, hard1 // 10, 'the 2x tent resolve leaves at most a tenth of the hard steps')
        self.assertGreater(mid2, hard1 // 2)
        self.assertGreaterEqual(levels2, 8, 'graded coverage: many in-between levels')

    def use_target(self, w, h):
        d = self.d
        d.ILCT_BdReset()
        texture = u64(0)
        self.renderer = d.ILCT_BdWarpInit(w, h, DXGI_R8G8B8A8_UNORM, ctypes.byref(texture))
        self.assertNotEqual(self.renderer, 0)
        struct.pack_into('<II', self.tex, 0x28, w, h)
        struct.pack_into('<Q', self.tex, 0x38, texture.value)
        d.ILCT_BdWorld(ctypes.addressof(self.handle), self.renderer, SCENE_DST)
        d.ILCT_BdSize(w, h)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(SCENE_CHOICE)
        d.ILCT_BdForceLocation(304)
        d.ILCT_BdPackRoot(str(self.x64))
        d.ILCT_BdPackInline(1)
        d.ILCT_BdForceField(0)
        d.ILCT_BdFade(0, -1)
        d.ILCT_BdTimer(0)
        d.ILCT_BdGrade(0)

    def green_at(self, w, h):
        buf = (u32 * (w * h))()
        self.assertEqual(self.d.ILCT_BdWarpRead(buf, w * h), w * h)
        return bytes(memoryview(buf).cast('B'))[1::4]

    def test_the_scale_rule_caps_the_offscreen_edge(self):
        self.write_pack(build_pack())
        for (w, h), want in (((1366, 768), 2), ((1920, 1080), 2), ((2100, 1200), 1)):
            with self.subTest(size=(w, h)):
                self.use_target(w, h)
                self.open_menu()
                sc = self.scene()
                self.assertEqual((self.status().ready, sc.scale, sc.ss_w, sc.ss_h), (1, want, w * want, h * want))
                self.assertLessEqual(max(sc.ss_w, sc.ss_h), SS_EDGE_MAX)

    def reopen(self):
        d = self.d
        d.ILCT_BdPage()
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        self.open_menu()
        self.assertEqual(self.status().ready, 1)

    def test_the_grade_blurs_lightly_and_focus_soft_blurs_more(self):
        d = self.d
        w, h = 1366, 768
        self.write_pack(build_pack())
        self.use_target(w, h)
        self.open_menu()
        plain = self.green_at(w, h)
        self.assertEqual((self.scene().sigma_x100, self.scene().graded), (0, 0), 'control: grade off, no blur')
        d.ILCT_BdGrade(1)
        self.reopen()
        sc = self.scene()
        self.assertEqual((sc.graded, sc.soft, sc.scale, sc.sigma_x100, sc.taps), (1, 0, 2, 150, 4))
        normal = self.green_at(w, h)
        d.ILCT_BdFocus(SOFT)
        d.ILCT_BdLive()
        self.assertEqual(self.status().state, RELEASING, 'the focus changed under an open menu: a new handle')
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.soft, sc.sigma_x100, sc.taps, sc.bakes, sc.scenes, sc.blurs),
                         (1, 1, 300, 8, 1, 1, 1), 'the same image and blur target, a stronger blur')
        soft = self.green_at(w, h)
        row = (h // 2) * w
        span = range(520, 660)   # the green panel's left edge against the red wall
        wall, panel = graded((255, 0, 0))[1], graded((0, 255, 0))[1]

        def spread(g, lo, hi):
            return (sum(1 for x in span if lo + 3 < g[row + x] < hi - 3),
                    max(abs(g[row + x + 1] - g[row + x]) for x in span))
        width_plain, step_plain = spread(plain, 0, 255)
        width_normal, step_normal = spread(normal, wall, panel)
        width_soft, step_soft = spread(soft, wall, panel)
        print(f'\n  panel edge at {w} x {h}: plain {width_plain} px in-between, steepest {step_plain}; normal '
              f'{width_normal} px, steepest {step_normal}; soft {width_soft} px, steepest {step_soft}')
        self.assertLessEqual(width_plain, 2, 'control: the tent keeps the edge within two pixels')
        self.assertGreaterEqual(width_normal, 3, 'the grade blurs the edge')
        self.assertGreater(width_soft, width_normal + 2, 'Soft spreads it further')
        self.assertLess(step_soft, step_normal * 0.75)
        self.assertEqual((normal[row + w // 2], soft[row + w // 2]), (panel, panel), 'flat areas keep their colour')
        self.assertEqual((normal[row + 40], soft[row + 40]), (wall, wall))
        d.ILCT_BdFocus(SHARP)
        self.reopen()
        self.assertEqual(self.scene().soft, 0, 'the next handle takes the new focus')
        self.assertEqual(self.green_at(w, h), normal, 'and composes exactly the normal picture again')

    def test_the_focus_only_matters_for_the_scene(self):
        d = self.d
        d.ILCT_BdChoice(BLACK)
        d.ILCT_BdFocus(SOFT)
        d.ILCT_BdLive()
        self.assertEqual(self.status().state, NONE, 'black takes no handle, whatever the focus')

    def test_the_option_values_reach_the_backdrop(self):
        d = self.d
        cases = [((SCENE_CHOICE, SOFT), (SOFT, SCENE_CHOICE)), ((SCENE_CHOICE, SHARP), (SHARP, SCENE_CHOICE)),
                 ((SCENE_CHOICE, 7), (SHARP, SCENE_CHOICE)), ((9, SOFT), (SOFT, BLACK)), ((PATTERN, SOFT), (SOFT, PATTERN))]
        for (backdrop, focus), (want_focus, want_choice) in cases:
            with self.subTest(backdrop=backdrop, focus=focus):
                v = d.ILCT_BdConfigure(backdrop, focus)
                self.assertEqual((v >> 8, v & 0xFF), (want_focus, want_choice))

    def test_a_2x_target_that_cannot_be_made_falls_back_to_1x(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdSceneFailTargets(TB_SS)
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.scale, sc.ss_w, sc.fallbacks), (1, 1, W, 1))
        self.assertEqual(self.rgb(self.pixels(), W // 2, H // 2), (0, 255, 0))

    def test_no_offscreen_target_at_all_ends_black(self):
        d = self.d
        self.write_pack(build_pack())
        d.ILCT_BdSceneFailTargets(TB_SS | TB_SS_1X)
        self.open_menu()
        self.assert_black(RW_SCENE)

    def test_a_blur_target_that_cannot_be_made_composes_without_blur(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        d.ILCT_BdFocus(SOFT)
        d.ILCT_BdSceneFailTargets(TB_BLUR)
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.soft, sc.sigma_x100, sc.graded, sc.scale, sc.fallbacks, sc.blurs),
                         (1, 0, 0, 1, 2, 1, 0))
        self.ovals(self.FEET)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual((self.scene().fallbacks, self.scene().ovals), (1, 1), 'one try per image')

    def captured(self):
        out = (u32 * 3)()
        n = self.d.ILCT_BdSceneCapturedRefs(out, 3)
        return list(out[:n])

    def test_the_new_targets_are_released_and_every_slot_restored(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        for focus in (SHARP, SOFT):
            with self.subTest(focus=focus):
                d.ILCT_BdFocus(focus)
                if focus == SOFT:
                    d.ILCT_BdCacheDrop()   # the image is drawn again: offscreen colour, depth, then the blur
                    d.ILCT_BdPage()
                    for _ in range(RELEASE_FRAMES):
                        d.ILCT_BdFrame(self.renderer)
                        d.ILCT_BdTick()
                d.ILCT_BdLive()
                d.ILCT_BdPackStep(0)
                d.ILCT_BdWarpSentinel()
                before = self.refs()
                d.ILCT_BdSceneCapture(1)
                for _ in range(10):
                    if d.ILCT_BdFrameGuarded(self.renderer) == 1 and self.status().ready:
                        break
                self.assertEqual((self.status().ready, self.scene().soft, self.scene().blur_held), (1, focus, 1))
                d.ILCT_BdSceneCapture(0)
                self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'every slot back after the resolve and compose passes')
                self.assertEqual(self.refs(), before)
                d.ILCT_BdCacheDrop()   # the blur target lives with the image
                self.assertEqual(self.scene().blur_held, 0)
                self.assertEqual(self.captured(), [1, 1, 1],
                                 'colour, depth and blur targets: only the test\'s own reference is left')

    def test_a_fault_inside_the_compose_releases_the_new_targets(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        d.ILCT_BdFocus(SOFT)
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdWarpSentinel()
        before = self.refs()
        d.ILCT_BdSceneCapture(1)
        d.ILCT_BdSceneFault(2)
        ran = [d.ILCT_BdFrameGuarded(self.renderer)]
        while ran[-1] == 1 and self.scene().phase == PH_UPLOADING and len(ran) < 100:
            ran.append(d.ILCT_BdFrameGuarded(self.renderer))
        self.assertEqual(ran[-1], 2, f'the drill faults with the blur of the compose bound (frames {ran})')
        d.ILCT_BdSceneCapture(0)
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'restore_after_fault put every slot back')
        self.assertEqual(self.refs(), before)
        self.assertEqual(self.status().ready, 0)
        self.assertEqual(d.ILCT_BdFrameGuarded(self.renderer), 1, 'dead: one frame frees the scene and the image')
        self.assertEqual((self.scene().phase, self.scene().blur_held, d.ILCT_BdCacheKey()), (PH_NONE, 0, 0))
        self.assertEqual(self.captured(), [1, 1, 1], 'the offscreen colour, depth and blur all released')
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'black for the rest of the run')

    # -- the compose: the even grade over the whole scene, a soft dark oval under each live copy --
    FEET = (600 / 1920, 810 / 1080, 480 / 1080)

    def ovals(self, *sets):
        flat = [v for o in sets for v in o]
        self.d.ILCT_BdOvals((f32 * max(1, len(flat)))(*flat), len(sets))

    def oval_box(self):
        x, y, h = self.FEET
        rx = OVAL_WIDTH * h * H
        return x * W, y * H, rx, rx * flatness(0.0, 60.0)

    def assert_near(self, got, want, what, tol=1):
        self.assertTrue(all(abs(a - b) <= tol for a, b in zip(got, want)), f'{what}: {got}, want {want}')

    def test_the_even_grade_dims_and_desaturates_the_whole_scene(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.graded, sc.ovals, sc.soft, sc.blur_held), (1, 1, 0, 0, 1))
        self.assertGreater(sc.sigma_x100, 0, 'the grade always blurs')
        px = self.pixels()
        for at, colour, what in (((W // 2, H // 2), (0, 255, 0), 'the green panel'), ((40, 40), (255, 0, 0), 'the wall'),
                                 ((int(W * 0.79), H // 2), (255, 255, 255), 'the white strip')):
            self.assert_near(self.rgb(px, *at), graded(colour), what)
        self.assertEqual(self.rgb(self.cache_pixels(), W // 2, H // 2), (0, 255, 0), 'the cached image stays as drawn')
        self.assertEqual(d.ILCT_BdComposite(CTX), 1)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'nothing more to do once composed')

    def test_the_focus_blurs_in_the_compose_and_keeps_the_image(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.open_menu()
        key, sharp = d.ILCT_BdCacheKey(), list(self.pixels())
        d.ILCT_BdFocus(SOFT)
        d.ILCT_BdLive()
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(self.renderer)
            d.ILCT_BdTick()
        self.open_menu()
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.soft, sc.graded, sc.bakes, sc.scenes, d.ILCT_BdCacheKey()),
                         (1, 1, 1, 1, 1, key), 'no new image: the compose blurs it')
        soft = list(self.pixels())
        self.assertNotEqual(soft, sharp)
        self.assert_near(self.rgb(soft, 40, 40), graded((255, 0, 0)), 'the flat wall keeps its graded colour')

    def test_an_oval_lies_under_the_feet_of_a_live_copy(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.ovals(self.FEET)
        self.open_menu()
        self.assertEqual((self.status().ready, self.scene().ovals), (1, 1))
        px = self.pixels()
        cx, cy, rx, ry = self.oval_box()
        wall = graded((255, 0, 0))
        x, y = int(cx), int(cy)
        core = tuple(round(v * (1 - 0.55)) for v in wall)
        self.assert_near(self.rgb(px, x, y), core, 'the centre at 0.55', tol=2)
        self.assert_near(self.rgb(px, int(cx + 0.4 * rx), y), core, 'the full-opacity core to half the width', tol=2)
        edge = self.rgb(px, int(cx + 0.75 * rx), y)
        self.assertTrue(core[0] + 10 < edge[0] < wall[0] - 10, f'a soft edge: {edge}')
        self.assert_near(self.rgb(px, int(cx + 1.15 * rx), y), wall, 'past the width: the wall')
        left = int(cx - 1.15 * rx)
        self.assert_near(self.rgb(px, left, y), graded(self.rgb(self.cache_pixels(), left, y)),
                         'past the width on the left: the graded image (the decal there)')
        self.assert_near(self.rgb(px, x, int(cy + 0.4 * ry)), core, 'inside the height: the core', tol=3)
        self.assert_near(self.rgb(px, x, int(cy + 1.4 * ry) + 1), wall, 'past the height: flattened by the camera')
        self.assert_near(self.rgb(px, x, int(cy - 1.4 * ry) - 1), wall, 'past the height above')
        self.assert_near(self.rgb(px, 40, 40), wall, 'far away: untouched')

    def test_the_oval_is_dark_well_beyond_the_feet(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.ovals(self.FEET)
        self.open_menu()
        cx, cy, _, _ = self.oval_box()
        fig = self.FEET[2] * H
        wall = graded((255, 0, 0))
        got = self.rgb(self.pixels(), int(cx + 0.15 * fig), int(cy))
        self.assertLessEqual(got[0], round(wall[0] * (1 - 0.55)) + 2, f'past the feet: {got} against the wall {wall}')

    def test_the_oval_darkens_the_target_on_the_gpu(self):
        d = self.d
        d.ILCT_BdReset()
        texture = u64(0)
        self.renderer = d.ILCT_BdWarpInit(W, H, DXGI_R8G8B8A8_UNORM | 0x80000000, ctypes.byref(texture))
        if self.renderer == 0:
            self.skipTest('no hardware D3D11 device here')
        struct.pack_into('<Q', self.tex, 0x38, texture.value)
        d.ILCT_BdWorld(ctypes.addressof(self.handle), self.renderer, SCENE_DST)
        for setup in (lambda: d.ILCT_BdSize(W, H), lambda: d.ILCT_BdForcePins(1), lambda: d.ILCT_BdChoice(SCENE_CHOICE),
                      lambda: d.ILCT_BdForceLocation(304), lambda: d.ILCT_BdPackRoot(str(self.x64)),
                      lambda: d.ILCT_BdPackInline(1), lambda: d.ILCT_BdForceField(0), lambda: d.ILCT_BdFade(0, -1),
                      lambda: d.ILCT_BdTimer(0), lambda: d.ILCT_BdGrade(1)):
            setup()
        self.write_pack(build_pack())
        self.ovals(self.FEET)
        self.open_menu()
        self.assertEqual((self.status().ready, self.scene().ovals), (1, 1))
        cx, cy, _, _ = self.oval_box()
        wall = graded((255, 0, 0))
        px = self.pixels()
        self.assert_near(self.rgb(px, int(cx), int(cy)), tuple(round(v * 0.45) for v in wall), 'the centre', tol=2)
        self.assert_near(self.rgb(px, 40, 40), wall, 'the graded wall', tol=2)

    def test_ovals_follow_each_new_generation_and_go_with_the_copies(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.open_menu()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0)
        cx, cy, _, _ = self.oval_box()
        wall = graded((255, 0, 0))
        self.assert_near(self.rgb(self.pixels(), int(cx), int(cy)), wall, 'no copy yet: no oval')
        self.ovals(self.FEET)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'a new generation: composed again')
        st = self.status()
        self.assertEqual((st.oval_gen, st.oval_drawn, st.ovals, self.stats().composes, self.scene().ovals),
                         (1, 1, 1, 1, 1))
        self.assertLess(self.rgb(self.pixels(), int(cx), int(cy))[0], wall[0] // 2 + 10)
        self.ovals(self.FEET)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0, 'the same feet: no new generation')
        self.ovals((self.FEET[0] + 0.0002, self.FEET[1], self.FEET[2]))
        self.assertEqual((d.ILCT_BdFrame(self.renderer), self.status().oval_gen), (0, 1), 'under half a pixel: the same')
        moved = (920 / 1920, self.FEET[1], self.FEET[2])
        self.ovals(moved)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'a swap moves it')
        px = self.pixels()
        self.assert_near(self.rgb(px, int(cx), int(cy)), wall, 'the old place is clear')
        self.assertLess(self.rgb(px, int(moved[0] * W), int(cy))[0], wall[0] // 2 + 10)
        self.ovals()
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual((self.status().ovals, self.scene().ovals, self.stats().composes), (0, 0, 3))
        self.assert_near(self.rgb(self.pixels(), int(moved[0] * W), int(cy)), wall, 'the copy left: no oval')
        self.assertEqual(d.ILCT_BdComposite(CTX), 1)

    def test_a_late_image_fades_in_with_its_ovals(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.ovals(self.FEET)
        d.ILCT_BdFade(FADE_MS, 0)
        self.open_menu()
        cx, cy, _, _ = self.oval_box()
        self.assertEqual(self.rgb(self.pixels(), 40, 40), (0, 0, 0), 'the first frame of the fade')
        d.ILCT_BdFade(FADE_MS, FADE_MS // 2)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        wall = graded((255, 0, 0))
        half = self.rgb(self.pixels(), 40, 40)
        self.assertTrue(abs(half[0] - wall[0] / 2) <= 2, (half, wall))
        centre = self.rgb(self.pixels(), int(cx), int(cy))[0]
        self.assertTrue(abs(centre - wall[0] / 2 * (1 - 0.55 / 2)) <= 3, f'the oval fades with the scene: {centre}')
        d.ILCT_BdFade(FADE_MS, FADE_MS)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assert_near(self.rgb(self.pixels(), 40, 40), wall, 'the end of the fade')
        self.assertEqual((d.ILCT_BdFrame(self.renderer), self.stats().fades), (0, 1))

    def test_the_compose_with_blur_and_ovals_puts_every_slot_back_and_keeps_no_reference(self):
        d = self.d
        d.ILCT_BdGrade(1)
        d.ILCT_BdFocus(SOFT)
        self.write_pack(build_pack())
        self.ovals(self.FEET, (920 / 1920, 0.75, 0.44), (1240 / 1920, 0.75, 0.44), (1560 / 1920, 0.75, 0.44))
        d.ILCT_BdLive()
        d.ILCT_BdPackStep(0)
        d.ILCT_BdWarpSentinel()
        before = self.refs()
        for _ in range(10):
            if d.ILCT_BdFrameGuarded(self.renderer) == 1 and self.status().ready:
                break
        sc = self.scene()
        self.assertEqual((self.status().ready, sc.soft, sc.graded, sc.ovals), (1, 1, 1, 4))
        self.assertEqual(d.ILCT_BdWarpCheck(), 0, 'every slot back, VS cb0 and the blend included')
        self.assertEqual(self.refs(), before)
        self.ovals(self.FEET)
        self.assertEqual(d.ILCT_BdFrameGuarded(self.renderer), 1)
        self.assertEqual((self.scene().ovals, d.ILCT_BdWarpCheck()), (1, 0))
        self.assertEqual(self.refs(), before)

    def test_one_blur_target_serves_every_compose_of_the_image(self):
        d = self.d
        d.ILCT_BdGrade(1)
        d.ILCT_BdFade(FADE_MS, 0)
        self.write_pack(build_pack())
        self.open_menu()
        for k in range(1, 6):
            d.ILCT_BdFade(FADE_MS, FADE_MS * k // 5)
            self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        for x in (0.3, 0.5, 0.7):
            self.ovals((x, 0.75, 0.44))
            self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        sc = self.scene()
        self.assertEqual((sc.blurs, sc.blur_held, self.stats().fades, self.stats().composes), (1, 1, 1, 3),
                         'one blur target for the open, the fade steps and three recomposes')
        print(f'\n  compose at {W} x {H} on WARP: {sc.compose_us} us CPU')
        self.reopen()
        self.assertEqual(self.scene().blurs, 1, 'a new handle keeps it too')
        d.ILCT_BdCacheDrop()
        self.assertEqual(self.scene().blur_held, 0, 'freed with the image')
        self.close_menu()
        self.open_menu()
        self.assertEqual((self.scene().blurs, self.scene().blur_held), (2, 1), 'a new image makes a new one')

    def test_a_torn_read_composes_without_ovals_and_tries_again(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.ovals(self.FEET)
        self.open_menu()
        self.assertEqual((self.scene().ovals, self.status().oval_drawn), (1, 1))
        moved = (920 / 1920, self.FEET[1], self.FEET[2])
        self.ovals(moved)
        d.ILCT_BdHoldOvals(1)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        self.assertEqual((self.scene().ovals, self.status().oval_drawn), (0, 0), 'no consistent read: no ovals')
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1, 'generation 0 is not the published one: tried again')
        d.ILCT_BdHoldOvals(0)
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
        st = self.status()
        self.assertEqual((self.scene().ovals, st.oval_drawn, st.oval_gen), (1, 2, 2))
        self.assertEqual(d.ILCT_BdFrame(self.renderer), 0)
        _, cy, _, _ = self.oval_box()
        self.assertLess(self.rgb(self.pixels(), int(moved[0] * W), int(cy))[0], graded((255, 0, 0))[0] // 2 + 10)

    def test_ovals_off_the_target_or_not_finite_are_left_out(self):
        d = self.d
        d.ILCT_BdGrade(1)
        self.write_pack(build_pack())
        self.ovals(self.FEET, (2.0, 0.5, 0.4), (0.5, 0.5, float('nan')), (0.5, 0.5, 0.0))
        self.open_menu()
        self.assertEqual((self.status().ready, self.status().ovals, self.scene().ovals), (1, 4, 1))

    def test_the_published_set_reads_back_whole(self):
        d = self.d
        out, gen = (f32 * 12)(), u32()
        self.assertEqual((d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen)), gen.value), (0, 0), 'nothing published yet')
        self.ovals((0.1, 0.2, 0.3), (0.4, 0.5, 0.6))
        self.assertEqual((d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen)), gen.value), (2, 1))
        self.assertEqual([round(v, 5) for v in out[:6]], [0.1, 0.2, 0.3, 0.4, 0.5, 0.6])
        self.ovals()
        self.assertEqual((d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen)), gen.value), (0, 2))
        self.ovals()
        self.assertEqual((d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen)), gen.value), (0, 2), 'still none: no new one')
        flat = [0.5] * 18
        d.ILCT_BdOvals((f32 * 18)(*flat), 6)
        self.assertEqual((d.ILCT_BdOvalRead(out, 4, ctypes.byref(gen)), gen.value), (4, 3), 'at most four')

    def test_the_oval_flatness_follows_the_zone_camera(self):
        fl = self.d.ILCT_BdFlatness
        for pitch, fov in ((0.0, 60.0), (12.0, 56.0), (5.0, 40.0), (40.0, 56.0), (-20.0, 60.0)):
            with self.subTest(pitch=pitch, fov=fov):
                view = (f32 * 16)(*pitched(pitch))
                cot = 1.0 / math.tan(math.radians(fov) / 2)
                self.assertAlmostEqual(fl(view, cot), flatness(pitch, fov), places=4)
        self.assertAlmostEqual(flatness(12.0, 56.0), 0.452, places=3, msg='rbn1009 D_high')
        self.assertAlmostEqual(fl((f32 * 16)(*pitched(10.0)), 0.0), 0.45, places=5, msg='no field of view')
        self.assertAlmostEqual(fl((f32 * 16)(), 1.0), 0.45, places=5, msg='no camera')
        nan = (f32 * 16)(*pitched(10.0))
        nan[6] = float('nan')
        self.assertAlmostEqual(fl(nan, 1.7), 0.45, places=5, msg='not finite')

    def test_the_image_carries_its_camera_flatness(self):
        d = self.d
        cam = [(b'menu', pitched(12.0), math.radians(56.0), 16 / 9, 0.1, 200.0)]
        self.write_pack(build_pack(cameras=cam))
        self.open_menu()
        self.assertEqual(self.scene().cache_flat_x1000, round(flatness(12.0, 56.0) * 1000))
        d.ILCT_BdCacheDrop()
        self.assertEqual(self.scene().cache_flat_x1000, 0)

    # -- format 2 passes, by pixel --
    def draw_v2(self, draws):
        self.write_pack(build_pack_v2(draws))
        self.open_menu()
        self.assertEqual(self.status().ready, 1, self.pack_status().detail)
        return self.pixels()

    def near(self, got, want, tol=3):
        return all(abs(a - b) <= tol for a, b in zip(got, want))

    def assert_px(self, px, at, want, what, tol=3):
        got = self.rgb(px, *at)
        self.assertTrue(self.near(got, want, tol), f'{what}: {got} at {at}, want {want}')

    def test_the_sky_draws_first_and_writes_no_depth(self):
        sky = ([(-30, -20, 2), (30, -20, 2), (30, 20, 2), (-30, 20, 2)], 0x80808080, 1,
               G_SKY | NO_ZTEST | NO_ZWRITE | ALPHA_TEST | PS2_STATE, 0.0)
        wall = ([(-2, -1, 0), (2, -1, 0), (2, 3, 0), (-2, 3, 0)], 0x80808080, 0, G_OPAQUE | PS2_STATE, 0.0)
        px = self.draw_v2([sky, wall])
        self.assert_px(px, (320, 180), (255, 0, 0), 'the wall behind the sky quad draws over it: the sky wrote no depth')
        self.assert_px(px, (20, 20), (0, 255, 0), 'the sky elsewhere')

    def test_two_pass_alpha_writes_depth_only_where_alpha_passes(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        glass = GLASS + (G_BLEND | B_ALPHA | TWO_PASS | PS2_STATE, 0.75)
        behind = BEHIND + (G_BLEND | PS2_STATE, 0.0)
        px = self.draw_v2([wall, glass, behind])
        self.assert_px(px, GLASS_LEFT, (0, 0, 255), 'alpha 1: pass A wrote depth, the later quad behind stays hidden')
        self.assert_px(px, GLASS_RIGHT, (0, 255, 0), 'alpha 0.25 < 0.75: no depth, the later quad behind covers it')
        self.assert_px(px, (40, 40), (255, 0, 0), 'the wall')
        sc = self.scene()
        self.assertEqual((sc.draws, sc.fixed_cbs, sc.maps), (4, 3, 0), 'pass A + B; three distinct pass constants')

    def test_the_disable_zwrite_variant_skips_pass_a(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        glass = GLASS + (G_BLEND | B_ALPHA | TWO_PASS | NO_ZWRITE | PS2_STATE, 0.75)
        behind = BEHIND + (G_BLEND | PS2_STATE, 0.0)
        px = self.draw_v2([wall, glass, behind])
        self.assert_px(px, GLASS_LEFT, (0, 255, 0), 'no depth from the glass at all')

    def test_pass_b_blends_with_the_alpha_the_engine_uses(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        glass = GLASS + (G_BLEND | B_ALPHA | TWO_PASS | PS2_STATE, 0.75)
        px = self.draw_v2([wall, glass])
        self.assert_px(px, GLASS_LEFT, (0, 0, 255), 'alpha min(1, 0.999): blue')
        self.assert_px(px, GLASS_RIGHT, (191, 0, 64), 'alpha 2 x 0.5 x 0.25 = 0.25 over red', tol=4)
        half = (GLASS[0], 0x40808080, 3, G_BLEND | B_ALPHA | TWO_PASS | PS2_STATE, 0.25)
        px = self.redraw_v2([wall, half])
        self.assert_px(px, GLASS_LEFT, (128, 0, 127), 'COLOR0 alpha 0x40: 2 x 0.25 x 1 = 0.5', tol=4)

    def redraw_v2(self, draws):
        self.close_menu()
        return self.draw_v2(draws)

    def test_add_and_subtract_come_last(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        add = (GLASS[0], 0x40808080, 1, G_ADDSUB | B_ADD | NO_ZWRITE | ALPHA_TEST | PS2_STATE, 0.0)
        px = self.draw_v2([wall, add])
        self.assert_px(px, GLASS_LEFT, (255, 128, 0), 'red + green x 0.5', tol=4)
        sub = (GLASS[0], 0x40808080, 2, G_ADDSUB | B_SUB | NO_ZWRITE | ALPHA_TEST | PS2_STATE, 0.0)
        px = self.redraw_v2([wall, sub])
        self.assert_px(px, GLASS_LEFT, (128, 0, 0), 'red - white x 0.5, clamped at 0', tol=4)

    def test_alpha_test_and_alt_state(self):
        wall = WALL + (G_OPAQUE | PS2_STATE, 0.0)
        cut = GLASS[:3] + (G_OPAQUE | ALPHA_TEST | PS2_STATE, 0.5)
        alt = (BEHIND[0], 0x80808080, 1, G_OPAQUE | ALT_STATE | PS2_STATE, 0.0)
        px = self.draw_v2([wall, cut, alt])
        self.assert_px(px, GLASS_LEFT, (0, 0, 255), 'alpha 1 passes the 0.5 test')
        self.assert_px(px, GLASS_RIGHT, (255, 0, 0), 'alpha 0.25 is discarded')
        self.assert_px(px, (225, 270), (255, 0, 0), 'the ALT_STATE quad is never drawn')
        self.assertEqual(self.scene().draws, 2)

    def test_format_1_packs_draw_as_before(self):
        self.write_pack(build_pack())
        self.open_menu()
        px = self.pixels()
        self.assertEqual(self.rgb(px, W // 2, H // 2), (0, 255, 0))
        self.assertEqual(self.rgb(px, 40, 40), (255, 0, 0))
        self.assertEqual(self.rgb(px, int(W * 0.79), H // 2), (255, 255, 255))
        self.assertEqual(self.scene().draws, 4)

    @unittest.skipUnless(GAME and RASTER, 'set IVALICE_LEGACY_GAME and ILC_BACKDROP_RASTER for the zone pictures')
    def test_zone_scenes_match_the_offline_renders(self):
        rows = json.loads((COOP_SRC.parent / 'tools' / 'backdrop_zones.json').read_text(encoding='utf-8'))['zones']
        done = []
        for key in ('dst0101', 'gol0101', 'rwg0201', 'grm0118', 'rwg0101', 'rbn1009'):
            ref = Path(RASTER) / f'{key}_v2.rgb'
            if not ref.is_file():
                continue
            with self.subTest(zone=key):
                row = next(z for z in rows if z['key'] == key)
                d = self.d
                d.ILCT_BdReset()
                self.use_target(W, H)
                d.ILCT_BdPackRoot(str(Path(GAME) / 'x64'))
                d.ILCT_BdForceLocation(row['locations'][0])
                self.open_menu(frames=200)
                self.assertEqual(self.status().ready, 1, (key, self.pack_status().why, self.pack_status().detail))
                got = bytes(memoryview(self.pixels()).cast('B'))
                got = bytes(b for k, b in enumerate(got) if k % 4 != 3)
                v2 = ref.read_bytes()
                v1_path = Path(RASTER) / f'{key}_v1.rgb'
                v1 = v1_path.read_bytes() if v1_path.is_file() else v2
                n = W * H * 3
                mae = sum(abs(a - b) for a, b in zip(got, v2)) / n
                far = sum(1 for a, b in zip(got, v2) if abs(a - b) > 48) / n
                feat = [k for k in range(0, n, 3)
                        if sum(abs(v2[k + c] - v1[k + c]) for c in range(3)) > 120]
                err2 = sum(abs(got[k + c] - v2[k + c]) for k in feat for c in range(3)) / max(1, 3 * len(feat))
                err1 = sum(abs(got[k + c] - v1[k + c]) for k in feat for c in range(3)) / max(1, 3 * len(feat))
                print(f'\n  {key}: MAE {mae:.2f}/255, {far * 100:.2f} % off by > 48; {len(feat)} format-2 pixels: '
                      f'error {err2:.1f} against v2, {err1:.1f} against v1', end='')
                self.assertLess(mae, 8.0, key)
                self.assertLess(far, 0.04, key)
                if len(feat) > 200:
                    self.assertLess(err2, err1 / 2, key)
                done.append(key)
        self.assertTrue(done, 'no reference render found')

    @unittest.skipUnless(REAL_PACK, 'ILC_BACKDROP_PACK not set')
    def test_the_real_pack_uploads_within_the_budget_and_draws(self):
        d = self.d
        self.write_pack(Path(REAL_PACK).read_bytes())
        d.ILCT_BdPackInline(0)
        d.ILCT_BdLive()
        t0 = time.perf_counter()
        d.ILCT_BdPackStep(0)
        while self.pack_status().state == PS_READING or d.ILCT_BdPackBusy():
            time.sleep(0.002)
            d.ILCT_BdPackStep(0)
        read_ms = (time.perf_counter() - t0) * 1000
        ps = self.pack_status()
        self.assertEqual((ps.state, ps.draws, ps.textures), (PS_READY, 400, 71))
        frames = []
        d.ILCT_BdWarpSentinel()
        while not self.status().ready and len(frames) < 100:
            t = time.perf_counter()
            d.ILCT_BdFrame(self.renderer)
            frames.append((time.perf_counter() - t) * 1000)
        sc = self.scene()
        self.assertEqual((self.status().ready, self.status().why, sc.textures), (1, 0, 71))
        self.assertGreaterEqual(sc.upload_frames, 8, 'about 37 MB at 4 MiB a frame')
        self.assertEqual(d.ILCT_BdWarpCheck(), 0)
        upload = frames[:-1]
        print(f'\n  real pack: read+check {ps.ms} ms (worker), {read_ms:.0f} ms wall; upload {sc.upload_frames} frames, '
              f'worst {max(upload):.1f} ms, median {sorted(upload)[len(upload) // 2]:.1f} ms; '
              f'scene draw on WARP {frames[-1]:.0f} ms, {sc.draws} draw calls')
        self.assertLess(max(upload), 60, 'an upload frame stays short (WARP copies on the CPU)')
        if PICTURE_OUT:
            px = self.pixels()
            raw = b''.join(b'\0' + bytes(memoryview(px).cast('B')[y * W * 4:(y + 1) * W * 4]) for y in range(H))
            png = b'\x89PNG\r\n\x1a\n'

            def chunk(kind, data):
                return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
            png += chunk(b'IHDR', struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0))
            png += chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
            Path(PICTURE_OUT).write_bytes(png)

    @unittest.skipUnless(REAL_PACK, 'ILC_BACKDROP_PACK not set')
    def test_the_real_pack_image_in_the_field_and_its_copy_at_the_open(self):
        data = Path(REAL_PACK).read_bytes()
        for w, h in ((1366, 768), (1920, 1080)):
            with self.subTest(size=(w, h)):
                d = self.d
                self.use_target(w, h)
                self.write_pack(data)
                d.ILCT_BdForceField(1)
                self.settle()
                d.ILCT_BdPackStep(0)
                frames = []
                while len(frames) < 100:
                    t = time.perf_counter()
                    ran = d.ILCT_BdFrame(self.renderer)
                    frames.append((time.perf_counter() - t) * 1000)
                    if ran == 0 or d.ILCT_BdCacheKey() != 0:
                        break
                d.ILCT_BdPackStep(0)
                sc = self.scene()
                self.assertEqual((sc.bakes, sc.bake_where, sc.cache_w, sc.cache_h), (1, BW_FIELD, w, h))
                self.assertEqual((d.ILCT_BdPackResident(), d.ILCT_BdPackWanted() & 1, sc.phase), (0, 0, PH_NONE))
                d.ILCT_BdLive()
                t = time.perf_counter()
                self.assertEqual(d.ILCT_BdFrame(self.renderer), 1)
                copy_ms = (time.perf_counter() - t) * 1000
                after = self.scene()
                self.assertEqual((self.status().ready, after.upload_frames, after.bakes, self.stats().opens_ready),
                                 (1, sc.upload_frames, 1, 1))
                print(f'\n  real pack at {w} x {h} on WARP: upload {sc.upload_frames} frames (worst '
                      f'{max(frames[:-1]):.1f} ms), image draw {sc.bake_us / 1000:.1f} ms in a {frames[-1]:.1f} ms '
                      f'frame ({sc.ss_w} x {sc.ss_h} offscreen), held {sc.cache_bytes} bytes; open: copy frame '
                      f'{copy_ms:.2f} ms', end='')
                self.assertLess(copy_ms, frames[-1], 'the open copies, it does not draw')

    def test_the_stage_and_the_frame_hook_drive_it(self):
        stage = (COOP_SRC / 'overlay' / 'diorama_stage.cpp').read_text(encoding='utf-8')
        ri02 = stage[stage.index('int32_t ri02('):stage.index('int32_t ri03(')]
        self.assertIn('backdrop::menu_closed();', ri02[ri02.index('if (!fullmenu) {'):])
        overlay = (COOP_SRC / 'overlay' / 'overlay.cpp').read_text(encoding='utf-8')
        frame = overlay[overlay.index('void backdrop_frame('):overlay.index('// ---- the main menu diorama')]
        self.assertIn('guard::call(run_backdrop_restore, nullptr);', frame)
        boot = (COOP_SRC / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        self.assertIn('overlay::backdrop::attach_files(', boot)
        scene = (COOP_SRC / 'overlay' / 'backdrop_scene.cpp').read_text(encoding='utf-8')
        self.assertNotIn('CreateFile', scene, 'no file I/O on the render thread')


if __name__ == '__main__':
    unittest.main()
