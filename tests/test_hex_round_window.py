import unittest
from pathlib import Path

import runtime_world

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = (ROOT / 'prototypes/proficiency_runtime.lua').read_text(encoding='utf-8')
HYBRID = (ROOT / 'prototypes/hybrid_proficiency.lua').read_text(encoding='utf-8')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class HexRoundWindowRules(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        g = self.lua.globals()
        g.P = self.lua.execute((ROOT / 'prototypes/proficiency.lua').read_text(encoding='utf-8'))
        g.H = self.lua.execute(HYBRID)
        self.lua.execute(r"""
          H.attach(P)
          P.reset()
          T0 = 9000000000
          for i, l in ipairs(H.LINES) do if l.line == 'Hex Round' then JOB = H.FIRST_ID + i - 1 end end
          function hit(window, t_)
            local s = {job=JOB, actorId=1, self=100, targetId=9, target=900, foe=true, kill=false, damage=100,
                       targetStatus={}, casterStatus={}, targetMp=50, targetMaxMp=100, attackerMaxMp=100, casterHpPct=100,
                       casterMp=50, casterMaxMp=100, selfMaxHp=1000, targetHpPct=80, now=T0,
                       party={{address=100, job=JOB, hpPct=100, mp=50, maxMp=100, status={}}},
                       foes={{address=901, status={}}}, roll=function() return false end,
                       charge={current=800, required=1000}, foeWindow=window}
            for k, v in pairs(t_ or {}) do s[k] = v end
            return P.decide('hit', s, t_ and t_.rank or 6)
          end
          function healed(a)
            for _, o in ipairs(a and a.others or {}) do if o.op == 'hp' and o.unit == 100 then return o.amount end end
            return nil
          end
          function restored(a)
            for _, o in ipairs(a and a.others or {}) do if o.op == 'mp' and o.unit == 100 then return o.amount end end
            return nil
          end
        """)

    def test_first_attack_heals_second_does_not_new_window_heals_again(self):
        got = self.lua.execute(r"""
          local first = healed(hit(1))
          local second = healed(hit(1, {now = T0 + 1000000}))
          local third = healed(hit(1, {now = T0 + 2000000}))
          local fresh = healed(hit(2, {now = T0 + 3000000}))
          local again = healed(hit(2, {now = T0 + 4000000}))
          return first, second, third, fresh, again
        """)
        self.assertEqual(tuple(got), (50, None, None, 50, None))

    def test_top_level_pays_eight_percent_once(self):
        got = self.lua.execute(r"""
          return healed(hit(1, {rank = 12})), healed(hit(1, {rank = 12, now = T0 + 1000000}))
        """)
        self.assertEqual(tuple(got), (80, None))

    def test_later_attacks_still_pay_the_mp_restore(self):
        got = self.lua.execute(r"""
          local a = restored(hit(1, {rank = 12}))
          local b = restored(hit(1, {rank = 12, now = T0 + 1000000}))
          return a, b
        """)
        self.assertEqual(tuple(got), (3, 3))

    def test_windows_are_per_member_and_per_foe(self):
        got = self.lua.execute(r"""
          local a1 = healed(hit(1))
          local other = healed(hit(1, {actorId = 2, now = T0 + 1000000}))
          local foeB = healed(hit(7, {target = 905, now = T0 + 2000000}))
          local backA = healed(hit(1, {now = T0 + 3000000}))
          return a1, other, foeB, backA
        """)
        self.assertEqual(tuple(got), (50, 50, 50, None))

    def test_outside_the_window_pays_nothing_and_keeps_the_heal(self):
        got = self.lua.execute(r"""
          local early = healed(hit(1, {charge = {current = 500, required = 1000}}))
          local inside = healed(hit(1, {now = T0 + 1000000}))
          return early, inside
        """)
        self.assertEqual(tuple(got), (None, 50))

    def test_combo_follow_up_pays_nothing_and_does_not_use_the_window_up(self):
        got = self.lua.execute(r"""
          local follow = healed(hit(1, {comboFollow = true}))
          local first = healed(hit(1, {now = T0 + 1000000}))
          local followAfter = healed(hit(1, {comboFollow = true, now = T0 + 1100000}))
          return follow, first, followAfter
        """)
        self.assertEqual(tuple(got), (None, 50, None))

    def test_without_a_window_id_every_qualifying_hit_pays_as_before(self):
        got = self.lua.execute(r"""
          return healed(hit(nil)), healed(hit(nil, {now = T0 + 1000000}))
        """)
        self.assertEqual(tuple(got), (50, 50))

    def test_lethal_repass_keeps_the_heal_after_an_earlier_paid_window(self):
        got = self.lua.execute(r"""
          local function arm(now)
            P.decide('guard', {job=JOB, actorId=1, self=100, targetId=9, target=900, outcome='counter', guardOutcome='parry',
              attacker=901, attackerStatus={}, attackerStaggered=true, targetStatus={}, casterStatus={}, selfMaxHp=1000,
              party={{address=100, job=JOB, hpPct=100, mp=50, maxMp=100, status={}}}, foes={{address=901, status={}}},
              roll=function() return false end, now=now}, 6)
          end
          healed(hit(1))                                       -- window 1 paid
          arm(T0 + 1000000)
          local lethal = healed(hit(2, {now = T0 + 2000000, damage = 100, targetHp = 110}))
          arm(T0 + 3000000)
          P.reset()
          healed(hit(1))
          arm(T0 + 1000000)
          local control = healed(hit(2, {now = T0 + 2000000, damage = 100, targetHp = 5000}))
          return lethal, control
        """)
        self.assertEqual(tuple(got), (50, 50))

    def test_only_one_effect_is_gated(self):
        n = self.lua.execute(r"""
          local c = 0
          for _, l in ipairs(H.LINES) do
            for k = 1, 3 do for _, fx in ipairs(l[k][5]) do if fx.perWindow then c = c + 1 end end end
          end
          return c
        """)
        self.assertEqual(n, 1)

    def test_player_text_says_once_per_wind_up_at_every_level_within_the_help_width(self):
        got = self.lua.execute(r"""
          local out = {}
          for _, l in ipairs(H.LINES) do
            if l.line == 'Hex Round' then
              for L = 1, 4 do out[#out + 1] = H.stageText(l[2], L, H.firstLimit('Hex Round')) end
            end
          end
          return table.unpack(out)
        """)
        for text in got:
            self.assertIn('once per wind-up', text.replace('\n', ' '))
            for line in text.split('\n'):
                self.assertLessEqual(len(line), 84)
        self.assertIn('5% of max HP', got[0])
        self.assertIn('8% of max HP', got[3])

    def test_hit_path_passes_the_window_and_the_version_moved(self):
        self.assertIn('s.foeWindow = R.foeWindow(target.address, work, target)', RUNTIME)
        self.assertEqual(self.lua.eval('P.version'), '0.5.13')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class FoeWindowRuntime(unittest.TestCase):
    def world(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        runtime_world.world(lua, rank=12, loader=lambda n: (ROOT / 'prototypes' / f'{n}.lua').read_text(encoding='utf-8'))
        lua.execute(r"""
          function foeAt(addr, extra)
            extra = extra or {}
            extra.type, extra.address, extra.hp, extra.maxHp = 1, addr, extra.hp or 9000, extra.maxHp or 9000
            return unit(extra)
          end
        """)
        return lua

    def test_window_ids_follow_the_foe_wind_up(self):
        got = self.world().execute(r"""
          local foe = foeAt(900, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[900]
          local a = R.foeWindow(900, w, foe)
          local same = R.foeWindow(900, w, foe)
          w.currentChargeTime = 27000
          local later = R.foeWindow(900, w, foe)
          w.currentChargeTime = 28000
          R.foeActed(900, w)
          local afterCounter = R.foeWindow(900, w, foe)
          w.currentChargeTime = 30000
          R.foeActed(900, w)
          local afterAct = R.foeWindow(900, w, foe)
          w.currentChargeTime = 3000
          local regress = R.foeWindow(900, w, foe)
          return a, same, later, afterCounter, afterAct, regress
        """)
        a, same, later, after_counter, after_act, regress = got
        self.assertEqual((a, a, a), (same, later, after_counter))
        self.assertNotEqual(after_act, a)
        self.assertNotEqual(regress, after_act)

    def test_a_push_does_not_start_a_new_window(self):
        got = self.world().execute(r"""
          local foe = foeAt(901, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[901]
          local a = R.foeWindow(901, w, foe)
          w.currentChargeTime = w.currentChargeTime - R.pushAllowance(901, w, 3000, 1111, foe)
          local pushed = R.foeWindow(901, w, foe)
          return a, pushed, w.currentChargeTime
        """)
        self.assertEqual(got[0], got[1])
        self.assertLess(got[2], 24000)

    def test_a_drop_below_the_push_record_starts_a_new_window(self):
        got = self.world().execute(r"""
          local foe = foeAt(904, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[904]
          local a = R.foeWindow(904, w, foe)
          w.currentChargeTime = w.currentChargeTime - R.pushAllowance(904, w, 3000, 1111, foe)
          local pushed = R.foeWindow(904, w, foe)
          w.currentChargeTime = 1000
          return a, pushed, R.foeWindow(904, w, foe)
        """)
        self.assertEqual(got[0], got[1])
        self.assertNotEqual(got[2], got[1])

    def test_a_foe_action_read_at_charge_zero_rearms(self):
        got = self.world().execute(r"""
          local foe = foeAt(906, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[906]
          local a = R.foeWindow(906, w, foe)
          w.currentChargeTime = 0
          R.foeActed(906, w)
          w.currentChargeTime = 24000
          return a, R.foeWindow(906, w, foe)
        """)
        self.assertNotEqual(got[0], got[1])

    HOOK = r"""
      rawset(_G, 'IvaliceLegacyProficiency', R)
      PARTY_IDS = {1}
      hero = party(1, {job1 = P.JOB.gunner, job2 = P.JOB.mystic, weapon = 0x1001})
      function mkfoe(addr) return unit({type = 1, address = addr, hp = 9000, maxHp = 9000, charge = 24000, required = 30000}) end
      function strike(foe, removed)
        NOW = NOW + 2000000
        reset()
        R.hook165(F({initial = foe.address, target = {removedHp = removed or 50, identifier = 9, work = works[foe.address],
                     status = {}}, caster = {status = {}}}), hero, foe, classes, helpers)
        return #LOG.hp
      end
      function foeActs(foe)
        works[foe.address].currentChargeTime = 0
        R.hook165(F({target = {removedHp = 40, work = works[foe.address]}}), foe, hero, classes, helpers)
      end
    """

    def test_hook165_heals_once_per_wind_up_and_again_after_the_foe_acts(self):
        got = self.world().execute(self.HOOK + r"""
          local foe = mkfoe(910)
          local o = {strike(foe), strike(foe), strike(foe)}
          foeActs(foe)
          works[910].currentChargeTime = 24000
          o[#o + 1] = strike(foe)
          o[#o + 1] = strike(foe)
          return table.unpack(o)
        """)
        self.assertEqual(tuple(got), (1, 0, 0, 1, 0))

    def test_hook165_a_kill_clears_the_window_for_an_identical_respawn(self):
        got = self.world().execute(self.HOOK + r"""
          local foe = mkfoe(911)
          local first = strike(foe)
          local second = strike(foe)
          strike(foe, 9000)
          return first, second, strike(foe)
        """)
        self.assertEqual(tuple(got), (1, 0, 1))

    def test_another_foe_at_the_address_and_a_new_battle_start_fresh(self):
        got = self.world().execute(r"""
          local foe = foeAt(902, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[902]
          local a = R.foeWindow(902, w, foe)
          local other = R.foeWindow(902, w, {maxHp = 12000, level = 40})
          R.resetPushes()
          local after = R.foeWindow(902, w, {maxHp = 12000, level = 40})
          return a, other, after
        """)
        self.assertEqual(len({got[0], got[1], got[2]}), 3)

    def test_a_foe_with_unreadable_work_still_loses_its_window(self):
        got = self.world().execute(r"""
          local foe = foeAt(903, {charge = 24000, required = 30000, maxHp = 9000, level = 30})
          local w = works[903]
          local a = R.foeWindow(903, w, foe)
          R.foeActed(903)
          return a, R.foeWindow(903, w, foe)
        """)
        self.assertNotEqual(got[0], got[1])


if __name__ == '__main__':
    unittest.main()
