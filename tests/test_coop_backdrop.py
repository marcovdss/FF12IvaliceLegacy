from __future__ import annotations

import ctypes
import json
import re
import struct
import unittest
from pathlib import Path

import test_coop_overlay as tov
from coop_native_support import native_test
from test_coop_input_service import fresh_test_dll

u8, u32, u64, i32, f32 = ctypes.c_uint8, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_int32, ctypes.c_float
P = ctypes.POINTER
S = tov.S
COOP_SRC = Path(__file__).resolve().parents[1] / 'native' / 'coop' / 'src'

Counters = S('BdCounters', [(n, u64) for n in ('acquired', 'acquire_failed', 'released', 'forced', 'rendered',
                                               'render_failed', 'wait_resource', 'wait_overlay', 'creates',
                                               'create_failed', 'composited', 'pin_off', 'stale', 'leaked',
                                               'scene_waits', 'scenes', 'area_drops', 'prebuilds',
                                               'prebuild_refused', 'opens_ready', 'opens_late', 'fades', 'composes', 'zone_loads')])
Status = S('BdStatus', [('choice', u8), ('pins', u8), ('state', u8), ('ready', u8), ('why', u32), ('width', u32),
                        ('height', u32), ('format', u32), ('gpu', i32), ('pool_w', u32), ('pool_h', u32),
                        ('pool_buffers', u32), ('pool_flags', u32), ('pool_created', u32), ('pool_resource', u32),
                        ('create_code', u32), ('pin_row', i32), ('kind', u32), ('scene', i32), ('oval_gen', u32),
                        ('oval_drawn', u32), ('ovals', u32), ('reserved', u32)])
SIG = {
    'ILCT_BdSizes': ([P(u32), u32], u32), 'ILCT_BdReset': ([], None), 'ILCT_BdWorld': ([u64, u64, u64], None),
    'ILCT_BdChoice': ([u32], None), 'ILCT_BdSize': ([u32, u32], None), 'ILCT_BdForcePins': ([i32], None), 'ILCT_BdRenderResult': ([i32], None),
    'ILCT_BdLive': ([], None), 'ILCT_BdPage': ([], None), 'ILCT_BdOff': ([], None), 'ILCT_BdComposite': ([u64], i32),
    'ILCT_BdTick': ([], None), 'ILCT_BdFrame': ([u64], i32),
    'ILCT_BdCalls': ([P(u32), P(u64), P(u64), P(u64), u32], u32), 'ILCT_BdStats': ([P(Counters)], None),
    'ILCT_BdStatus': ([P(Status)], None), 'ILCT_BdStep': ([u64], None), 'ILCT_BdFrames': ([], u32),
    'ILCT_BdCreateStub': ([u32, u64], None), 'ILCT_BdBase': ([u64], None),
}
C_ACQUIRE, C_RELEASE, C_COPY, C_SCENE, C_RENDERER, C_CREATE = 1, 2, 3, 4, 5, 6
NONE, LIVE, RELEASING = 0, 1, 2
RW_BUFFERS, RW_DRAW, RW_WAITED, RW_NO_RESOURCE, RW_CREATE = 2, 7, 8, 9, 10
WAIT_FRAMES_MAX = 300
RESOURCE = 0xD3D11000
REPO = Path(__file__).resolve().parents[1]
SITES_LEGACY = REPO / 'native' / 'coop' / 'tools' / 'sites_legacy.json'
SITES_INC = COOP_SRC / 'patch' / 'sites.inc'
BD_PINS = ('BD-01', 'BD-02', 'BD-03', 'BD-04', 'BD-06', 'BD-08', 'BD-09', 'BD-V1', 'BD-V2', 'BD-V4', 'BD-V5', 'BD-V7')
CTX, RENDERER, SCENE = 0xC0DE0, 0x5E5E0, 0x7A7A0
RELEASE_FRAMES, RELEASE_TICKS_MAX = 2, 120
ONE = struct.unpack('<I', struct.pack('<f', 1.0))[0]


@native_test
class BackdropTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = fresh_test_dll()
        for name, (args, res) in SIG.items():
            fn = getattr(cls.d, name)
            fn.argtypes, fn.restype = args, res

    def setUp(self):
        d = self.d
        d.ILCT_BdReset()
        self.tex = ctypes.create_string_buffer(0x100)
        self.handle = ctypes.create_string_buffer(0x10)
        struct.pack_into('<QB', self.handle, 0, ctypes.addressof(self.tex), 0)
        self.pool_texture(self.tex, RESOURCE)
        d.ILCT_BdWorld(ctypes.addressof(self.handle), RENDERER, SCENE)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(1)
        d.ILCT_BdRenderResult(1)

    @staticmethod
    def pool_texture(tex, resource):
        struct.pack_into('<II', tex, 0x28, 1920, 1080)
        struct.pack_into('<I', tex, 0x30, 1)
        struct.pack_into('<I', tex, 0x18, 0x100)
        struct.pack_into('<Q', tex, 0x38, resource)

    def tearDown(self):
        self.d.ILCT_BdReset()

    def calls(self):
        ids, a, b, c = (u32 * 64)(), (u64 * 64)(), (u64 * 64)(), (u64 * 64)()
        n = self.d.ILCT_BdCalls(ids, a, b, c, 64)
        return [(ids[k], a[k], b[k], c[k]) for k in range(n)]

    def stats(self):
        s = Counters()
        self.d.ILCT_BdStats(ctypes.byref(s))
        return s

    def status(self):
        s = Status()
        self.d.ILCT_BdStatus(ctypes.byref(s))
        return s

    def live_and_drawn(self):
        d = self.d
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [(C_ACQUIRE, ONE, ONE, 0)], 'the render size, scale 1')
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1, 'the render thread draws the card')
        self.assertEqual(self.status().ready, 1)

    def test_layouts(self):
        sizes = (u32 * 2)()
        n = self.d.ILCT_BdSizes(sizes, 2)
        self.assertEqual(tuple(sizes[:n]), (ctypes.sizeof(Counters), ctypes.sizeof(Status)))

    def test_black_takes_nothing(self):
        d = self.d
        d.ILCT_BdChoice(0)
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 0)
        self.assertEqual(self.calls(), [], 'the option at Black: no handle, no copy')
        d.ILCT_BdChoice(1)
        d.ILCT_BdForcePins(0)
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [], 'a pin row not stock: black')

    def test_the_copy_waits_for_the_card_then_goes_over_the_black(self):
        d = self.d
        d.ILCT_BdLive()
        self.calls()
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'no card yet: black, as before')
        self.assertEqual(self.calls(), [])
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 0, 'drawn once per handle')
        self.assertEqual(d.ILCT_BdComposite(CTX), 1)
        self.assertEqual(self.calls(), [(C_RENDERER, 0, 0, 0), (C_SCENE, RENDERER, 0, 0),
                                        (C_COPY, CTX, ctypes.addressof(self.tex), SCENE), (C_COPY, 4, 0, 0)],
                         'CopyBufferObj(ctx, [handle], the scene colour 0x186910(renderer, 0), mode 4, flag 0)')
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [], 'one handle per open')
        s = self.stats()
        self.assertEqual((s.acquired, s.rendered, s.composited), (1, 1, 1))

    def test_a_sub_page_releases_the_handle(self):
        d = self.d
        self.live_and_drawn()
        d.ILCT_BdPage()
        self.assertEqual(self.status().state, RELEASING, 'a sub-screen may rebuild the render targets')
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)

    def test_a_rebuilt_or_resized_texture_is_never_copied(self):
        d = self.d
        other = ctypes.create_string_buffer(0x100)
        self.pool_texture(other, RESOURCE)
        self.live_and_drawn()
        struct.pack_into('<Q', self.handle, 0, ctypes.addressof(other))
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'not the texture the card went into')
        self.assertEqual((self.status().state, self.stats().stale, self.stats().leaked), (NONE, 1, 1),
                         'dropped, never given back: the pool owns that handle now')
        for _ in range(RELEASE_TICKS_MAX + 5):
            d.ILCT_BdTick()
        self.assertEqual([c[0] for c in self.calls()], [], 'nothing copied, no 0x182CA0')
        d.ILCT_BdReset()
        d.ILCT_BdWorld(ctypes.addressof(self.handle), RENDERER, SCENE)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(1)
        d.ILCT_BdRenderResult(1)
        struct.pack_into('<Q', self.handle, 0, ctypes.addressof(self.tex))
        self.live_and_drawn()
        d.ILCT_BdSize(2560, 1440)
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'the render size changed')
        self.assertEqual((self.status().state, self.stats().stale), (RELEASING, 1))
        self.assertNotIn(C_COPY, [c[0] for c in self.calls()])

    def test_a_release_waits_two_render_frames(self):
        d = self.d
        self.live_and_drawn()
        d.ILCT_BdOff()
        self.assertEqual(self.status().state, RELEASING)
        self.assertEqual(d.ILCT_BdComposite(CTX), 0, 'the copy stops in the same frame')
        d.ILCT_BdTick()
        d.ILCT_BdTick()
        self.assertEqual(self.calls(), [], 'the render thread has not finished a frame since')
        d.ILCT_BdFrame(RENDERER)
        d.ILCT_BdTick()
        self.assertEqual(self.calls(), [])
        d.ILCT_BdFrame(RENDERER)
        d.ILCT_BdTick()
        self.assertEqual(self.calls(), [(C_RELEASE, ctypes.addressof(self.handle), 0, 0)])
        self.assertEqual((self.status().state, self.stats().released, self.stats().forced), (NONE, 1, 0))
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [(C_ACQUIRE, ONE, ONE, 0)], 'the next open takes a handle again')
        self.assertEqual(self.status().ready, 0, 'a new handle needs its own card')

    def test_without_render_frames_the_release_is_forced_later(self):
        d = self.d
        self.live_and_drawn()
        d.ILCT_BdOff()
        for _ in range(RELEASE_TICKS_MAX - 1):
            d.ILCT_BdTick()
        self.assertEqual(self.calls(), [])
        d.ILCT_BdTick()
        self.assertEqual(self.calls(), [(C_RELEASE, ctypes.addressof(self.handle), 0, 0)])
        self.assertEqual(self.stats().forced, 1)

    def test_a_refused_texture_stays_black(self):
        d = self.d
        d.ILCT_BdRenderResult(0)
        d.ILCT_BdLive()
        self.calls()
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 0, 'not tried again for this handle')
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)
        self.assertEqual(self.calls(), [])
        st = self.status()
        self.assertEqual((st.ready, st.why, self.stats().render_failed), (0, RW_DRAW, 1))

    def test_an_unusable_handle_is_given_back_at_once(self):
        d = self.d
        struct.pack_into('<B', self.handle, 8, 1)
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [(C_ACQUIRE, ONE, ONE, 0), (C_RELEASE, ctypes.addressof(self.handle), 0, 0)])
        self.assertEqual((self.status().state, self.stats().acquire_failed), (NONE, 1))
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [], 'not tried every frame')
        for _ in range(RELEASE_TICKS_MAX):
            d.ILCT_BdTick()
        struct.pack_into('<B', self.handle, 8, 0)
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [(C_ACQUIRE, ONE, ONE, 0)])
        d.ILCT_BdWorld(0, RENDERER, SCENE)
        d.ILCT_BdReset()
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(1)
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [(C_ACQUIRE, ONE, ONE, 0)], 'no handle at all: nothing to give back')

    def test_switching_to_black_releases(self):
        d = self.d
        self.live_and_drawn()
        d.ILCT_BdChoice(0)
        d.ILCT_BdLive()
        self.assertEqual(self.status().state, RELEASING)
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)

    def test_a_texture_without_its_resource_gets_the_engine_create_once_per_handle(self):
        d = self.d
        struct.pack_into('<Q', self.tex, 0x38, 0)   # the pool's texture, never bound as a target by the engine
        d.ILCT_BdCreateStub(0, RESOURCE)
        d.ILCT_BdLive()
        self.calls()
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(self.calls(), [(C_CREATE, ctypes.addressof(self.tex), 0, 0)], '0x61E200(texture), once')
        st, s = self.status(), self.stats()
        self.assertEqual((st.ready, st.why, st.gpu), (1, 0, 0), 'the resource appeared and the card went in')
        self.assertEqual((s.wait_resource, s.creates, s.create_failed, s.rendered), (1, 1, 0, 1))
        self.assertEqual((st.pool_w, st.pool_h, st.pool_buffers, st.pool_flags, st.pool_created, st.pool_resource,
                          st.create_code), (1920, 1080, 1, 0x100, 1, 1, 0), 'the texture as the check read it')
        self.assertEqual(struct.unpack_from('<I', self.tex, 0xBC)[0], 1, 'a made resource keeps +0xBC')
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 0)
        self.assertEqual(d.ILCT_BdComposite(CTX), 1, 'the card is copied over the black')
        self.assertIn(C_COPY, [c[0] for c in self.calls()])
        d.ILCT_BdOff()
        for _ in range(RELEASE_FRAMES):
            d.ILCT_BdFrame(RENDERER)
            d.ILCT_BdTick()
        d.ILCT_BdLive()
        self.assertEqual([c[0] for c in self.calls()], [C_RELEASE, C_ACQUIRE])
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(self.calls(), [], 'the texture came back with its resource: no create')
        self.assertEqual((self.stats().creates, self.status().ready), (1, 1))

    def test_a_failed_or_empty_create_refuses_the_handle_at_once(self):
        d = self.d
        struct.pack_into('<Q', self.tex, 0x38, 0)
        d.ILCT_BdCreateStub(0x17, 0)
        d.ILCT_BdLive()
        self.calls()
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 0, 'no wait, no second create')
        self.assertEqual([c[0] for c in self.calls()], [C_CREATE])
        st, s = self.status(), self.stats()
        self.assertEqual((st.ready, st.why, st.create_code, st.pool_resource), (0, RW_CREATE, 0x17, 0))
        self.assertEqual((s.creates, s.create_failed, s.render_failed, s.wait_overlay), (1, 1, 1, 0))
        self.assertEqual(struct.unpack_from('<I', self.tex, 0xBC)[0], 0,
                         '+0xBC set back: the engine may still create it on its own bind')
        self.assertEqual(d.ILCT_BdComposite(CTX), 0)
        self.assertNotIn(C_COPY, [c[0] for c in self.calls()])
        d.ILCT_BdReset()
        d.ILCT_BdWorld(ctypes.addressof(self.handle), RENDERER, SCENE)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(1)
        d.ILCT_BdRenderResult(1)
        d.ILCT_BdCreateStub(0, 0)   # returns 0 but makes nothing
        d.ILCT_BdLive()
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual((self.status().why, self.stats().creates, self.stats().create_failed), (RW_NO_RESOURCE, 1, 0))

    def test_a_texture_without_exactly_one_buffer_never_reaches_the_create(self):
        d = self.d
        for count in (0, 2, 0x80000002):
            with self.subTest(count=hex(count)):
                d.ILCT_BdReset()
                d.ILCT_BdWorld(ctypes.addressof(self.handle), RENDERER, SCENE)
                d.ILCT_BdForcePins(1)
                d.ILCT_BdChoice(1)
                d.ILCT_BdRenderResult(1)
                d.ILCT_BdCreateStub(0, RESOURCE)
                struct.pack_into('<IQ', self.tex, 0x30, count, 0)
                d.ILCT_BdLive()
                self.calls()
                self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
                self.assertEqual(self.calls(), [], 'no 0x61E200: with a count of 0 it would read address 0')
                self.assertEqual((self.status().why, self.stats().creates), (RW_BUFFERS, 0))
        struct.pack_into('<I', self.tex, 0x30, 0x80000001)
        d.ILCT_BdReset()
        d.ILCT_BdWorld(ctypes.addressof(self.handle), RENDERER, SCENE)
        d.ILCT_BdForcePins(1)
        d.ILCT_BdChoice(1)
        d.ILCT_BdRenderResult(1)
        d.ILCT_BdCreateStub(0, RESOURCE)
        d.ILCT_BdLive()
        self.calls()
        self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual([c[0] for c in self.calls()], [C_CREATE], 'bit 31 is a flag, the count is 1')

    def test_missing_overlay_objects_wait_on_their_own_counter(self):
        d = self.d
        d.ILCT_BdRenderResult(2)
        d.ILCT_BdLive()
        for _ in range(WAIT_FRAMES_MAX):
            self.assertEqual(d.ILCT_BdFrame(RENDERER), 1)
        self.assertEqual(self.status().why, 0, 'still waiting')
        d.ILCT_BdFrame(RENDERER)
        st, s = self.status(), self.stats()
        self.assertEqual((st.why, st.gpu, s.wait_overlay, s.wait_resource, s.creates), (RW_WAITED, 2, 301, 0, 0))

    def test_bd_v7_not_stock_keeps_it_black(self):
        d = self.d
        rows = {r['id']: r for r in json.loads(SITES_LEGACY.read_text(encoding='utf-8'))['sites']
                if r['id'] in BD_PINS}
        self.assertEqual(sorted(rows), sorted(BD_PINS))
        self.assertEqual(rows['BD-V7']['signature']['hits_in_text'], 1)
        self.assertEqual(rows['BD-V7']['length'], 44, 'the 27-byte form also matches 0x61E2E0')
        top = max(int(r['rva'], 16) + r['length'] for r in rows.values())
        image = ctypes.create_string_buffer(top + 0x10)
        for r in rows.values():
            ctypes.memmove(ctypes.addressof(image) + int(r['rva'], 16), bytes.fromhex(r['expected']), r['length'])
        d.ILCT_BdBase(ctypes.addressof(image))
        d.ILCT_BdForcePins(-1)
        d.ILCT_BdStep(1)
        self.assertEqual((self.status().pins, self.status().pin_row), (1, -1), 'every pin stock')
        ctypes.memmove(ctypes.addressof(image) + int(rows['BD-V7']['rva'], 16) + 43, b'\x74', 1)
        d.ILCT_BdStep(1 + 5000)
        ids = re.findall(r'^\s*X\("([^"]+)"', SITES_INC.read_text(encoding='utf-8'), re.M)
        self.assertEqual((self.status().pins, self.status().pin_row), (2, ids.index('BD-V7')))
        self.assertGreaterEqual(self.stats().pin_off, 1)
        d.ILCT_BdLive()
        self.assertEqual(self.calls(), [], 'BD-V7 not stock: no handle, black')

    def test_the_stage_drives_it_and_the_frame_hook_draws_before_the_frame(self):
        stage = (COOP_SRC / 'overlay' / 'diorama_stage.cpp').read_text(encoding='utf-8')
        ri01 = stage[stage.index('int32_t ri01('):stage.index('void ri01_after(')]
        self.assertLess(ri01.index('clear_black(g);'), ri01.index('backdrop::composite('),
                        'the copy goes over the black clear')
        self.assertLess(ri01.index('backdrop::composite('), ri01.index('return patch::CALL_AROUND;'),
                        'and before the copies (the bracket runs after the call)')
        for call in ('backdrop::stage_live();', 'backdrop::stage_page();', 'backdrop::stage_off();',
                     'backdrop::tick();'):
            self.assertIn(call, stage)
        overlay = (COOP_SRC / 'overlay' / 'overlay.cpp').read_text(encoding='utf-8')
        hook = overlay[overlay.index('int32_t frame_hook('):]
        self.assertLess(hook.index('backdrop_frame(c->rcx);'), hook.index('diorama_frame(c, now)'))
        self.assertIn('guard::call(run_backdrop, &renderer)', overlay)


if __name__ == '__main__':
    unittest.main()
