from __future__ import annotations

import ctypes
import json
import struct
import unittest
from pathlib import Path

from coop_native_support import native_test
from test_coop_input_service import fresh_test_dll

u8, u32, u64, i32 = ctypes.c_uint8, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int32
P = ctypes.POINTER
ROOT = Path(__file__).resolve().parents[1]
COOP_SRC = ROOT / 'native' / 'coop' / 'src'
LEGACY_SITES = ROOT / 'native' / 'coop' / 'tools' / 'sites_legacy.json'
PINNED = 0x120000
OFF, GAME = 0, 1
PIN_IDS = ['AA-01@', 'AA-01', 'AA-V1', 'AA-V1b', 'AA-V2', 'AA-V2b', 'AA-V5', 'AA-V6', 'AA-V7', 'AA-V7b']


def S(name, fields):
    return type(name, (ctypes.Structure,), {'_fields_': fields})


Gates = S('AaGates', [('pp', u64), ('cc', u8), ('blur', u8), ('aa', u8), ('aa_ready', u8), ('cc_at_end', u8),
                      ('smaa', u8), ('cc_object', u8), ('screen', u8), ('msaa', u32), ('post_aa', u32), ('read', u32),
                      ('list_mask', u32), ('list_read', u32)])
Counters = S('AaCounters', [(n, u64) for n in ('enqueued', 'refused_pins', 'refused_gates', 'opens')])
Status = S('AaStatus', [('choice', u8), ('pins', u8), ('pad', u8 * 2), ('pin_row', i32), ('last', Gates)])
SIG = {
    'ILCT_AaSizes': ([P(u32), u32], u32), 'ILCT_AaReset': ([], None), 'ILCT_AaBase': ([u64], None),
    'ILCT_AaForce': ([i32, i32], None), 'ILCT_AaConfigure': ([u32], u32), 'ILCT_AaAfter': ([], u32),
    'ILCT_AaMenuClosed': ([], None), 'ILCT_AaStep': ([u64], None), 'ILCT_AaGates': ([P(Gates)], None),
    'ILCT_AaAllow': ([P(Gates)], u32), 'ILCT_AaStats': ([P(Counters)], None), 'ILCT_AaStatus': ([P(Status)], None),
}

# The gates' VAs (menu_aa.h facts) and the field state the pass needs.
PP_GLOBAL, SCREEN_FLAG, SETTINGS_GLOBAL, ORDERED_LIST = 0x1F7F5F0, 0x1DFE0C4, 0x1F82D20, 0x1F7F5E0
PP_OFFSETS = {'cc': 0x180, 'blur': 0x19A, 'aa': 0x3E8, 'aa_ready': 0x3E9, 'cc_at_end': 0x4A0, 'smaa': 0x4A3}
FIELD = {'cc': 1, 'blur': 0, 'aa': 1, 'aa_ready': 1, 'cc_at_end': 0, 'smaa': 1}


class Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = fresh_test_dll()
        for name, (args, res) in SIG.items():
            fn = getattr(cls.d, name)
            fn.argtypes, fn.restype = args, res

    def setUp(self):
        self.d.ILCT_AaReset()

    def tearDown(self):
        self.d.ILCT_AaReset()
        self.d.ILCT_AaBase(PINNED)

    def stats(self):
        s = Counters()
        self.d.ILCT_AaStats(ctypes.byref(s))
        return s

    def status(self):
        s = Status()
        self.d.ILCT_AaStatus(ctypes.byref(s))
        return s


# A fake image holding the three gate globals, a post-effect manager and a settings object.
class FakeGates:
    def __init__(self, test, **pp):
        self.lo = SCREEN_FLAG & ~0xFFF   # page-aligned like the image, so the u64 globals stay 8-aligned
        self.image = (ctypes.c_uint64 * ((SETTINGS_GLOBAL + 16 - self.lo) // 8 + 1))()
        self.base = ctypes.addressof(self.image) - (self.lo - PINNED)
        self.pp = ctypes.create_string_buffer(0x500)
        self.settings = ctypes.create_string_buffer(0x40)
        self.put(PP_GLOBAL, '<Q', ctypes.addressof(self.pp))
        self.put(SETTINGS_GLOBAL, '<Q', ctypes.addressof(self.settings))
        self.put(SCREEN_FLAG, '<B', 1)
        self.list = ctypes.create_string_buffer(0x40)
        struct.pack_into('<I', self.list, 0x20, 0x13)
        self.put(ORDERED_LIST, '<Q', ctypes.addressof(self.list))
        struct.pack_into('<II', self.settings, 0x20, 3, 1)   # MSAA8X, SMAA_1x
        values = dict(FIELD, **pp)
        for k, off in PP_OFFSETS.items():
            struct.pack_into('<B', self.pp, off, values[k])
        struct.pack_into('<Q', self.pp, 0x2F8, 0 if values.get('no_cc_object') else 0x1234)
        test.d.ILCT_AaBase(self.base)

    def put(self, va, fmt, value):
        struct.pack_into(fmt, self.image, va - self.lo, value)


@native_test
class GateTest(Base):
    def test_layouts(self):
        sizes = (u32 * 3)()
        n = self.d.ILCT_AaSizes(sizes, 3)
        self.assertEqual(tuple(sizes[:n]), (ctypes.sizeof(Gates), ctypes.sizeof(Counters), ctypes.sizeof(Status)))

    def test_the_gates_are_read_from_the_globals(self):
        fake = FakeGates(self)
        g = Gates()
        self.d.ILCT_AaGates(ctypes.byref(g))
        self.assertEqual((g.read, g.pp, g.cc, g.blur, g.aa, g.aa_ready, g.cc_at_end, g.smaa, g.cc_object, g.screen,
                          g.msaa, g.post_aa, g.list_read, g.list_mask),
                         (1, ctypes.addressof(fake.pp), 1, 0, 1, 1, 0, 1, 1, 1, 3, 1, 1, 0x13))
        self.assertEqual(self.d.ILCT_AaAllow(ctypes.byref(g)), 1, "the field's own state")

    def test_no_manager_reads_nothing(self):
        fake = FakeGates(self)
        fake.put(PP_GLOBAL, '<Q', 0)
        g = Gates()
        self.d.ILCT_AaGates(ctypes.byref(g))
        self.assertEqual((g.read, self.d.ILCT_AaAllow(ctypes.byref(g))), (0, 0))

    def test_the_pass_is_refused_where_it_would_copy_stale_edges_or_grade_the_ui(self):
        cases = {'colour correction off: pp +0x290 would be copied unwritten': {'cc': 0},
                 'colour correction at frame end: it would grade the UI': {'cc_at_end': 1},
                 'no colour correction shader': {'no_cc_object': True}}
        for what, pp in cases.items():
            with self.subTest(what):
                self.fake = FakeGates(self, **pp)
                g = Gates()
                self.d.ILCT_AaGates(ctypes.byref(g))
                self.assertEqual(self.d.ILCT_AaAllow(ctypes.byref(g)), 0)
        for what, pp in {'FXAA instead of SMAA': {'smaa': 0}, 'no FXAA object (only colour correction runs)':
                         {'aa_ready': 0}}.items():
            with self.subTest(what):
                self.fake = FakeGates(self, **pp)
                g = Gates()
                self.d.ILCT_AaGates(ctypes.byref(g))
                self.assertEqual(self.d.ILCT_AaAllow(ctypes.byref(g)), 1, 'safe either way: the pass may run')


@native_test
class EnqueueTest(Base):
    def test_the_option_values(self):
        d = self.d
        self.assertEqual(d.ILCT_AaConfigure(0xFFFF), GAME, 'the native default is Game')
        self.assertEqual(d.ILCT_AaConfigure(OFF), OFF)
        self.assertEqual(d.ILCT_AaConfigure(GAME), GAME)
        self.assertEqual(d.ILCT_AaConfigure(7), OFF, 'anything else is off')

    def test_game_with_stock_pins_and_field_gates_enqueues_every_frame(self):
        d = self.d
        self.fake = FakeGates(self)
        d.ILCT_AaForce(1, -1)
        self.assertEqual([d.ILCT_AaAfter() for _ in range(3)], [1, 2, 3])
        s = self.stats()
        self.assertEqual((s.enqueued, s.refused_pins, s.refused_gates, s.opens), (3, 0, 0, 1))

    def test_off_never_enqueues_but_still_logs_the_gates(self):
        d = self.d
        self.fake = FakeGates(self)
        d.ILCT_AaForce(1, -1)
        d.ILCT_AaConfigure(OFF)
        self.assertEqual(d.ILCT_AaAfter(), 0)
        s = self.stats()
        self.assertEqual((s.enqueued, s.opens), (0, 1))
        self.assertEqual(self.status().last.read, 1)

    def test_a_pin_not_stock_or_not_checked_yet_means_no_call(self):
        d = self.d
        self.fake = FakeGates(self)
        self.assertEqual(d.ILCT_AaAfter(), 0, 'pins unknown before the first co-op beat')
        d.ILCT_AaForce(0, -1)
        self.assertEqual(d.ILCT_AaAfter(), 0)
        self.assertEqual(self.stats().refused_pins, 2)

    def test_refusing_gates_mean_no_call(self):
        d = self.d
        self.fake = FakeGates(self, cc=0)
        d.ILCT_AaForce(1, -1)
        self.assertEqual(d.ILCT_AaAfter(), 0)
        self.assertEqual(self.stats().refused_gates, 1)

    def test_the_gates_are_logged_once_per_open(self):
        d = self.d
        self.fake = FakeGates(self)
        d.ILCT_AaForce(1, -1)
        for _ in range(5):
            d.ILCT_AaAfter()
        self.assertEqual(self.stats().opens, 1)
        d.ILCT_AaStep(0)
        d.ILCT_AaMenuClosed()
        d.ILCT_AaAfter()
        self.assertEqual(self.stats().opens, 2)
        d.ILCT_AaStep(1)


@native_test
class PinTest(Base):
    def rows(self):
        doc = json.loads(LEGACY_SITES.read_text(encoding='utf-8'))
        return {s['id']: s for s in doc['sites'] if s['id'] in PIN_IDS}

    def test_the_rows_name_the_enqueue_and_the_gates(self):
        rows = self.rows()
        self.assertEqual(sorted(rows), sorted(PIN_IDS))
        pre = bytes(int(v, 16) for v in rows['AA-01@']['expected'].split())
        self.assertEqual(pre[0x16], 0xE8)
        rel = struct.unpack_from('<i', pre, 0x17)[0]
        self.assertEqual(0x28EAF5 + 0x16 + 5 + rel, 0x17FD70, 'the precedent calls the same enqueue')
        self.assertTrue(all(r['length'] <= 128 for r in rows.values()), "the patch engine's check buffer")
        self.assertEqual(int(rows['AA-V1b']['va'], 16), int(rows['AA-V1']['va'], 16) + 128)
        self.assertEqual(int(rows['AA-V2b']['va'], 16), int(rows['AA-V2']['va'], 16) + 128)

    def test_stock_bytes_pass_and_one_changed_byte_turns_the_pass_off(self):
        d = self.d
        rows = self.rows()
        lo = min(int(r['va'], 16) for r in rows.values())
        hi = max(int(r['va'], 16) + r['length'] for r in rows.values())
        image = ctypes.create_string_buffer(hi - lo)
        for r in rows.values():
            data = bytes(int(v, 16) for v in r['expected'].split())
            image[int(r['va'], 16) - lo:int(r['va'], 16) - lo + len(data)] = data
        d.ILCT_AaBase(ctypes.addressof(image) - (lo - PINNED))
        d.ILCT_AaStep(0)
        self.assertEqual((self.status().pins, self.status().pin_row), (1, -1))
        at = 0x17FD70 - lo + 4   # inside AA-01, the enqueue's own bytes
        image[at] = bytes([image.raw[at] ^ 0xFF])
        d.ILCT_AaStep(10000)
        self.assertEqual(self.status().pins, 2)
        self.assertGreaterEqual(self.status().pin_row, 0)


@native_test
class OrderTest(unittest.TestCase):
    def test_the_enqueue_follows_the_copies_and_precedes_the_stock_tail(self):
        stage = (COOP_SRC / 'overlay' / 'diorama_stage.cpp').read_text(encoding='utf-8')
        after = stage[stage.index('void ri01_after('):stage.index('bool on_main_menu()')]
        self.assertLess(after.index('g.batch_end();'), after.index('menu_aa::after_copies();'))
        self.assertEqual(after[after.index('menu_aa::after_copies();'):].count('g.'), 0,
                         'no game call after it in the after-part: the stock tail (0x17F370, 0x1FBD80 and the UI) is next')
        ri02 = stage[stage.index('int32_t ri02('):stage.index('int32_t ri03(')]
        self.assertIn('menu_aa::menu_closed();', ri02[ri02.index('if (!fullmenu) {'):])
        overlay = (COOP_SRC / 'overlay' / 'overlay.cpp').read_text(encoding='utf-8')
        for call in ('menu_aa::attach(image_base);', 'menu_aa::configure_from_settings(s);', 'menu_aa::step(now_ms);'):
            self.assertIn(call, overlay)


if __name__ == '__main__':
    unittest.main()
