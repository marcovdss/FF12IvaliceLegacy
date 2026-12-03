"""The Foes page, the co-op page and the status resistance module run in separate Lua states and meet only on flags."""
import unittest

import foe_layer_support as FS
import test_status_resist as SR
from coop_page_support import PageEnv
from flag_bus import FlagBus
from test_foe_layer import runtime as foe_runtime

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ResistFlagsTest(unittest.TestCase):
    def setUp(self):
        self.bus = FlagBus()
        self.sr = LuaRuntime(unpack_returned_tuples=True)
        SR.world(self.sr)
        for name in ('createFlag', 'setFlag', 'getFlag', 'registerFlagCallback'):
            self.sr.globals().event[name] = None
        self.bus.attach(self.sr, 'resist')
        self.sr.execute('S.publish(); S.listen()')
        self.foes = foe_runtime(register=False)
        for name in ('createFlag', 'setFlag'):
            self.foes.globals().event[name] = None
        self.bus.attach(self.foes, 'foes')
        self.foes.execute('L.register()')
        self.page = PageEnv(pre=self.pre)
        self.mod = self.page.page_mod
        self.sr.execute('S.listen()')      # the module's poll retries until the menu scripts' flags exist

    def pre(self, lua):
        lua.execute('event = {}')
        self.bus.attach(lua, 'coop')

    def state(self, key):
        return self.bus.flags['IvaliceLegacy.resist.state.' + key][1]

    def test_the_runtimes_are_separate_and_start_in_agreement(self):
        self.assertIsNot(self.sr, self.foes)
        self.assertEqual((self.state('mode'), self.state('enabled'), self.state('observe'), self.state('clock')),
                         ('live', 1, 0, 0))
        row = self.foes.globals().menus[1]['schema'][3]
        self.assertEqual((row['id'], row['default']), ('statusResist', 1))

    def test_the_foes_switch_reaches_the_module(self):
        row = self.foes.globals().menus[1]['schema'][3]
        row['callback']('IvaliceLegacyFoes', 'statusResist', 0)
        self.assertEqual(self.sr.eval('S.settings.enabled'), 0)
        self.assertEqual((self.state('mode'), self.state('enabled')), ('off', 0))
        self.assertEqual(self.foes.eval('L.resistEnabled()'), 0)
        row['callback']('IvaliceLegacyFoes', 'statusResist', 1)
        self.assertEqual((self.sr.eval('S.settings.enabled'), self.state('mode')), (1, 'live'))

    def test_the_developer_rows_reach_the_module_and_read_it_back(self):
        P = self.page.P
        P.onChange('IvaliceLegacyCoop', 'resistObserve', 1)
        P.onChange('IvaliceLegacyCoop', 'resistClockLog', 1)
        self.assertEqual((self.sr.eval('S.settings.observe'), self.sr.eval('S.settings.clockLog')), (1, 1))
        self.assertEqual((self.mod.resistValue('observe'), self.mod.resistValue('clockLog')), (1, 1))
        self.assertEqual(self.state('mode'), 'observe')
        P.onChange('IvaliceLegacyCoop', 'resistObserve', 0)
        self.assertEqual((self.sr.eval('S.settings.observe'), self.mod.resistValue('observe')), (0, 0))
        self.assertEqual(self.sr.eval('saved[#saved].data.observe'), None, 'session-only: never saved')

    def test_a_module_that_stopped_after_an_error_reads_off_and_refuses_asks(self):
        self.sr.execute("S.fail('test', 'boom')")
        self.assertEqual(self.state('mode'), 'broken')
        self.assertEqual((self.state('enabled'), self.state('observe')), (0, 0))
        self.assertEqual(self.foes.eval('L.resistEnabled()'), 0, 'the Foes switch shows Off')
        self.page.P.onChange('IvaliceLegacyCoop', 'resistObserve', 1)
        self.assertEqual((self.sr.eval('S.settings.observe'), self.mod.resistValue('observe')), (0, 0))
        self.assertIn('stopped after an error', self.page.last_note())
        row = self.foes.globals().menus[1]['schema'][3]
        self.assertIn('after an error', row['help'])
        row['callback']('IvaliceLegacyFoes', 'statusResist', 1)
        self.assertEqual(self.state('mode'), 'broken', 'asks are ignored once it has stopped')


    def test_registrations_never_pile_up(self):
        for _ in range(5):
            self.sr.execute('S.listen()')
            self.foes.execute('L.watchResist(3)')
        counts = self.bus.registrations
        self.assertEqual({k: v for k, v in counts.items() if k.startswith('IvaliceLegacy.resist.') and not k.endswith('mode')},
                         {'IvaliceLegacy.resist.enabled': 1, 'IvaliceLegacy.resist.observe': 1,
                          'IvaliceLegacy.resist.clockLog': 1, 'IvaliceLegacy.resist.state.enabled': 1})

    def test_nothing_is_registered_on_a_flag_that_does_not_exist_yet(self):
        bus = FlagBus()
        lua = LuaRuntime(unpack_returned_tuples=True)
        SR.world(lua)
        for name in ('createFlag', 'setFlag', 'getFlag', 'registerFlagCallback'):
            lua.globals().event[name] = None
        bus.attach(lua, 'resist')
        lua.execute('S.publish(); for i = 1, 4 do S.listen() end')
        self.assertEqual(bus.registrations, {})

    def test_a_broken_module_puts_the_foes_row_back_to_off(self):
        self.foes.execute("setCalls = {} modmenu.setValue = function(m, r, v) setCalls[#setCalls + 1] = r .. '=' .. v end")
        self.sr.execute("S.fail('test', 'boom')")
        row = self.foes.globals().menus[1]['schema'][3]
        row['callback']('IvaliceLegacyFoes', 'statusResist', 1)
        self.assertIn('statusResist=0', [self.foes.eval('setCalls[%d]' % i) for i in range(1, self.foes.eval('#setCalls') + 1)])
        self.assertEqual(self.foes.eval("files['scripts/config/IvaliceLegacy/status_resist.json'].enabled"), 1,
                         'the file is still written')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class AttachFailureTest(unittest.TestCase):
    def test_an_attach_that_throws_after_publishing_leaves_it_broken_and_detached(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        src = (SR.ROOT / 'prototypes/status_resist.lua').read_text(encoding='utf-8')
        patched = src.replace('\nreturn S\n', '\nLAST_S = S\nlocal real = S.attach\nS.attach = function(...) real(...) error("late") end\nreturn S\n')
        self.assertNotEqual(src, patched)
        orig = SR.MODULES
        sources = {f'scripts/IvaliceLegacy/{n}.lua': (SR.ROOT / f'prototypes/{n}.lua').read_text(encoding='utf-8')
                   for n in orig}
        sources['scripts/IvaliceLegacy/status_resist.lua'] = patched
        sources['scripts/IvaliceLegacy/clan_rank.lua'] = 'return {MARKS_FN=0, read=function() return {rank=12} end}'
        sources['scripts/DynamicFoes/Foes.lua'] = 'return {[16500]="boss"}'
        lua.globals().sources = lua.table_from(sources)
        lua.globals().SETTINGS = None
        lua.execute(SR.SETUP)
        self.assertTrue(lua.eval('LAST_S.broken'))
        self.assertIsNone(lua.eval('R.Resist'))
