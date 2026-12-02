from __future__ import annotations

import ctypes
import hashlib
import os
import re
import struct
import unittest
from pathlib import Path

import test_coop_patch_engine as pe
from coop_native_support import CAN_BUILD, REQUIRE_NATIVE
from test_coop_patch_engine import GAME, TWIN_BASE, untagged_constants

ROOT = Path(__file__).resolve().parents[1]
COOP = ROOT / 'native' / 'coop'
HUD_SRC = COOP / 'src' / 'hud'
PACK = Path(os.environ.get('ILC_MRP_PACK', '__no_mrp_pack__'))
NATIVE = CAN_BUILD or REQUIRE_NATIVE

u8, u32, u64, i32 = ctypes.c_uint8, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int32
k32 = ctypes.WinDLL('kernel32', use_last_error=True) if os.name == 'nt' else None
if k32 is not None:
    k32.VirtualAlloc.argtypes = [ctypes.c_void_p, ctypes.c_size_t, u32, u32]
    k32.VirtualAlloc.restype = ctypes.c_void_p
    k32.VirtualFree.argtypes = [ctypes.c_void_p, ctypes.c_size_t, u32]
    k32.VirtualProtect.argtypes = [ctypes.c_void_p, ctypes.c_size_t, u32, ctypes.POINTER(u32)]
MEM_COMMIT_RESERVE, MEM_RELEASE = 0x3000, 0x8000
PAGE_READWRITE, PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE = 0x04, 0x20, 0x40

# ---- game facts (restated) -------------------------------------------------------------------------------------------
MRP_SLOT = 0x209AC68           # MRP section table 0x209ac60, slot 1 (field HUD)
LIVE_MAGIC = 0x0150524D
FIELD_SECTION = 1
STOCK_FP = '24e93218b194875235248869b51c8ca710d297df3f0cf32a8cd204cc2b3dc71c'
REDUCED_FP = '3c2d721e5fc305d28272ce5b61848d79eadd1a5983c56e68c67812d736641a81'
PANEL_STOCK, PANEL_REDUCED = (570, 741, 1800, 304), (950, 741, 1800, 304)
GROUPS = range(40, 52)
FIELDS_STOCK = 110
# The reduced layout's pinned values (the transform restated as its results).
REDUCED_ROOTS = {40: (122, 242, 900, 44), 49: (317, 245, 900, 60), 50: (78, 244, 408, 48), 51: (470, 236, 1350, 66)}
REDUCED_GAPS = {40: 42, 49: 42, 50: 39}
REDUCED_ACTION_ENTRIES = {0: (183, 20, 140, 17), 3: (119, 0, 94, 34), 4: (220, 17, 113, 25)}
REDUCED_DIGIT_G44_E0 = (61, 4, 23, 32)    # 75 %, then 85 % size and 4 lower
REDUCED_TIME_G48_E0 = (75, 7, 18, 20)
REDUCED_ESPER_NAME = ((384, 11, 150, 24), 61)
REDUCED_ROW_NAME_Y = 3
STOCK_ROOTS = {40: (202, 228, 1200, 58), 49: (462, 232, 1200, 80), 50: (170, 230, 544, 64), 51: (0, 220, 1800, 88)}

CIRCLE_SITE = 0x28C5A0
CIRCLE_STOCK = bytes.fromhex('f6834c0d00000174')
CIRCLE_OURS = bytes.fromhex('f6834c0d00000074')
VISION_FORMS = [bytes.fromhex(h) for h in ('39c0909090909074', '3bc0909090909074', '39c00f1f44000074',
                                           '39c066900f1f0074', '3bc00f1f40009074')]
FOREIGN_FORMS = [bytes.fromhex(h) for h in ('e900000000909074', '9090909090909074', '39c0909090909090',
                                            'f6834c0d00000274', '39c0cccccccccc74', '31c0909090909074')]

# layout_state / restore_result / circles enums
L_UNLOADED, L_INVALID, L_SETTLING, L_REDUCED, L_OTHER, L_FOREIGN, L_FAILED, L_BUSY, L_STOCK = range(1, 10)
R_NOTHING, R_DONE, R_GONE, R_CHANGED, R_FAILED, R_BUSY = range(6)
S_UNREADABLE, S_STOCK, S_OURS, S_VISION, S_FOREIGN = range(5)
C_OFF_OURS, C_ADOPTED, C_ON, C_FOREIGN, C_UNREADABLE, C_WRITE_FAILED = range(1, 7)
CR_NOTHING, CR_DONE, CR_GONE, CR_FAILED = range(4)


class LayoutCounters(ctypes.Structure):
    _fields_ = [(n, u64) for n in ('looks', 'quick', 'applied', 'restored', 'dropped', 'foreign', 'invalid',
                                   'settling', 'raced', 'failed', 'busy')]


class LayoutStatus(ctypes.Structure):
    _fields_ = [('state', u32), ('fields', u32), ('base', u64), ('owned_base', u64), ('fingerprint', u8 * 32)]


class CircleCounters(ctypes.Structure):
    _fields_ = [(n, u64) for n in ('looks', 'writes', 'applied', 'restored', 'adopted', 'foreign', 'write_failed',
                                   'dropped')]


class CircleStatus(ctypes.Structure):
    _fields_ = [('state', u32), ('site', u32), ('owned', u8), ('reserved', u8 * 7), ('bytes', u8 * 8)]


class NativeCounters(ctypes.Structure):
    _fields_ = [(n, u64) for n in ('pushed', 'push_refused', 'jobs_ran', 'give_backs', 'exit_restores')]


class NativeStatus(ctypes.Structure):
    _fields_ = [('attached', u8), ('enabled', u8), ('wanted', u8), ('reserved', u8 * 5), ('layout_state', u32),
                ('circles_state', u32), ('circles_site', u32), ('last_job', i32)]


SIGNATURES = {
    'ILCT_RelayoutSizes': ([ctypes.POINTER(u32), u32], u32), 'ILCT_RelayoutReset': ([], None),
    'ILCT_RelayoutSetSlot': ([u64], None), 'ILCT_RelayoutEnsure': ([u64], u32), 'ILCT_RelayoutRestore': ([], i32),
    'ILCT_RelayoutRestoreWaiting': ([u32], i32), 'ILCT_RelayoutOwned': ([], i32), 'ILCT_RelayoutHold': ([i32], i32),
    'ILCT_RelayoutStatus': ([ctypes.POINTER(LayoutStatus)], None),
    'ILCT_RelayoutStats': ([ctypes.POINTER(LayoutCounters)], None),
    'ILCT_CirclesReset': ([], None), 'ILCT_CirclesSetSite': ([u64], None), 'ILCT_CirclesFailCas': ([i32], None),
    'ILCT_CirclesClassify': ([ctypes.c_char_p], u32), 'ILCT_CirclesEnsure': ([], u32),
    'ILCT_CirclesRestore': ([], i32), 'ILCT_CirclesOwned': ([], i32),
    'ILCT_CirclesStatus': ([ctypes.POINTER(CircleStatus)], None),
    'ILCT_CirclesStats': ([ctypes.POINTER(CircleCounters)], None),
    'ILCT_HudNativeReset': ([], None), 'ILCT_HudNativeSetAttached': ([i32], None),
    'ILCT_HudNativeForceLive': ([i32], None), 'ILCT_HudNativeSetEnabled': ([i32], None),
    'ILCT_HudNativeWanted': ([], i32), 'ILCT_HudNativeRunJob': ([u64], i32), 'ILCT_HudNativeTick': ([i32], None),
    'ILCT_TickRunStale': ([u32], i32),
    'ILCT_HudNativeStep': ([u64], None), 'ILCT_HudNativeRestoreAtExit': ([], None),
    'ILCT_HudNativeStatus': ([ctypes.POINTER(NativeStatus)], None),
    'ILCT_HudNativeStats': ([ctypes.POINTER(NativeCounters)], None),
}

_dll = {}


def shared_dll():
    if 'd' not in _dll:
        d = ctypes.WinDLL(str(pe.built()['test']))
        for name, (args, res) in SIGNATURES.items():
            fn = getattr(d, name)
            fn.argtypes, fn.restype = args, res
        _dll['d'] = d
    return _dll['d']


def alloc_low(size: int, protect: int = PAGE_READWRITE) -> int:
    for hint in range(0x40000000, 0xF0000000, 0x01000000):
        at = k32.VirtualAlloc(hint, size, MEM_COMMIT_RESERVE, protect)
        if at:
            return at
    raise AssertionError('no free address range below 4 GiB')


def free(at: int):
    k32.VirtualFree(at, 0, MEM_RELEASE)


def protect(at: int, size: int, prot: int) -> int:
    old = u32()
    if not k32.VirtualProtect(at, size, prot, ctypes.byref(old)):
        raise AssertionError('VirtualProtect failed')
    return old.value


def query_protect(at: int) -> int:
    class MBI(ctypes.Structure):
        _fields_ = [('base', u64), ('alloc_base', u64), ('alloc_protect', u32), ('pad0', u32), ('size', u64),
                    ('state', u32), ('protect', u32), ('type', u32), ('pad1', u32)]
    mbi = MBI()
    k32.VirtualQuery.argtypes = [ctypes.c_void_p, ctypes.POINTER(MBI), ctypes.c_size_t]
    k32.VirtualQuery(at, ctypes.byref(mbi), ctypes.sizeof(mbi))
    return mbi.protect


# ---- the field layout as the game holds it ------------------------------------------------------------------------------

def live_section(pack: bytes, base: int) -> bytes:
    start, end = struct.unpack_from('<II', pack, FIELD_SECTION * 4)
    s = bytearray(pack[start:end])
    s[3] = 1
    count, glist = struct.unpack_from('<II', s, 0x1C)
    struct.pack_into('<I', s, 0x20, base + glist)
    for g in range(count):
        rec = glist + g * 0x14
        struct.pack_into('<I', s, rec + 0x10, base + rec + struct.unpack_from('<I', s, rec + 0x10)[0])
    return bytes(s)


def fields_of(mem: bytes, base: int) -> list[tuple]:
    glist = struct.unpack_from('<I', mem, 0x20)[0] - base
    out = []
    for g in GROUPS:
        rec = glist + g * 0x14
        count = mem[rec]
        out.append((g, -1, 'rect', rec + 4, mem[rec + 4:rec + 12]))
        out.append((g, -1, 'gap', rec + 12, mem[rec + 12:rec + 16]))
        e = struct.unpack_from('<I', mem, rec + 0x10)[0] - base
        for k in range(count):
            size, kind = mem[e], mem[e + 1]
            out.append((g, k, 'rect', e + 4, mem[e + 4:e + 12]))
            if kind == 5 and size >= 0x18:
                out.append((g, k, 'scale', e + 0x10, mem[e + 0x10:e + 0x11]))
            e += size
    return out


def fingerprint(mem: bytes, base: int) -> str:
    return hashlib.sha256(b''.join(f[4] for f in fields_of(mem, base))).hexdigest()


def panel_of(mem: bytes, base: int) -> tuple:
    glist = struct.unpack_from('<I', mem, 0x20)[0] - base
    return struct.unpack_from('<hhhh', mem, glist + 21 * 0x14 + 4)


class LiveLayout:

    def __init__(self, section: bytes | None = None, pack: bytes | None = None, span: int = 0x10000):
        self.span = span
        self.base = alloc_low(span)
        self.section = live_section(pack, self.base) if pack is not None else section(self.base)
        ctypes.memmove(self.base, self.section, len(self.section))
        self.slot = ctypes.c_uint64(self.base)

    @property
    def slot_address(self) -> int:
        return ctypes.addressof(self.slot)

    def image(self) -> bytes:
        return ctypes.string_at(self.base, len(self.section))

    def poke(self, offset: int, data: bytes):
        ctypes.memmove(self.base + offset, data, len(data))

    def group(self, g: int) -> int:
        return struct.unpack_from('<I', self.image(), 0x20)[0] - self.base + g * 0x14

    def rect(self, offset: int) -> tuple:
        return struct.unpack_from('<hhhh', self.image(), offset)

    def entry(self, g: int, k: int) -> int:
        mem = self.image()
        e = struct.unpack_from('<I', mem, self.group(g) + 0x10)[0] - self.base
        for _ in range(k):
            e += mem[e]
        return e

    def close(self):
        free(self.base)


def synthetic_section(base: int) -> bytes:
    glist = 0x30
    entries = glist + 52 * 0x14
    s = bytearray(entries + 52 * 0x18)
    struct.pack_into('<IIII', s, 0, LIVE_MAGIC, 0, 0, 0)
    struct.pack_into('<II', s, 0x1C, 52, base + glist)
    for g in range(52):
        rec = glist + g * 0x14
        e = entries + g * 0x18
        s[rec] = 1
        s[rec + 1] = (g << 2) & 0xFF
        struct.pack_into('<hhhhiI', s, rec + 4, 10 * g, 20, 300, 40, 0, base + e)
        s[e], s[e + 1] = 0x18, 5
        struct.pack_into('<hhhh', s, e + 4, 1, 2, 100, 20)
        s[e + 0x10] = 100
    struct.pack_into('<hhhh', s, glist + 21 * 0x14 + 4, *PANEL_STOCK)
    return bytes(s)


# ---- static -----------------------------------------------------------------------------------------------------------
class StaticTest(unittest.TestCase):
    def test_facts_restated(self):
        facts = (HUD_SRC / 'native_facts.h').read_text(encoding='utf-8')
        self.assertIn(f'FINGERPRINT_STOCK[] = "{STOCK_FP}"', facts)
        self.assertIn(f'FINGERPRINT_REDUCED[] = "{REDUCED_FP}"', facts)
        self.assertIn('MRP_FIELD_SLOT = 0x209AC68;', facts)
        self.assertIn('PANEL_STOCK[4] = {570, 741, 1800, 304}', facts)
        self.assertIn('PANEL_REDUCED[4] = {950, 741, 1800, 304}', facts)
        self.assertIn('CIRCLE_SITE = 0x28C5A0;', facts)
        self.assertIn('CIRCLE_STOCK[8] = {0xF6, 0x83, 0x4C, 0x0D, 0x00, 0x00, 0x01, 0x74}', facts)

    def test_address_constants_tagged(self):
        bad = []
        for path in sorted(HUD_SRC.glob('*')):
            if path.name not in ('native_facts.h', 'relayout.h', 'relayout.cpp', 'circles.h', 'circles.cpp',
                                 'native.h', 'native.cpp'):
                continue
            for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
                bad += [f'{path.name}:{number}: {c}' for c in untagged_constants(line)]
        self.assertEqual(bad, [])

    def test_wiring(self):
        boot = (COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        tick = (COOP / 'src' / 'runtime' / 'tick.cpp').read_text(encoding='utf-8')
        for call in ('hud::native::attach();', 'hud::native::step(now);', 'hud::native::stop();',
                     'hud::native::restore_at_exit();'):
            self.assertEqual(boot.count(call), 1, call)
        # attach before the operation table is sealed; the exit restore after the co-op thread was joined
        self.assertLess(boot.index('hud::native::attach();'), boot.index('gtq::seal();'))
        self.assertLess(boot.index('EV_THREAD_JOINED'), boot.index('hud::native::restore_at_exit();'))
        # the UI tick gives back in every mode: after the LIVE/DRY branch, inside the re-entry flag
        give = tick.index('hud::native::tick(patch::current_mode() == patch::MODE_LIVE);')
        self.assertLess(tick.index('gtq::flush(gtq::REJECT_DISARMED)'), give)
        self.assertLess(give, tick.index('__atomic_store_n(&g_in_tick, 0u'))
        build = (COOP / 'build.py').read_text(encoding='utf-8')
        self.assertIn("'src/hud/relayout.cpp', 'src/hud/circles.cpp', 'src/hud/native.cpp'", build)

    def test_operation_number_unique_and_render(self):
        numbers = {}
        for path in (COOP / 'src').rglob('*.h'):
            for m in re.finditer(r'constexpr uint16_t (OP_[A-Z_]+) = (\d+);', path.read_text(encoding='utf-8')):
                numbers.setdefault(int(m.group(2)), []).append(m.group(1))
        self.assertEqual(numbers.get(24), ['OP_HUD_NATIVE'])
        self.assertEqual({n: v for n, v in numbers.items() if len(v) > 1}, {})
        native = (HUD_SRC / 'native.cpp').read_text(encoding='utf-8')
        self.assertIn('gtq::register_op(OP_HUD_NATIVE, ILC_SITE_SUBSYS_RENDER, op_native)', native)

    def test_target_info_and_its_lua_scaler_untouched(self):
        # The relayout owns groups 21 and 40..51; the Lua TI scaler owns 22..29. Nothing here reads the TI window.
        facts = (HUD_SRC / 'native_facts.h').read_text(encoding='utf-8')
        self.assertIn('GROUP_FIRST = 40;', facts)
        self.assertIn('GROUP_LAST = 51;', facts)
        self.assertIn('GROUP_PANEL = 21;', facts)
        for name in ('relayout.cpp', 'circles.cpp', 'native.cpp'):
            code = (HUD_SRC / name).read_text(encoding='utf-8')
            for fact in ('UI_MANAGER', 'UI_TARGET_INFO', 'WINDOW_FLAGS', 'WINDOW_GROUP'):
                self.assertNotIn(fact, code, f'{name} uses {fact}')
        lua = ROOT / 'prototypes' / 'target_info_scale.lua'
        if lua.is_file():
            text = lua.read_text(encoding='utf-8')
            self.assertIn('M.ROOT_SIGNATURE = {count = 19, index = 22, w = 1400, h = 320}', text)


# ---- the reduced party list on the stock layout ----------------------------------------------------------------------
@unittest.skipUnless(NATIVE, 'requires the pinned MSYS2 g++ (ILC_REQUIRE_NATIVE=1 makes this a failure)')
@unittest.skipUnless(PACK.is_file(), 'set ILC_MRP_PACK to an extracted, unmodified mrppack_ys.bin')
class StockLayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = shared_dll()
        cls.pack = PACK.read_bytes()

    def setUp(self):
        self.d.ILCT_RelayoutReset()
        self.live = LiveLayout(pack=self.pack)
        self.d.ILCT_RelayoutSetSlot(self.live.slot_address)
        self.stock = self.live.image()

    def tearDown(self):
        self.d.ILCT_RelayoutReset()
        self.d.ILCT_RelayoutSetSlot(0)
        self.live.close()

    def status(self) -> LayoutStatus:
        s = LayoutStatus()
        self.d.ILCT_RelayoutStatus(ctypes.byref(s))
        return s

    def stats(self) -> LayoutCounters:
        c = LayoutCounters()
        self.d.ILCT_RelayoutStats(ctypes.byref(c))
        return c

    def reduce(self):
        self.assertEqual(self.d.ILCT_RelayoutEnsure(10_000), L_SETTLING)
        self.assertEqual(self.d.ILCT_RelayoutEnsure(11_250), L_REDUCED)

    def test_stock_fingerprint_and_fields(self):
        self.assertEqual(hashlib.sha256(self.pack).hexdigest()[:8], 'ceec522d')
        self.assertEqual(len(fields_of(self.stock, self.live.base)), FIELDS_STOCK)
        self.assertEqual(fingerprint(self.stock, self.live.base), STOCK_FP)
        self.assertEqual(panel_of(self.stock, self.live.base), PANEL_STOCK)
        for g, rect in STOCK_ROOTS.items():
            self.assertEqual(self.live.rect(self.live.group(g) + 4), rect)
        self.assertEqual(self.d.ILCT_RelayoutEnsure(1), L_SETTLING)
        s = self.status()
        self.assertEqual((s.fields, s.base, bytes(s.fingerprint).hex()), (FIELDS_STOCK, self.live.base, STOCK_FP))

    def test_settle_window_then_reviewed_reduced_layout(self):
        for now in (10_000, 10_500, 11_000, 11_249):
            self.assertEqual(self.d.ILCT_RelayoutEnsure(now), L_SETTLING)
            self.assertEqual(self.live.image(), self.stock, f'written before the settle window ({now})')
        self.assertEqual(self.d.ILCT_RelayoutEnsure(11_250), L_REDUCED)
        mem = self.live.image()
        self.assertEqual(fingerprint(mem, self.live.base), REDUCED_FP)
        self.assertEqual(panel_of(mem, self.live.base), PANEL_REDUCED)
        for g, rect in REDUCED_ROOTS.items():
            self.assertEqual(self.live.rect(self.live.group(g) + 4), rect, f'G{g}')
        for g, gap in REDUCED_GAPS.items():
            self.assertEqual(struct.unpack_from('<i', mem, self.live.group(g) + 12)[0], gap, f'G{g} gap')
        for k, rect in REDUCED_ACTION_ENTRIES.items():
            self.assertEqual(self.live.rect(self.live.entry(50, k) + 4), rect, f'G50 E{k}')
        self.assertEqual(self.live.rect(self.live.entry(44, 0) + 4), REDUCED_DIGIT_G44_E0)
        self.assertEqual(self.live.rect(self.live.entry(48, 0) + 4), REDUCED_TIME_G48_E0)
        esper = self.live.entry(47, 0)
        self.assertEqual((self.live.rect(esper + 4), mem[esper + 0x10]), REDUCED_ESPER_NAME)
        self.assertEqual(self.live.rect(self.live.entry(40, 19) + 4)[1], REDUCED_ROW_NAME_Y)
        # only the owned fields and the panel changed
        allowed = {f[3] + k for f in fields_of(self.stock, self.live.base) for k in range(len(f[4]))}
        glist = struct.unpack_from('<I', self.stock, 0x20)[0] - self.live.base
        allowed |= {glist + 21 * 0x14 + 4 + k for k in range(8)}
        changed = {i for i, (a, b) in enumerate(zip(self.stock, mem)) if a != b}
        self.assertTrue(changed and changed <= allowed, sorted(changed - allowed)[:8])
        s = self.status()
        self.assertEqual((s.state, s.owned_base, bytes(s.fingerprint).hex()), (L_REDUCED, self.live.base, REDUCED_FP))
        self.assertEqual(self.stats().applied, 1)

    def test_reduced_layout_is_idempotent_through_the_guard(self):
        self.reduce()
        image = self.live.image()
        looks = self.stats().looks
        for now in (12_000, 12_500, 13_000):
            self.assertEqual(self.d.ILCT_RelayoutEnsure(now), L_REDUCED)
        self.assertEqual(self.live.image(), image)
        c = self.stats()
        self.assertEqual((c.quick, c.looks, c.applied), (3, looks, 1))

    def test_restore_is_byte_identical(self):
        self.reduce()
        self.assertEqual(self.d.ILCT_RelayoutOwned(), 1)
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_DONE)
        self.assertEqual(self.live.image(), self.stock)
        self.assertEqual(self.d.ILCT_RelayoutOwned(), 0)
        self.assertEqual(self.status().state, L_STOCK)
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_NOTHING)
        # wanted again: a fresh settle, then the same reduced bytes
        self.assertEqual(self.d.ILCT_RelayoutEnsure(20_000), L_SETTLING)
        self.assertEqual(self.d.ILCT_RelayoutEnsure(21_250), L_REDUCED)
        self.assertEqual(fingerprint(self.live.image(), self.live.base), REDUCED_FP)
        self.assertEqual(self.d.ILCT_RelayoutRestoreWaiting(5), R_DONE)
        self.assertEqual(self.live.image(), self.stock)

    def test_reloaded_in_place_is_not_restored_and_is_reduced_again(self):
        self.reduce()
        self.live.poke(0, self.stock)  # the game reloads the layout at the same address
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_GONE)
        self.assertEqual(self.live.image(), self.stock)
        self.reduce()
        self.live.poke(0, self.stock)
        self.assertEqual(self.d.ILCT_RelayoutEnsure(30_000), L_SETTLING)  # guard broken: a full look, settle again
        self.assertEqual(self.d.ILCT_RelayoutEnsure(31_250), L_REDUCED)
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_DONE)
        self.assertEqual(self.live.image(), self.stock)

    def test_replaced_allocation_is_not_written(self):
        self.reduce()
        reduced = self.live.image()
        other = LiveLayout(pack=self.pack)
        try:
            self.live.slot.value = other.base
            self.assertEqual(self.d.ILCT_RelayoutRestore(), R_GONE)
            self.assertEqual(self.live.image(), reduced, 'the old allocation was written')
            self.assertEqual(other.image(), live_section(self.pack, other.base))
            self.assertEqual(self.d.ILCT_RelayoutOwned(), 0)
        finally:
            self.live.slot.value = self.live.base
            other.close()

    def test_changed_by_someone_else_after_apply_is_left_alone(self):
        self.reduce()
        row = self.live.group(40) + 4
        self.live.poke(row, struct.pack('<h', 123))
        changed = self.live.image()
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_CHANGED)
        self.assertEqual(self.live.image(), changed)
        self.assertEqual(self.d.ILCT_RelayoutEnsure(40_000), L_FOREIGN)
        self.assertEqual(self.live.image(), changed)

    def test_foreign_layout_skipped_with_zero_writes(self):
        cases = {
            'G40 x': (self.live.group(40) + 4, struct.pack('<h', 203)),
            'G50 text scale': (self.live.entry(50, 1) + 0x10, b'\x51'),  # stock 80
            'G21 panel x': (self.live.group(21) + 4, struct.pack('<h', 571)),
        }
        for name, (offset, data) in cases.items():
            with self.subTest(name):
                self.live.poke(0, self.stock)
                self.d.ILCT_RelayoutReset()
                self.live.poke(offset, data)
                before = self.live.image()
                for now in (1, 5_000, 10_000):
                    self.assertEqual(self.d.ILCT_RelayoutEnsure(now), L_FOREIGN)
                self.assertEqual(self.live.image(), before)
                self.assertGreaterEqual(self.stats().foreign, 3)
                self.assertEqual(self.d.ILCT_RelayoutRestore(), R_NOTHING)

    def test_reduced_layout_we_did_not_write_is_left_alone(self):
        self.reduce()
        reduced = self.live.image()
        self.d.ILCT_RelayoutReset()  # a module instance that never wrote it
        self.assertEqual(self.d.ILCT_RelayoutEnsure(50_000), L_OTHER)
        self.assertEqual(self.d.ILCT_RelayoutRestore(), R_NOTHING)
        self.assertEqual(self.live.image(), reduced)

    def test_unloaded_and_invalid_records(self):
        self.live.slot.value = 0
        self.assertEqual(self.d.ILCT_RelayoutEnsure(1), L_UNLOADED)
        self.live.slot.value = self.live.base
        self.live.poke(3, b'\x00')  # the on-disk magic: not live yet
        self.assertEqual(self.d.ILCT_RelayoutEnsure(2), L_UNLOADED)
        self.live.poke(0, self.stock)
        self.live.poke(self.live.entry(40, 0), b'\x08')  # entry shorter than its header
        self.assertEqual(self.d.ILCT_RelayoutEnsure(3), L_INVALID)
        self.live.poke(0, self.stock)
        self.live.poke(self.live.group(45) + 0x10, struct.pack('<I', self.live.base + 0x20000))  # outside the section
        self.assertEqual(self.d.ILCT_RelayoutEnsure(4), L_INVALID)
        self.live.poke(0, self.stock)
        self.live.poke(0x1C, struct.pack('<I', 40))  # too few groups
        self.assertEqual(self.d.ILCT_RelayoutEnsure(5), L_INVALID)
        self.assertEqual(self.live.image()[0x20:], self.stock[0x20:])

    def test_busy_state(self):
        self.assertEqual(self.d.ILCT_RelayoutHold(1), 1)
        try:
            self.assertEqual(self.d.ILCT_RelayoutEnsure(1), L_BUSY)
            self.assertEqual(self.d.ILCT_RelayoutRestore(), R_BUSY)
            self.assertEqual(self.d.ILCT_RelayoutRestoreWaiting(3), R_BUSY)
        finally:
            self.d.ILCT_RelayoutHold(0)
        self.assertEqual(self.live.image(), self.stock)


@unittest.skipUnless(NATIVE, 'requires the pinned MSYS2 g++ (ILC_REQUIRE_NATIVE=1 makes this a failure)')
class SyntheticLayoutTest(unittest.TestCase):

    def setUp(self):
        self.d = shared_dll()
        self.d.ILCT_RelayoutReset()
        self.live = LiveLayout(section=synthetic_section)
        self.d.ILCT_RelayoutSetSlot(self.live.slot_address)

    def tearDown(self):
        self.d.ILCT_RelayoutReset()
        self.d.ILCT_RelayoutSetSlot(0)
        self.live.close()

    def test_unknown_layout_is_foreign_and_never_written(self):
        before = self.live.image()
        for now in (1, 2_000, 4_000):
            self.assertEqual(self.d.ILCT_RelayoutEnsure(now), L_FOREIGN)
        self.assertEqual(self.live.image(), before)
        s = LayoutStatus()
        self.d.ILCT_RelayoutStatus(ctypes.byref(s))
        self.assertEqual((s.fields, bytes(s.fingerprint).hex()), (12 * 4, fingerprint(before, self.live.base)))

    def test_struct_mirrors(self):
        out = (u32 * 6)()
        self.assertEqual(self.d.ILCT_RelayoutSizes(out, 6), 6)
        self.assertEqual(list(out), [ctypes.sizeof(t) for t in (LayoutCounters, LayoutStatus, CircleCounters,
                                                               CircleStatus, NativeCounters, NativeStatus)])


# ---- target circles ---------------------------------------------------------------------------------------------------
class CodePage:

    def __init__(self, window: bytes):
        self.page = alloc_low(0x1000, PAGE_READWRITE)
        self.site = self.page + 0x5A0
        ctypes.memmove(self.site - 0x10, b'\xCC' * 0x30, 0x30)
        self.write(window)

    def write(self, window: bytes):
        protect(self.page, 0x1000, PAGE_READWRITE)
        ctypes.memmove(self.site, window, 8)
        protect(self.page, 0x1000, PAGE_EXECUTE_READ)

    def window(self) -> bytes:
        return ctypes.string_at(self.site, 8)

    def surroundings(self) -> bytes:
        return ctypes.string_at(self.site - 0x10, 0x10) + ctypes.string_at(self.site + 8, 0x18)

    def close(self):
        free(self.page)


@unittest.skipUnless(NATIVE, 'requires the pinned MSYS2 g++ (ILC_REQUIRE_NATIVE=1 makes this a failure)')
class CircleTest(unittest.TestCase):
    def setUp(self):
        self.d = shared_dll()
        self.d.ILCT_CirclesReset()
        self.code = CodePage(CIRCLE_STOCK)
        self.d.ILCT_CirclesSetSite(self.code.site)

    def tearDown(self):
        self.d.ILCT_CirclesReset()
        self.d.ILCT_CirclesSetSite(0)
        self.code.close()

    def stats(self) -> CircleCounters:
        c = CircleCounters()
        self.d.ILCT_CirclesStats(ctypes.byref(c))
        return c

    def test_classes(self):
        self.assertEqual(self.d.ILCT_CirclesClassify(CIRCLE_STOCK), S_STOCK)
        self.assertEqual(self.d.ILCT_CirclesClassify(CIRCLE_OURS), S_OURS)
        for form in VISION_FORMS:
            self.assertEqual(self.d.ILCT_CirclesClassify(form), S_VISION, form.hex())
        for form in FOREIGN_FORMS:
            self.assertEqual(self.d.ILCT_CirclesClassify(form), S_FOREIGN, form.hex())

    def test_ours_differs_from_stock_in_the_immediate_only(self):
        self.assertEqual([i for i in range(8) if CIRCLE_STOCK[i] != CIRCLE_OURS[i]], [6])

    def test_apply_and_restore_one_byte(self):
        around = self.code.surroundings()
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        self.assertEqual(self.code.window(), CIRCLE_OURS)
        self.assertEqual(query_protect(self.code.site), PAGE_EXECUTE_READ)
        self.assertEqual(self.d.ILCT_CirclesOwned(), 1)
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)  # idempotent, no second write
        self.assertEqual(self.stats().writes, 1)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_DONE)
        self.assertEqual(self.code.window(), CIRCLE_STOCK)
        self.assertEqual(self.code.surroundings(), around)
        self.assertEqual(query_protect(self.code.site), PAGE_EXECUTE_READ)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_NOTHING)

    def test_vision_patch_adopted_with_zero_writes(self):
        for form in VISION_FORMS:
            with self.subTest(form.hex()):
                self.d.ILCT_CirclesReset()
                self.code.write(form)
                self.assertEqual(self.d.ILCT_CirclesEnsure(), C_ADOPTED)
                self.assertEqual(self.d.ILCT_CirclesRestore(), CR_NOTHING)
                self.assertEqual(self.code.window(), form)
                self.assertEqual(self.stats().writes, 0)
                s = CircleStatus()
                self.d.ILCT_CirclesStatus(ctypes.byref(s))
                self.assertEqual((s.site, s.owned, bytes(s.bytes)), (S_VISION, 0, form))

    def test_vision_over_ours_then_vision_off(self):
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        self.code.write(VISION_FORMS[0])   # Vision turns its option on over ours
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_ADOPTED)
        self.assertEqual(self.d.ILCT_CirclesOwned(), 0)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_NOTHING)
        self.assertEqual(self.code.window(), VISION_FORMS[0])
        self.code.write(CIRCLE_STOCK)      # Vision turns it off: its original bytes
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        self.assertEqual(self.code.window(), CIRCLE_OURS)

    def test_vision_over_ours_before_a_restore(self):
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        self.code.write(VISION_FORMS[2])
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_GONE)
        self.assertEqual(self.code.window(), VISION_FORMS[2])

    def test_our_form_not_written_by_us_is_adopted(self):
        self.code.write(CIRCLE_OURS)
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_ADOPTED)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_NOTHING)
        self.assertEqual(self.code.window(), CIRCLE_OURS)

    def test_foreign_bytes_skipped_with_zero_writes(self):
        for form in FOREIGN_FORMS:
            with self.subTest(form.hex()):
                self.d.ILCT_CirclesReset()
                self.code.write(form)
                self.assertEqual(self.d.ILCT_CirclesEnsure(), C_FOREIGN)
                self.assertEqual(self.code.window(), form)
                self.assertEqual(self.stats().writes, 0)

    def test_failed_exchange_changes_nothing(self):
        self.d.ILCT_CirclesFailCas(1)
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_WRITE_FAILED)
        self.assertEqual(self.code.window(), CIRCLE_STOCK)
        self.assertEqual(self.d.ILCT_CirclesOwned(), 0)
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        self.d.ILCT_CirclesFailCas(1)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_FAILED)
        self.assertEqual(self.code.window(), CIRCLE_OURS)
        self.assertEqual(self.d.ILCT_CirclesOwned(), 1)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_DONE)
        self.assertEqual(self.code.window(), CIRCLE_STOCK)


@unittest.skipUnless(NATIVE and GAME, 'requires the pinned MSYS2 g++ and IVALICE_LEGACY_GAME (the image twin)')
class CircleTwinTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.twin = pe.Twin.get()
        cls.d = shared_dll()

    def setUp(self):
        self.twin.reset()
        self.d.ILCT_CirclesReset()
        self.d.ILCT_CirclesSetSite(0)
        self.image = self.twin.image()
        self.protections = pe.regions(TWIN_BASE, TWIN_BASE + pe.TWIN_SIZE)

    def tearDown(self):
        self.d.ILCT_CirclesReset()
        self.twin.reset()

    def test_stock_site_and_the_area_ring_path_untouched(self):
        self.assertEqual(ctypes.string_at(CIRCLE_SITE, 8), CIRCLE_STOCK)
        # the area list draw (0x3f3260, called at 0x28ed34) and the area node factory (0x2911d0) are elsewhere
        self.assertFalse(CIRCLE_SITE <= 0x28ED34 < CIRCLE_SITE + 8)
        self.assertNotIn(CIRCLE_SITE, range(0x3F3260, 0x3F3268))

    def test_apply_restore_byte_identical(self):
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_OFF_OURS)
        after = self.twin.image()
        diff = [TWIN_BASE + i for i, (a, b) in enumerate(zip(self.image, after)) if a != b]
        self.assertEqual(diff, [CIRCLE_SITE + 6])
        self.assertEqual(pe.regions(TWIN_BASE, TWIN_BASE + pe.TWIN_SIZE), self.protections)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_DONE)
        self.assertEqual(self.twin.image(), self.image)
        self.assertEqual(pe.regions(TWIN_BASE, TWIN_BASE + pe.TWIN_SIZE), self.protections)

    def test_vision_patched_site_adopted_zero_writes(self):
        self.twin.poke(CIRCLE_SITE, VISION_FORMS[0][:7])
        patched = self.twin.image()
        self.assertEqual(self.d.ILCT_CirclesEnsure(), C_ADOPTED)
        self.assertEqual(self.d.ILCT_CirclesRestore(), CR_NOTHING)
        self.assertEqual(self.twin.image(), patched)
        c = CircleCounters()
        self.d.ILCT_CirclesStats(ctypes.byref(c))
        self.assertEqual(c.writes, 0)


@unittest.skipUnless(NATIVE, 'requires the pinned MSYS2 g++ (ILC_REQUIRE_NATIVE=1 makes this a failure)')
class OwnerTest(unittest.TestCase):
    def setUp(self):
        self.d = shared_dll()
        for reset in ('ILCT_RelayoutReset', 'ILCT_CirclesReset', 'ILCT_HudNativeReset'):
            getattr(self.d, reset)()
        self.d.ILCT_HudNativeSetAttached(1)
        self.d.ILCT_HudDrvSetLayer(1)
        self.code = CodePage(CIRCLE_STOCK)
        self.d.ILCT_CirclesSetSite(self.code.site)
        self.live = LiveLayout(pack=PACK.read_bytes()) if PACK.is_file() else None
        if self.live is not None:
            self.d.ILCT_RelayoutSetSlot(self.live.slot_address)
            self.stock = self.live.image()
        else:
            self.d.ILCT_RelayoutSetSlot(self.code.page + 0x800)  # reads zero: unloaded

    def tearDown(self):
        for reset in ('ILCT_RelayoutReset', 'ILCT_CirclesReset', 'ILCT_HudNativeReset'):
            getattr(self.d, reset)()
        self.d.ILCT_HudNativeSetAttached(0)
        self.d.ILCT_HudDrvSetLayer(0)
        self.d.ILCT_RelayoutSetSlot(0)
        self.d.ILCT_CirclesSetSite(0)
        self.code.close()
        if self.live is not None:
            self.live.close()

    def stats(self) -> NativeCounters:
        c = NativeCounters()
        self.d.ILCT_HudNativeStats(ctypes.byref(c))
        return c

    def apply(self):
        self.d.ILCT_HudNativeForceLive(1)
        self.assertEqual(self.d.ILCT_HudNativeRunJob(10_000), 1)
        self.assertEqual(self.d.ILCT_HudNativeRunJob(11_250), 1)
        self.assertEqual(self.code.window(), CIRCLE_OURS)
        if self.live is not None:
            self.assertEqual(fingerprint(self.live.image(), self.live.base), REDUCED_FP)

    def assert_stock(self):
        self.assertEqual(self.code.window(), CIRCLE_STOCK)
        if self.live is not None:
            self.assertEqual(self.live.image(), self.stock)

    def test_wanted_tick_keeps_both(self):
        self.apply()
        for _ in range(3):
            self.d.ILCT_HudNativeTick(1)
        self.assertEqual(self.code.window(), CIRCLE_OURS)
        self.assertEqual(self.stats().give_backs, 0)
        s = NativeStatus()
        self.d.ILCT_HudNativeStatus(ctypes.byref(s))
        self.assertEqual((s.attached, s.enabled, s.wanted, s.circles_state, s.circles_site),
                         (1, 1, 1, C_OFF_OURS, S_OURS))
        if self.live is not None:
            self.assertEqual(s.layout_state, L_REDUCED)

    def test_kill_switch_or_render_off_gives_both_back_on_the_next_tick(self):
        self.apply()
        self.d.ILCT_HudNativeForceLive(0)   # F8 clears every subsystem bit; the RENDER switch clears this one
        self.assertEqual(self.d.ILCT_HudNativeWanted(), 0)
        self.d.ILCT_HudNativeTick(1)
        self.assert_stock()
        self.d.ILCT_HudNativeTick(1)        # nothing left: no second give-back
        self.assertEqual(self.stats().give_backs, 1)

    def test_a_stalled_co_op_thread_gives_both_back(self):
        self.apply()
        self.assertEqual(self.d.ILCT_TickRunStale(1), 0, 'RUN_ORIGINAL: the stock tick runs')
        self.assert_stock()
        self.assertEqual(self.stats().give_backs, 1)

    def test_element_switch_off_gives_both_back(self):
        self.apply()
        self.d.ILCT_HudNativeSetEnabled(0)
        self.d.ILCT_HudNativeTick(1)
        self.assert_stock()

    def test_dry_mode_gives_both_back(self):
        self.apply()
        self.d.ILCT_HudNativeTick(0)
        self.assert_stock()

    def test_exit_restores_both(self):
        self.apply()
        self.d.ILCT_HudNativeRestoreAtExit()
        self.assert_stock()
        self.assertEqual(self.stats().exit_restores, 1)
        self.d.ILCT_HudNativeRestoreAtExit()
        self.assertEqual(self.stats().exit_restores, 1)

    def test_nothing_pushed_while_not_wanted(self):
        self.d.ILCT_HudNativeForceLive(0)
        for now in (1_000, 2_000, 3_000):
            self.d.ILCT_HudNativeStep(now)
        c = self.stats()
        self.assertEqual((c.pushed, c.push_refused), (0, 0))
        self.assert_stock()

    def test_not_attached_does_nothing(self):
        self.apply()
        self.d.ILCT_HudNativeSetAttached(0)
        self.d.ILCT_HudNativeForceLive(0)
        self.d.ILCT_HudNativeTick(1)
        self.assertEqual(self.code.window(), CIRCLE_OURS)
        self.d.ILCT_HudNativeSetAttached(1)
        self.d.ILCT_HudNativeTick(1)
        self.assert_stock()



# ---- the target circle (target_circle.*) --------------------------------------------------------------------------------
TC_OP = 28
TC_FNS = {'FN_REQUEST': 0x290370, 'FN_RETIRE': 0x290990, 'FN_CLEAR': 0x2909F0, 'FN_TARGETABLE': 0x273710,
          'FN_IS_PARTY': 0x273880, 'FN_LOOKUP': 0x3588B0, 'FN_CATEGORY': 0x263C20}
TC_REQUEST, TC_RETIRE, TC_CLEAR = 1, 2, 3
JOB_REQUESTED, JOB_SUPERSEDED, JOB_NO_UI, JOB_REFUSED, JOB_SHOWN = 1, 2, 3, 4, 5
NO_SEAT = 0xFFFFFFFF
FOE_A, FOE_B, NEUTRAL, MIMIC, HUNT, ALLY = 0x10010040, 0x10010041, 0x10010042, 0x10010043, 0x10010044, 0x10000002
FAKE_UI = 0x7FFE0000
EPOCH = 7


class SeatPick(ctypes.Structure):
    _fields_ = [('hovered', u32), ('confirmed', u32), ('hovered_since', u64), ('confirmed_ms', u64),
                ('hovered_ok', u8), ('confirmed_ok', u8), ('reserved', u8 * 6)]


class TcStatus(ctypes.Structure):
    _fields_ = [('attached', u8), ('enabled', u8), ('site', u8), ('kind', u8), ('wanted', u32), ('applied', u32),
                ('applied_epoch', u32), ('last_job', i32), ('reserved', u32)]


class TcCounters(ctypes.Structure):
    _fields_ = [(n, u64) for n in ('samples', 'pushed', 'push_refused', 'jobs', 'requested', 'refused', 'retired',
                                   'cleared')]


class TcEntry(ctypes.Structure):
    _fields_ = [('fn', u32), ('handle', u32), ('route', u32), ('kind', u32)]


TC_SIGNATURES = {
    'ILCT_TcSizes': ([ctypes.POINTER(u32), u32], u32), 'ILCT_TcReset': ([], None), 'ILCT_TcUseDoubles': ([i32], None),
    'ILCT_TcActor': ([u32, u32, i32, i32, i32], i32), 'ILCT_TcLog': ([ctypes.POINTER(TcEntry), u32], u32),
    'ILCT_TcClearLog': ([], None), 'ILCT_TcChoose': ([ctypes.POINTER(SeatPick), u32, ctypes.POINTER(u32)], u32),
    'ILCT_TcKindFor': ([i32, i32], u32), 'ILCT_TcFoeType': ([u32], i32), 'ILCT_TcTrack': ([u32, u32, u64], u64),
    'ILCT_TcSetAttached': ([i32], None), 'ILCT_TcForceLive': ([i32], None), 'ILCT_TcSetEnabled': ([i32], None),
    'ILCT_TcSetWanted': ([u32], None), 'ILCT_TcSetUi': ([u64], None), 'ILCT_TcPinned': ([u64], i32),
    'ILCT_TcRunJob': ([u64, u32, u32], i32), 'ILCT_TcTick': ([i32, u32], None), 'ILCT_TcStop': ([], None),
    'ILCT_TcStep': ([u64], None), 'ILCT_TcForceP1Owned': ([i32], None), 'ILCT_TcUiBuffer': ([], u64),
    'ILCT_TcStockRequest': ([u32], None), 'ILCT_TcNodeState': ([u32], None),
    'ILCT_TcTintDecide': ([ctypes.c_void_p], u32), 'ILCT_TcStockPalette': ([u32], u32),
    'ILCT_TcTex0': ([u64, u32], u64), 'ILCT_TcSetTintOk': ([i32], None), 'ILCT_TcSetWant': ([u32, u32], None),
    'ILCT_TcTinted': ([], u64), 'ILCT_TcTint': ([u64], None), 'ILCT_TcStaleTick': ([], None),
    'ILCT_TcTintPinned': ([u64], i32),
    'ILCT_TcPins': ([ctypes.POINTER(u64), ctypes.POINTER(u32), u32], u32),
    'ILCT_McUseDoubles': ([i32], None), 'ILCT_McSetArena': ([u64], None), 'ILCT_McForceReady': ([i32], None),
    'ILCT_McForceMask': ([i32], None), 'ILCT_McWant': ([u32, u32, u32], None),
    'ILCT_McSeat': ([u32, ctypes.c_void_p], None), 'ILCT_McTick': ([u32], None), 'ILCT_McDraw': ([u32], i32),
    'ILCT_McLog': ([ctypes.c_void_p, u32], u32), 'ILCT_McArenaLow': ([u64, u64], i32),
    'ILCT_McSetRetry': ([i32], None), 'ILCT_McStatus': ([ctypes.c_void_p], None), 'ILCT_McTexClut': ([], u64),
    'ILCT_McTexEntry': ([], u64), 'ILCT_McSetNoTex': ([i32], None),
    'ILCT_TcStatus': ([ctypes.POINTER(TcStatus)], None), 'ILCT_TcStats': ([ctypes.POINTER(TcCounters)], None),
}


def tc_dll():
    d = shared_dll()
    if 'tc' not in _dll:
        for name, (args, res) in TC_SIGNATURES.items():
            fn = getattr(d, name)
            fn.argtypes, fn.restype = args, res
        _dll['tc'] = True
    return d


class TargetCircleStaticTest(unittest.TestCase):
    def test_no_pin_lies_in_a_patch_rows_hook_window(self):
        # attach runs after the install: a pin over another row's hook window would read MinHook's jump.
        d = tc_dll()
        va, ln = (u64 * 32)(), (u32 * 32)()
        n = d.ILCT_TcPins(va, ln, 32)
        self.assertGreater(n, 8)
        windows = [(r['id'], r['rva'] + 0x120000, max(r['hook_len'], r['length'])) for r in pe.site_rows()
                   if r['policy'] == 'PATCH']
        for k in range(n):
            for sid, start, length in windows:
                self.assertFalse(va[k] < start + length and start < va[k] + ln[k],
                                 f'pin {va[k]:#x}+{ln[k]} overlaps {sid}')

    def test_facts_and_operation_number(self):
        h = (HUD_SRC / 'target_circle.h').read_text(encoding='utf-8')
        for name, va in TC_FNS.items():
            self.assertIn(f'constexpr uint64_t {name} = 0x{va:X};', h)
        self.assertIn('constexpr uint64_t UI_PTR = 0x209BE80;', h)
        self.assertIn(f'constexpr uint16_t OP_HUD_CIRCLE = {TC_OP};', h)
        numbers = {}
        for path in (COOP / 'src').rglob('*.h'):
            for m in re.finditer(r'constexpr uint16_t (OP_[A-Z_]+) = (\d+);', path.read_text(encoding='utf-8')):
                numbers.setdefault(int(m.group(2)), []).append(m.group(1))
        self.assertEqual(numbers.get(TC_OP), ['OP_HUD_CIRCLE'])
        self.assertEqual({n: v for n, v in numbers.items() if len(v) > 1}, {})
        cpp = (HUD_SRC / 'target_circle.cpp').read_text(encoding='utf-8')
        self.assertIn('gtq::register_op(OP_HUD_CIRCLE, ILC_SITE_SUBSYS_TARGETS_CARDS, op_circle)', cpp)
        self.assertLess(cpp.index('if (!pinned(r))'), cpp.index('gtq::register_op(OP_HUD_CIRCLE'),
                        'no operation without the pinned function bytes')

    def test_address_constants_tagged(self):
        bad = []
        for name in ('target_circle.h', 'target_circle.cpp'):
            for number, line in enumerate((HUD_SRC / name).read_text(encoding='utf-8').splitlines(), 1):
                bad += [f'{name}:{number}: {c}' for c in untagged_constants(line)]
        self.assertEqual(bad, [])

    def test_wiring(self):
        boot = (COOP / 'src' / 'boot' / 'boot.cpp').read_text(encoding='utf-8')
        tick = (COOP / 'src' / 'runtime' / 'tick.cpp').read_text(encoding='utf-8')
        for call in ('hud::target_circle::attach(g_host.image_base);', 'hud::target_circle::step(now);',
                     'hud::target_circle::stop();'):
            self.assertEqual(boot.count(call), 1, call)
        self.assertLess(boot.index('hud::target_circle::attach(g_host.image_base);'), boot.index('gtq::seal();'))
        self.assertLess(boot.index('hud::target_circle::attach('),
                        boot.index('hud::battle_hud::configure_from_settings('),
                        'the element mapping asks whether the operation is registered')
        self.assertLess(boot.index('frontend::step(now);'), boot.index('hud::target_circle::step(now);'))
        give = tick.index('hud::target_circle::tick(patch::current_mode() == patch::MODE_LIVE, epoch);')
        self.assertLess(tick.index('gtq::drain()'), give, 'after the drain: a job of this frame is seen')
        self.assertLess(give, tick.index('__atomic_store_n(&g_in_tick, 0u'))
        build = (COOP / 'build.py').read_text(encoding='utf-8')
        self.assertIn("SOURCES += ['src/hud/target_circle.cpp']", build)
        bh = (HUD_SRC / 'battle_hud.cpp').read_text(encoding='utf-8')
        self.assertIn('target_circle::set_enabled(circle);', bh)
        self.assertIn('(circle && !target_circle::active() ? native::PART_CIRCLES : 0u)', bh)

    def test_no_blocking_and_no_logging_on_the_game_thread(self):
        cpp = (HUD_SRC / 'target_circle.cpp').read_text(encoding='utf-8')
        for word in ('Sleep(', 'WaitFor', 'malloc', 'new ', 'EnterCriticalSection', 'VirtualProtect'):
            self.assertNotIn(word, cpp)
        for start, end in (('int32_t run_job(', 'namespace multi {' + chr(10) + 'void tick_body('), ('void tick(bool live', 'const counters*')):
            body = cpp[cpp.index(start):cpp.index(end)]
            self.assertNotIn('log::', body, start)


class TargetCircleChoiceTest(unittest.TestCase):
    def setUp(self):
        self.d = tc_dll()
        self.d.ILCT_TcReset()

    def tearDown(self):
        self.d.ILCT_TcReset()

    def test_sizes(self):
        out = (u32 * 8)()
        n = self.d.ILCT_TcSizes(out, 8)
        self.assertEqual(list(out[:n]), [ctypes.sizeof(SeatPick), ctypes.sizeof(TcStatus), ctypes.sizeof(TcCounters),
                                         ctypes.sizeof(TcEntry)])

    def choose(self, seats: dict) -> tuple:
        picks = (SeatPick * 4)()
        for s, v in seats.items():
            for k, x in v.items():
                setattr(picks[s], k, x)
        seat = u32()
        return self.d.ILCT_TcChoose(picks, 4, ctypes.byref(seat)), seat.value

    def test_the_newest_hover_wins(self):
        self.assertEqual(self.choose({0: dict(hovered=FOE_A, hovered_ok=1, hovered_since=100),
                                      2: dict(hovered=FOE_B, hovered_ok=1, hovered_since=250)}), (FOE_B, 2))
        self.assertEqual(self.choose({0: dict(hovered=FOE_A, hovered_ok=1, hovered_since=300),
                                      2: dict(hovered=FOE_B, hovered_ok=1, hovered_since=250)}), (FOE_A, 0))

    def test_a_tie_goes_to_the_lower_seat(self):
        self.assertEqual(self.choose({1: dict(hovered=FOE_A, hovered_ok=1, hovered_since=100),
                                      3: dict(hovered=FOE_B, hovered_ok=1, hovered_since=100)}), (FOE_A, 1))
        self.assertEqual(self.choose({1: dict(confirmed=FOE_A, confirmed_ok=1, confirmed_ms=100),
                                      3: dict(confirmed=FOE_B, confirmed_ok=1, confirmed_ms=100)}), (FOE_A, 1))

    def test_a_hover_that_is_no_live_foe_is_skipped(self):
        self.assertEqual(self.choose({0: dict(hovered=FOE_A, hovered_ok=0, hovered_since=900),
                                      1: dict(hovered=FOE_B, hovered_ok=1, hovered_since=100)}), (FOE_B, 1))

    def test_any_hover_beats_every_confirmed_target(self):
        self.assertEqual(self.choose({0: dict(confirmed=FOE_A, confirmed_ok=1, confirmed_ms=900),
                                      1: dict(hovered=FOE_B, hovered_ok=1, hovered_since=100)}), (FOE_B, 1))

    def test_without_a_hover_the_newest_confirmed_target_that_still_holds(self):
        self.assertEqual(self.choose({0: dict(confirmed=FOE_A, confirmed_ok=1, confirmed_ms=100),
                                      1: dict(confirmed=FOE_B, confirmed_ok=1, confirmed_ms=200)}), (FOE_B, 1))
        self.assertEqual(self.choose({0: dict(confirmed=FOE_A, confirmed_ok=1, confirmed_ms=100),
                                      1: dict(confirmed=FOE_B, confirmed_ok=0, confirmed_ms=200)}), (FOE_A, 0),
                         'a confirmed target that died or is no longer the seat target is skipped')
        self.assertEqual(self.choose({0: dict(hovered=FOE_A, hovered_ok=0, hovered_since=5,
                                              confirmed=FOE_B, confirmed_ok=1, confirmed_ms=1)}), (FOE_B, 0))

    def test_nothing_means_no_circle(self):
        self.assertEqual(self.choose({}), (0, NO_SEAT))
        self.assertEqual(self.choose({0: dict(hovered=0, hovered_ok=1, confirmed=0, confirmed_ok=1)}), (0, NO_SEAT))

    def test_the_stock_colour_rule(self):
        expected = {0: 1, 1: 2, 2: 2, 3: 0, 4: 1, 5: 1, 6: 1, 7: 2, 8: 1, -1: 1}
        for category, kind in expected.items():
            self.assertEqual(self.d.ILCT_TcKindFor(0, category), kind, category)
            self.assertEqual(self.d.ILCT_TcKindFor(1, category), 1, 'a party member is kind 1')

    def test_foe_types_are_the_target_pages_foes(self):
        self.assertEqual([t for t in range(16) if self.d.ILCT_TcFoeType(t)], [1, 4, 7])

    def test_the_hover_since_tracker(self):
        d = self.d
        self.assertEqual(d.ILCT_TcTrack(0, FOE_A, 100), 100)
        self.assertEqual(d.ILCT_TcTrack(0, FOE_A, 400), 100, 'the same foe keeps its time')
        self.assertEqual(d.ILCT_TcTrack(0, FOE_B, 500), 500, 'a new foe is a new hover')
        self.assertEqual(d.ILCT_TcTrack(0, 0, 600), 0)
        self.assertEqual(d.ILCT_TcTrack(0, FOE_B, 700), 700, 'back on a foe after leaving it is a new hover')
        self.assertEqual(d.ILCT_TcTrack(1, FOE_B, 0), 1, 'time 0 still reads as hovered')
        self.assertEqual(d.ILCT_TcTrack(4, FOE_A, 800), 0, 'no fifth seat')


class TargetCircleJobTest(unittest.TestCase):

    def setUp(self):
        d = self.d = tc_dll()
        d.ILCT_TcReset()
        d.ILCT_TcUseDoubles(1)
        d.ILCT_TcSetAttached(1)
        d.ILCT_TcForceLive(1)
        d.ILCT_TcForceP1Owned(1)
        self.ui = d.ILCT_TcUiBuffer()
        d.ILCT_TcSetUi(self.ui)
        for slot, (h, cat) in enumerate(((FOE_A, 1), (FOE_B, 2), (NEUTRAL, 3), (MIMIC, 4), (HUNT, 7))):
            d.ILCT_TcActor(slot, h, 1, 0, cat)
        d.ILCT_TcActor(8, ALLY, 1, 1, 0)

    def tearDown(self):
        self.d.ILCT_TcUseDoubles(0)
        self.d.ILCT_TcSetAttached(0)
        self.d.ILCT_TcReset()

    def log(self) -> list:
        out = (TcEntry * 64)()
        n = self.d.ILCT_TcLog(out, 64)
        self.d.ILCT_TcClearLog()
        return [(e.fn, e.handle, e.route, e.kind) for e in out[:n]]

    def status(self) -> TcStatus:
        s = TcStatus()
        self.d.ILCT_TcStatus(ctypes.byref(s))
        return s

    def stats(self) -> TcCounters:
        c = TcCounters()
        self.d.ILCT_TcStats(ctypes.byref(c))
        return c

    def request(self, handle, epoch=EPOCH):
        self.d.ILCT_TcSetWanted(handle)
        return self.d.ILCT_TcRunJob(self.ui, handle, epoch)

    def test_a_wanted_foe_gets_one_request_on_the_circle_list(self):
        self.assertEqual(self.request(FOE_A), JOB_REQUESTED)
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2)], 'route 0, the stock foe colour')
        s = self.status()
        self.assertEqual((s.attached, s.applied, s.applied_epoch, s.kind, s.wanted), (1, FOE_A, EPOCH, 2, FOE_A))

    def test_re_asserting_the_same_foe_requests_only_when_the_circle_is_not_ours(self):
        self.request(FOE_A)
        self.log()
        for _ in range(3):
            self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_SHOWN)
        self.assertEqual(self.log(), [], 'the live circle already shows it: no re-point')
        self.d.ILCT_TcStockRequest(FOE_B)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_REQUESTED, 'a stock request took it')
        self.d.ILCT_TcTick(1, EPOCH)
        self.d.ILCT_TcSetWanted(FOE_A)
        self.ui_put(0x10EF0, 0)                  # a stock fade (0x290990) left no current node
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_REQUESTED)
        self.d.ILCT_TcNodeState(3)               # the node shows the foe but fades out (0x2917E0 rule)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_REQUESTED, 'a fading node is not shown')
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_SHOWN, 'the new node shows it')
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2)] * 3)

    def ui_put(self, offset, value):
        ctypes.c_uint64.from_address(self.ui + offset).value = value

    def test_a_stale_handle_is_refused(self):
        self.request(FOE_A)
        self.d.ILCT_TcActor(0, 0, 0, 0, 0)       # the actor entry is gone: 0x3588B0 gives 0
        self.assertEqual(self.request(FOE_A), JOB_REFUSED)
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2), (TC_RETIRE, 0, 0, 0)])

    def test_a_stock_circle_is_never_faded_by_us(self):
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcStockRequest(FOE_B)        # P1's stock target list moved the shared circle
        self.d.ILCT_TcSetWanted(0)
        self.d.ILCT_TcTick(1, EPOCH)
        self.assertEqual(self.log(), [], '0x290990 would fade the stock circle too')
        self.assertEqual(self.status().applied, 0)

    def test_step_wants_nothing_while_p1_is_on_the_stock_menus(self):
        self.d.ILCT_TcForceP1Owned(0)
        self.d.ILCT_TcSetWanted(FOE_A)
        self.d.ILCT_TcStep(1_000)
        self.assertEqual(self.status().wanted, 0)

    def test_a_new_foe_retargets_without_a_fade(self):
        self.request(FOE_A)
        self.request(FOE_B)
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2), (TC_REQUEST, FOE_B, 0, 2)])

    def test_colours_follow_the_stock_category_rule(self):
        for handle, kind in ((NEUTRAL, 0), (MIMIC, 1), (HUNT, 2), (FOE_B, 2)):
            with self.subTest(handle=hex(handle)):
                self.assertEqual(self.request(handle), JOB_REQUESTED)
                self.assertEqual(self.log(), [(TC_REQUEST, handle, 0, kind)])

    def test_a_superseded_job_calls_nothing(self):
        self.d.ILCT_TcSetWanted(FOE_B)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_SUPERSEDED)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, 0, EPOCH), JOB_SUPERSEDED)
        self.d.ILCT_TcSetWanted(FOE_A)
        self.d.ILCT_TcForceLive(0)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_SUPERSEDED, 'TARGETS_CARDS off')
        self.d.ILCT_TcForceLive(1)
        self.d.ILCT_TcSetEnabled(0)
        self.assertEqual(self.d.ILCT_TcRunJob(self.ui, FOE_A, EPOCH), JOB_SUPERSEDED, 'the element is off')
        self.assertEqual(self.log(), [])

    def test_no_ui_manager_calls_nothing(self):
        self.d.ILCT_TcSetWanted(FOE_A)
        self.assertEqual(self.d.ILCT_TcRunJob(0, FOE_A, EPOCH), JOB_NO_UI)
        self.assertEqual(self.log(), [])
        self.assertEqual(self.status().applied, 0)

    def test_untargetable_or_party_is_refused_and_ours_fades(self):
        self.request(FOE_A)
        self.d.ILCT_TcActor(0, FOE_A, 0, 0, 1)
        self.assertEqual(self.request(FOE_A), JOB_REFUSED)
        self.assertEqual(self.request(ALLY), JOB_REFUSED)
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2), (TC_RETIRE, 0, 0, 0)], 'one fade, then nothing')
        c = self.stats()
        self.assertEqual((c.refused, c.retired, c.requested), (2, 1, 1))
        self.assertEqual(self.status().applied, 0)

    def test_a_new_epoch_clears_the_list_before_the_request(self):
        self.request(FOE_A)
        self.assertEqual(self.request(FOE_B, epoch=EPOCH + 1), JOB_REQUESTED)
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2), (TC_CLEAR, 0, 0, 0), (TC_REQUEST, FOE_B, 0, 2)])
        self.assertEqual(self.status().applied_epoch, EPOCH + 1)

    def test_the_tick_keeps_a_wanted_circle(self):
        self.request(FOE_A)
        self.log()
        for _ in range(3):
            self.d.ILCT_TcTick(1, EPOCH)
        self.assertEqual(self.log(), [])
        self.assertEqual(self.status().applied, FOE_A)

    def test_the_tick_fades_ours_once_unwanted(self):
        for unwant in ('none', 'off', 'targets', 'dry'):
            with self.subTest(unwant=unwant):
                self.d.ILCT_TcSetEnabled(1)
                self.d.ILCT_TcForceLive(1)
                self.request(FOE_A)
                self.log()
                live = 1
                if unwant == 'none':
                    self.d.ILCT_TcSetWanted(0)
                elif unwant == 'off':
                    self.d.ILCT_TcSetEnabled(0)
                elif unwant == 'targets':
                    self.d.ILCT_TcForceLive(0)
                else:
                    live = 0
                self.d.ILCT_TcTick(live, EPOCH)
                self.d.ILCT_TcTick(live, EPOCH)
                self.assertEqual(self.log(), [(TC_RETIRE, 0, 0, 0)], 'one fade, the second tick has nothing')
                self.assertEqual(self.status().applied, 0)

    def test_the_tick_clears_after_an_epoch_change(self):
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcTick(1, EPOCH + 1)
        self.d.ILCT_TcTick(1, EPOCH + 1)
        self.assertEqual(self.log(), [(TC_CLEAR, 0, 0, 0)])

    def test_the_tick_never_fades_without_a_ui_manager(self):
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcSetUi(0)        # the host process has no game image: the pointer reads as none
        self.d.ILCT_TcSetWanted(0)
        self.d.ILCT_TcTick(1, EPOCH)
        self.assertEqual(self.log(), [], '0x290990 has no null check')
        self.assertEqual(self.status().applied, 0)

    def test_nothing_applied_or_not_attached_never_calls_the_game(self):
        self.d.ILCT_TcSetWanted(0)
        self.d.ILCT_TcTick(1, EPOCH)
        self.d.ILCT_TcTick(0, EPOCH + 3)
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcSetAttached(0)
        self.d.ILCT_TcSetWanted(0)
        self.d.ILCT_TcTick(0, EPOCH)
        self.assertEqual(self.log(), [])

    def test_stop_unwants_and_the_next_tick_fades(self):
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcStop()
        self.assertEqual(self.status().wanted, 0)
        self.d.ILCT_TcTick(1, EPOCH)
        self.assertEqual(self.log(), [(TC_RETIRE, 0, 0, 0)])

    def test_step_without_a_world_wants_nothing_and_pushes_nothing(self):
        self.d.ILCT_TcSetWanted(FOE_A)
        for now in (1_000, 1_500, 2_000):
            self.d.ILCT_TcStep(now)
        c = self.stats()
        self.assertEqual((c.samples, c.pushed, c.push_refused), (0, 0, 0))
        self.assertEqual(self.status().wanted, 0, 'no session record: nothing is wanted')
        self.d.ILCT_TcSetAttached(0)
        self.d.ILCT_TcSetWanted(FOE_A)
        self.d.ILCT_TcStep(3_000)
        self.assertEqual(self.status().wanted, FOE_A, 'not attached: step returns at once')


class TintIn(ctypes.Structure):
    _fields_ = [('node', u64), ('tinted', u64), ('texture', u64), ('target', u32), ('applied', u32),
                ('variant', u32), ('state', ctypes.c_uint16), ('palette', ctypes.c_uint8), ('reserved', ctypes.c_uint8)]


TINT_NONE, TINT_SEAT, TINT_STOCK, PALETTE_NONE = 0, 1, 2, 0xFF


class TargetCircleTintTest(unittest.TestCase):

    log = TargetCircleJobTest.log
    request = TargetCircleJobTest.request
    ui_put = TargetCircleJobTest.ui_put
    status = TargetCircleJobTest.status

    def setUp(self):
        TargetCircleJobTest.setUp(self)
        d = self.d
        d.ILCT_TcSetTintOk(1)
        self.node = ctypes.create_string_buffer(0xD80)
        self.tex = ctypes.create_string_buffer(0x40)
        struct.pack_into('<Q', self.tex, 0x30, 0xABC000)
        a = ctypes.addressof
        struct.pack_into('<Q', self.node, 0xD00, a(self.tex))
        struct.pack_into('<IIH', self.node, 0xD50, 0, 0, 2)    # variant 0, state 2

    def tearDown(self):
        self.d.ILCT_TcSetTintOk(-1)
        TargetCircleJobTest.tearDown(self)

    def live(self, handle):
        struct.pack_into('<I', self.node, 0xD2C, handle)
        self.ui_put(0x10EF0, ctypes.addressof(self.node))

    def colour(self):
        pal, row = struct.unpack_from('<I', self.node, 0xD7C)[0], struct.unpack_from('<I', self.node, 0xD78)[0]
        return pal, row, struct.unpack_from('<Q', self.node, 0xBD0)[0]

    def test_the_rule(self):
        d = self.d
        def decide(**kw):
            t = TintIn(node=0x5000, tinted=0, texture=0x6000, target=7, applied=7, variant=0, state=2, palette=4)
            for k, v in kw.items():
                setattr(t, k, v)
            return d.ILCT_TcTintDecide(ctypes.byref(t))
        self.assertEqual(decide(), TINT_SEAT)
        self.assertEqual(decide(state=3), TINT_NONE, 'a fading node keeps its colour')
        self.assertEqual(decide(variant=1), TINT_NONE)
        self.assertEqual(decide(texture=0), TINT_NONE)
        self.assertEqual(decide(node=0), TINT_NONE)
        self.assertEqual(decide(palette=PALETTE_NONE), TINT_NONE, 'no seat palette: stock')
        self.assertEqual(decide(target=9, tinted=0x5000), TINT_STOCK, 'a stock retarget took our node')
        self.assertEqual(decide(applied=0, tinted=0x5000), TINT_STOCK)
        self.assertEqual(decide(target=9), TINT_NONE, 'never tinted: left alone')
        self.assertEqual([d.ILCT_TcStockPalette(k) for k in (0, 1, 2, 3, 9)], [4, 0, 1, 0, 0])
        self.assertEqual(d.ILCT_TcTex0(0x1000, 6), 0x1000 + (6 << 38))

    def test_the_seat_palette_and_a_seat_change_on_the_same_foe(self):
        self.request(FOE_A)
        self.live(FOE_A)
        self.d.ILCT_TcSetWant(FOE_A, 4)
        self.d.ILCT_TcTint(self.ui)
        self.assertEqual(self.colour(), (4, 0, 0xABC000 + (4 << 38)), 'palette and TEX0 together')
        self.assertEqual(self.d.ILCT_TcTinted(), ctypes.addressof(self.node))
        self.d.ILCT_TcSetWant(FOE_A, 3)
        self.d.ILCT_TcTint(self.ui)
        self.assertEqual(self.colour()[0], 3, 'another seat on the same foe: recoloured')
        self.assertEqual(self.log(), [(TC_REQUEST, FOE_A, 0, 2)], 'with no new request')

    def test_the_stock_palette_goes_back_when_the_node_is_not_ours(self):
        self.request(FOE_A)
        self.live(FOE_A)
        self.d.ILCT_TcSetWant(FOE_A, 5)
        self.d.ILCT_TcTint(self.ui)
        struct.pack_into('<I', self.node, 0xD2C, FOE_B)        # a stock retarget of the same node
        ctypes.c_uint16.from_address(self.ui + 0x10F72).value = 2
        self.d.ILCT_TcTint(self.ui)
        self.assertEqual(self.colour(), (1, 0, 0xABC000 + (1 << 38)), 'kind 2: the stock red palette')
        self.assertEqual(self.d.ILCT_TcTinted(), 0)

    def test_a_fading_node_and_the_switch_off_are_left_alone(self):
        self.request(FOE_A)
        self.live(FOE_A)
        self.d.ILCT_TcSetWant(FOE_A, 0)
        self.d.ILCT_TcTint(self.ui)
        struct.pack_into('<H', self.node, 0xD54, 4)
        self.d.ILCT_TcSetWant(0, PALETTE_NONE)
        self.d.ILCT_TcTick(1, EPOCH)
        self.assertEqual(self.colour()[0], 0, 'fades out in the seat colour')
        self.d.ILCT_TcSetTintOk(0)
        struct.pack_into('<H', self.node, 0xD54, 2)
        struct.pack_into('<I', self.node, 0xD7C, 9)
        self.d.ILCT_TcTint(self.ui)
        self.assertEqual(self.colour()[0], 9, 'pins off: nothing written')

    def test_the_stale_tick_fades_our_circle_but_never_a_stock_one(self):
        self.request(FOE_A)
        self.log()
        self.d.ILCT_TcStaleTick()
        self.assertEqual(self.log(), [(TC_RETIRE, 0, 0, 0)])
        self.assertEqual(self.status().applied, 0)
        self.request(FOE_A)
        self.d.ILCT_TcStockRequest(FOE_B)
        self.log()
        self.d.ILCT_TcStaleTick()
        self.assertEqual(self.log(), [], 'the last request was P1 stock list: left alone')

    def test_the_stale_tick_gives_the_stock_palette_back(self):
        self.request(FOE_A)
        self.live(FOE_A)
        self.d.ILCT_TcSetWant(FOE_A, 4)
        self.d.ILCT_TcTint(self.ui)
        ctypes.c_uint32.from_address(self.ui + 0x10F6C).value = FOE_B   # a stock request since: not ours to fade
        ctypes.c_uint16.from_address(self.ui + 0x10F72).value = 1
        self.d.ILCT_TcStaleTick()
        self.assertEqual(self.colour()[0], 0, 'kind 1: stock blue')


class McSeat(ctypes.Structure):
    _fields_ = [('cur', u64), ('list', u64), ('retry', ctypes.c_uint8), ('reserved', ctypes.c_uint8 * 7)]


class McEntry(ctypes.Structure):
    _fields_ = [('fn', u32), ('handle', u32), ('head', u64), ('arena', u64)]


class McView(ctypes.Structure):
    _fields_ = [('arena', u64), ('draws', u64), ('hook_calls', u64), ('resets', u64), ('requests', u64),
                ('ready', ctypes.c_uint8), ('nodes', ctypes.c_uint8 * 4), ('circles_off', ctypes.c_uint8),
                ('reserved', ctypes.c_uint8 * 2)]


MC_REQUEST, MC_UPDATE, MC_REAP, MC_RETIRE, MC_DRAW, MC_FORMAT = 1, 2, 3, 4, 5, 6
ARENA = 0x30000000
SENTINELS = {0x10EF0: ('<Q', 0x1111), 0x10F00: ('<Q', 0x2222), 0x10FC0: ('<Q', 0x3333), 0x10F68: ('<I', 0x41)}


class TargetCircleMultiTest(unittest.TestCase):

    def setUp(self):
        TargetCircleJobTest.setUp(self)
        d = self.d
        d.ILCT_McUseDoubles(1)
        d.ILCT_McSetArena(ARENA)
        d.ILCT_McForceReady(1)
        d.ILCT_McForceMask(4)
        d.ILCT_TcSetTintOk(1)
        for off, (fmt, v) in SENTINELS.items():
            struct.pack_into(fmt, self.ui_bytes(), off, v)

    def tearDown(self):
        d = self.d
        d.ILCT_McUseDoubles(0)
        d.ILCT_McForceReady(-1)
        d.ILCT_McForceMask(-1)
        d.ILCT_McSetArena(0)
        d.ILCT_TcSetTintOk(-1)
        TargetCircleJobTest.tearDown(self)

    def test_a_differing_palette_route_leaves_the_stock_colour(self):
        d = self.d
        d.ILCT_TcSetTintOk(0)
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.node(self.seat(0).cur, '<I', 0xD7C), 0, 'nothing written')

    def ui_bytes(self):
        return (ctypes.c_char * 0x11000).from_address(self.ui)

    def calls(self):
        out = (McEntry * 64)()
        n = self.d.ILCT_McLog(out, 64)
        return [(e.fn, e.handle, e.head, e.arena) for e in out[:min(n, 64)]]

    def seat(self, k) -> McSeat:
        v = McSeat()
        self.d.ILCT_McSeat(k, ctypes.byref(v))
        return v

    def view(self) -> McView:
        v = McView()
        self.d.ILCT_McStatus(ctypes.byref(v))
        return v

    def ui_fields(self):
        b = self.ui_bytes()
        return {off: struct.unpack_from(fmt, b, off)[0] for off, (fmt, _) in SENTINELS.items()}

    @staticmethod
    def node(addr, fmt, off):
        return struct.unpack_from(fmt, (ctypes.c_char * 0xE00).from_address(addr), off)[0]

    @staticmethod
    def set_node(addr, fmt, off, v):
        struct.pack_into(fmt, (ctypes.c_char * 0xE00).from_address(addr), off, v)

    def test_the_4_gib_check(self):
        low = self.d.ILCT_McArenaLow
        self.assertEqual(low(0x30000000, 0x10000), 1)
        self.assertEqual(low(0xFFFE0000, 0x10000), 1)
        self.assertEqual(low(0xFFFF0000, 0x10000), 0, 'its end would need a 33rd bit')
        self.assertEqual(low(0x100000000, 0x10000), 0)
        self.assertEqual(low(0, 0x10000), 0)

    def test_two_seats_get_two_lists_and_every_ui_field_is_put_back(self):
        d = self.d
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McWant(1, FOE_B, 3)
        d.ILCT_McTick(EPOCH)
        calls = self.calls()
        self.assertEqual(calls[0], (MC_FORMAT, 0x8000, 0, ARENA), 'the first tick formats our arena')
        reqs = [c for c in calls if c[0] == MC_REQUEST]
        self.assertEqual([(c[1], c[2], c[3]) for c in reqs], [(FOE_A, 0, ARENA), (FOE_B, 0, ARENA)],
                         'each call sees the seat list and our arena')
        self.assertTrue(all(c[3] == ARENA for c in calls if c[0] == MC_REAP), 'the reap frees from our arena')
        self.assertEqual(self.ui_fields(), {k: v for k, (_, v) in SENTINELS.items()}, 'all four restored')
        s0, s1 = self.seat(0), self.seat(1)
        self.assertNotEqual(s0.list, 0)
        self.assertNotEqual(s0.list, s1.list)
        self.assertEqual((s0.cur, s1.cur), (s0.list, s1.list))
        self.assertEqual(self.node(s0.cur, '<I', 0xD2C), FOE_A)
        clut = d.ILCT_McTexClut()
        self.assertEqual((self.node(s0.cur, '<I', 0xD7C), self.node(s0.cur, '<Q', 0xBD0)), (4, clut + (4 << 38)))
        self.assertEqual(self.node(s1.cur, '<I', 0xD7C), 3)
        self.assertEqual(list(self.view().nodes), [1, 1, 0, 0])
        d.ILCT_McTick(EPOCH)
        self.assertEqual([c for c in self.calls() if c[0] == MC_REQUEST], [], 'live on the same foe: no request')

    def test_a_new_foe_retargets_and_an_unwanted_seat_fades_and_is_reaped(self):
        d = self.d
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        node = self.seat(0).cur
        d.ILCT_McWant(0, FOE_B, 4)
        d.ILCT_McTick(EPOCH)
        self.assertEqual((self.seat(0).cur, self.node(node, '<I', 0xD2C)), (node, FOE_B), 'retargeted in place')
        self.calls()
        d.ILCT_McWant(0, 0, 0xFF)
        d.ILCT_McTick(EPOCH)
        self.assertIn(MC_RETIRE, [c[0] for c in self.calls()])
        self.assertEqual(self.seat(0).cur, 0)
        self.assertEqual(self.seat(0).list, node, 'still on the list while it fades')
        self.set_node(node, '<H', 0xD54, 5)
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.seat(0).list, 0, 'reaped')

    def test_a_reaped_cur_is_dropped_never_retargeted(self):
        d = self.d
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        node = self.seat(0).cur
        self.set_node(node, '<H', 0xD54, 5)        # the target died: the node dies with it
        d.ILCT_McSetRetry(1)                        # and the new request is deferred this tick
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.seat(0).cur, 0, 'freed (its state zeroed): dropped')
        self.assertEqual(self.node(node, '<H', 0xD54), 0)
        self.calls()
        d.ILCT_McSetRetry(0)
        d.ILCT_McTick(EPOCH)
        reqs = [c for c in self.calls() if c[0] == MC_REQUEST]
        self.assertEqual(len(reqs), 1)
        self.assertNotEqual(self.seat(0).cur, node, 'a new node, the freed one untouched')

    def test_a_deferred_request_is_retried_and_the_request_bits_restored(self):
        d = self.d
        d.ILCT_McSetRetry(1)
        d.ILCT_McWant(2, FOE_A, 5)
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.seat(2).retry, 1)
        self.assertEqual(self.ui_fields()[0x10F68], 0x41, 'the stock request bits put back')
        d.ILCT_McSetRetry(0)
        d.ILCT_McTick(EPOCH)
        self.assertEqual((self.seat(2).retry, self.node(self.seat(2).cur, '<I', 0xD2C)), (0, FOE_A))

    def test_untargetable_or_party_handles_and_a_closed_tick_gate_request_nothing(self):
        d = self.d
        d.ILCT_McWant(0, ALLY, 4)
        d.ILCT_McWant(1, 0x12345, 4)
        d.ILCT_McTick(EPOCH)
        self.assertEqual([c for c in self.calls() if c[0] == MC_REQUEST], [])
        d.ILCT_McForceMask(0)
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        self.assertEqual([c for c in self.calls() if c[0] != MC_FORMAT], [], '[0x1E0C464] bit 2 clear: nothing')

    def test_lists_built_before_the_texture_entry_existed_are_reset_once_it_does(self):
        d = self.d
        struct.pack_into('<Q', self.ui_bytes(), 0x10F50, 0)
        d.ILCT_McSetNoTex(1)
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        self.assertNotEqual(self.seat(0).list, 0)
        self.assertEqual(self.view().resets, 1)
        self.calls()
        struct.pack_into('<Q', self.ui_bytes(), 0x10F50, d.ILCT_McTexEntry())
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.calls()[0], (MC_FORMAT, 0x8000, 0, ARENA), 'reset on the 0 -> entry change')
        self.assertEqual(self.view().resets, 2)
        d.ILCT_McTick(EPOCH)
        self.assertEqual(self.view().resets, 2, 'once')

    def test_an_epoch_change_is_a_hard_reset(self):
        d = self.d
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McTick(EPOCH)
        self.calls()
        d.ILCT_McWant(0, 0, 0xFF)
        d.ILCT_McTick(EPOCH + 1)
        self.assertEqual(self.calls()[0], (MC_FORMAT, 0x8000, 0, ARENA))
        self.assertEqual((self.seat(0).cur, self.seat(0).list), (0, 0))
        self.assertEqual(self.view().resets, 2)

    def test_the_draw_hook_draws_nothing_for_another_epoch_or_texture(self):
        d = self.d
        d.ILCT_McWant(0, FOE_A, 4)
        d.ILCT_McWant(3, FOE_B, 5)
        d.ILCT_McTick(EPOCH)
        self.calls()
        d.ILCT_McDraw(EPOCH + 1)
        self.assertEqual(self.calls(), [], 'another epoch: nothing drawn')
        struct.pack_into('<Q', self.ui_bytes(), 0x10F50, 0x9999)
        d.ILCT_McDraw(EPOCH)
        self.assertEqual(self.calls(), [], 'another texture entry: nothing drawn')
        self.assertEqual(self.view().hook_calls, 2)

@unittest.skipUnless(GAME, 'requires IVALICE_LEGACY_GAME (the image twin)')
class TargetCircleTwinTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.twin = pe.Twin.get()
        cls.d = tc_dll()

    def setUp(self):
        self.twin.reset()

    def tearDown(self):
        self.twin.reset()

    def test_the_pins_match_the_game(self):
        self.assertEqual(self.d.ILCT_TcPinned(TWIN_BASE), 1)

    def test_one_changed_byte_in_any_function_turns_it_off(self):
        for name, va in TC_FNS.items():
            for offset in (0, 3):
                with self.subTest(fn=name, offset=offset):
                    self.twin.reset()
                    byte = ctypes.string_at(va + offset, 1)
                    self.twin.poke(va + offset, bytes([byte[0] ^ 0xFF]))
                    self.assertEqual(self.d.ILCT_TcPinned(TWIN_BASE), 0)
        self.twin.reset()
        self.assertEqual(self.d.ILCT_TcPinned(TWIN_BASE), 1)

    def test_the_palette_pins_match_and_any_change_turns_the_tint_off(self):
        self.assertEqual(self.d.ILCT_TcTintPinned(TWIN_BASE), 1)
        for va in (0x28DA09, 0x271691, 0x916010):
            with self.subTest(va=hex(va)):
                self.twin.reset()
                byte = ctypes.string_at(va + 1, 1)
                self.twin.poke(va + 1, bytes([byte[0] ^ 0xFF]))
                self.assertEqual(self.d.ILCT_TcTintPinned(TWIN_BASE), 0)
        self.twin.reset()

    def test_the_request_writes_the_fields_the_ui_tick_reads(self):
        body = ctypes.string_at(0x29038D, 0x3C)
        for disp in (0x10F6C, 0x10F70, 0x10F72, 0x10F68):
            self.assertIn(struct.pack('<I', disp), body, hex(disp))
        self.assertEqual(ctypes.string_at(0x2903C8, 1), b'\xc3')
        retire = ctypes.string_at(0x290990, 0x53)
        self.assertIn(struct.pack('<I', 0x10EF0), retire, 'the retire forgets the live node')


if __name__ == '__main__':
    unittest.main()
