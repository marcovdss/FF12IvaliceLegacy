import re
import unittest
from pathlib import Path

import runtime_world

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]


def prototype(name):
    return (ROOT / 'prototypes' / f'{name}.lua').read_text(encoding='utf-8')


RULES = r'''
P.reset()
STOP, SLOW, HASTE = P.STATUS.stop, P.STATUS.slow, P.STATUS.haste
function rankFor(stage, level)
  for r = 0, P.MAX_RANK do
    local L = P.levels(r)
    if L[stage] == level and (stage == 1 or L[1] >= 1) then return r end
  end
end
function S(t)
  local s = {job=P.JOB.timeMage, actorId=1, self=100, targetId=9, target=900, foe=true, kill=false, damage=100,
             targetStatus={slow=true}, casterStatus={}, casterHpPct=100, selfMaxHp=1000, targetHpPct=80, now=0,
             party={{address=100, job=P.JOB.timeMage, hpPct=100, mp=50, maxMp=100, status={}}},
             foes={{address=901, status={}}, {address=902, status={}}},
             roll=function() return true end, charge={current=20000, required=30000, last=20000}, foeWindow=7,
             canLand=function() return true end}
  for k, v in pairs(t or {}) do s[k] = v end
  return s
end
function immune(_, id) return id ~= STOP end
function slowed(a)
  local n = 0
  for _, o in ipairs(a and a.others or {}) do if o.op == 'add' and o.id == SLOW then n = n + 1 end end
  return n
end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class DetonateRule(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        self.lua.globals().P = self.lua.execute(prototype('proficiency'))
        self.lua.execute(RULES)

    def test_a_stop_that_can_land_is_the_old_path(self):
        got = self.lua.execute(r'''
          local asked
          local a = P.decide('hit', S({canLand=function(addr, id) asked = {addr, id}; return true end}), 12)
          return a.targetAdd[STOP], a.chargeTo, a.detonate, slowed(a), asked[1], asked[2]
        ''')
        self.assertEqual(tuple(got), (0.5, None, None, 2, 900, 3))

    def test_a_foe_stop_cannot_land_on_is_staggered_instead(self):
        got = self.lua.execute(r'''
          local a = P.decide('hit', S({canLand=immune}), 12)
          return a.targetAdd and a.targetAdd[STOP], a.chargeTo, a.detonate, slowed(a)
        ''')
        self.assertEqual(tuple(got), (None, 20000 - 7500, 7, 2))

    def test_the_roll_and_the_set_up_are_unchanged_on_the_fallback(self):
        got = self.lua.execute(r'''
          local out = {}
          for L = 1, 4 do
            local asked
            P.reset()
            local s = S({canLand=immune, targetStatus={immobilize=true}, roll=function(p) asked = p; return true end})
            local a = P.decide('hit', s, rankFor(1, L))
            out[#out + 1] = string.format('%d:%d:%s', L, asked or 0, tostring(a ~= nil and a.chargeTo ~= nil))
          end
          P.reset()
          local miss = P.decide('hit', S({canLand=immune, roll=function() return false end}), 12)
          local bare = P.decide('hit', S({canLand=immune, targetStatus={}}), 12)
          out[#out + 1] = tostring(miss == nil) .. ',' .. tostring(bare == nil)
          return table.concat(out, ' ')
        ''')
        self.assertEqual(got, '1:0:false 2:15:true 3:15:true 4:25:true true,true')

    def test_a_foe_that_is_not_charging_gets_nothing_and_no_spread(self):
        got = self.lua.execute(r'''
          local moved = P.decide('hit', S({canLand=immune, charge={current=20000, required=30000, last=19000}}), 12)
          local ready = P.decide('hit', S({canLand=immune, charge={current=30000, required=30000, last=30000}}), 12)
          local unread = P.decide('hit', S({canLand=immune, charge=false}), 12)
          return moved == nil, ready == nil, unread == nil
        ''')
        self.assertEqual(tuple(got), (True, True, True))

    def test_stage_two_spreads_on_a_stagger_at_every_level(self):
        got = self.lua.execute(r'''
          local out = {}
          for L = 1, 4 do
            P.reset()
            local a = P.decide('hit', S({canLand=immune}), rankFor(2, L))
            local pushes = 0
            for _, o in ipairs(a.others or {}) do if o.op == 'push' then pushes = pushes + 1 end end
            out[#out + 1] = slowed(a) .. '/' .. pushes
          end
          return table.concat(out, ' ')
        ''')
        self.assertEqual(got, '1/0 2/0 2/2 2/2')

    def test_stage_three_window_follows_the_wind_up_id_and_never_stretches(self):
        got = self.lua.execute(r'''
          local function hit(t) return P.decide('hit', S(t), 12) end
          local plain = {targetStatus={}}
          local before = hit(plain)
          P.noteDetonated(900, 7)
          local inside = hit(plain)
          local acted = hit({targetStatus={}, foeWindow=8})
          local other = hit({targetStatus={}, target=905})
          local unread = hit({targetStatus={}, foeWindow=false})
          P.reset()
          local cleared = hit(plain)
          return before == nil, inside.casterAdd[HASTE], inside.damage, inside.targetExtend == nil,
                 acted == nil, other == nil, unread == nil, cleared == nil
        ''')
        before, haste, damage, no_stretch, acted, other, unread, cleared = got
        self.assertTrue(before)
        self.assertEqual(haste, 0.75)
        self.assertAlmostEqual(damage, 1.15)
        self.assertTrue(no_stretch and acted and other and unread and cleared)

    def test_a_real_stop_still_stretches(self):
        got = self.lua.execute(r'''
          P.noteDetonated(900, 7)
          local a = P.decide('hit', S({targetStatus={stop=true}}), 12)
          return a.targetExtend and a.targetExtend[STOP], a.casterAdd[HASTE]
        ''')
        self.assertEqual(tuple(got), (0.10, 0.75))

    def test_nil_ids_never_open_a_window(self):
        got = self.lua.execute(r'''
          P.noteDetonated(900, nil)
          P.noteDetonated(nil, 7)
          return P.detonated(900, nil), P.detonated(nil, 7), P.detonated(900, 7)
        ''')
        self.assertEqual(tuple(got), (False, False, False))

    def test_gear_text_names_the_stagger_and_fits(self):
        got = self.lua.execute(r'''
          local g, out = P.GEAR[P.JOB.timeMage], {}
          for k = 1, 3 do for l = 1, 4 do out[#out + 1] = g[k][l] end end
          return table.concat(out, '|'), P.GEAR_LIMIT, P.GEAR_LINE_LIMIT
        ''')
        texts, first_limit, line_limit = got
        texts = texts.split('|')
        for t in texts:
            self.assertIn('Stagger', t)
            first, _, extra = t.partition('\n')
            self.assertLessEqual(len(first), first_limit, t)
            self.assertLessEqual(len(extra), line_limit, t)
            self.assertNotIn('\n', extra)
            self.assertNotRegex(t, r'[;:<>{}]')
        self.assertIn('Immobilized', texts[1])
        self.assertNotIn('Immobilized', texts[0])
        self.assertIn('25%', texts[3])
        self.assertTrue(all('extend Stop' in t for t in texts[10:12]))
        self.assertTrue(all('weapon hit' in t for t in texts[8:12]))

    def test_features_row_describes_the_fallback(self):
        text = (ROOT / 'docs/FEATURES.md').read_text(encoding='utf-8')
        row = next(l for l in text.splitlines() if l.startswith('| Time Mage | Detonate |'))
        for phrase in ('Immobilized', 'level 2', 'Staggers a charging foe instead', 'weapon hits, not spells', 'Only a real Stop is extended'):
            self.assertIn(phrase, row)
        self.assertIn("A Time Mage's Detonate writes it too", text)


WORLD = r'''
rawset(_G, 'IvaliceLegacyProficiency', R)
Resist = R.Resist
assert(Resist, 'status resistance loaded')
PARTY_IDS = {1, 2}
mage = party(1, {job1 = P.JOB.timeMage, weapon = 0x1001})
ally = party(2, {job1 = P.JOB.timeMage, weapon = 0x1001})
STOP, HASTE = P.STATUS.stop, P.STATUS.haste
function mkfoe(addr, t)
  t = t or {}
  t.type, t.address, t.hp, t.maxHp, t.charge, t.required = 1, addr, 9000, 9000, 24000, 30000
  return unit(t)
end
function strike(who, foe, status)
  NOW = NOW + 500000
  reset()
  local f = F({initial = foe.address, target = {removedHp = 50, identifier = 9, work = works[foe.address],
               status = status or {}}, caster = {status = {}}})
  R.hook165(f, who, foe, classes, helpers)
  return f
end
function foeActs(foe)
  works[foe.address].currentChargeTime = 0
  R.hook165(F({target = {removedHp = 40, work = works[foe.address]}}), foe, ally, classes, helpers)
  works[foe.address].currentChargeTime = 24000
  works[foe.address].lastChargeTime = 24000
end
local function commit324(formula, caster, target, functions, classes, helpers)
  for i = 0, 31 do
    if formula.target.addedStatusEffects[i] == 1 then
      local d = formula.target.statusEffectDurations[i]
      if d == -1 then d = helpers.getStatusEffectDuration(caster.address, i) end
      helpers.addStatusEffect(caster.address, target.address, i, d, 0)
    end
  end
end
commit = R.wrapCommit(commit324)
function landStop(foe)
  local f = F({target = {}})
  f.target.addedStatusEffects[STOP] = 1
  commit(f, mage, foe, {}, classes, helpers)
  return foe.statusEffectDurations[STOP]
end
function wait(seconds)
  local left = math.floor(seconds * 1000000)
  while left > 0 do
    local step = math.min(left, 250000)
    NOW = NOW + step; Resist.poll(); left = left - step
  end
end
function wearOff(foe, seconds)
  foe.temporaryStatusEffects[STOP] = 0
  wait(0.3)
  if seconds then wait(seconds) end
end
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class DetonateRuntime(unittest.TestCase):
    def world(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        runtime_world.world(lua, rank=12, loader=prototype, overrides={'status_resist': prototype('status_resist')})
        lua.execute(WORLD)
        return lua

    def staggered(self, lua, foe_setup, prime=''):
        return lua.execute(rf'''
          local foe = {foe_setup}
          {prime}
          local f = strike(mage, foe, {{slow = true}})
          local stagger = R.isStaggered(foe.address, works[foe.address], foe)
          return f.target.addedStatusEffects[STOP], works[foe.address].currentChargeTime, stagger,
                 P.detonated(foe.address, R.foeWindow(foe.address, works[foe.address], foe))
        ''')

    def test_natively_immune_foe_is_staggered(self):
        got = self.staggered(self.world(), "mkfoe(900, {name = 'bossy', immune = {3}})")
        self.assertEqual(tuple(got), (0, 24000 - 3750, True, True))

    def test_status_immunity_buff_foe_is_staggered(self):
        got = self.staggered(self.world(), "mkfoe(901, {name = 'imp', augments = {statusImmunity = true}})")
        self.assertEqual(tuple(got), (0, 24000 - 7500, True, True))

    def test_foe_in_its_resistance_window_is_staggered(self):
        got = self.staggered(self.world(), "mkfoe(902, {name = 'bossy'})", 'landStop(foe); wearOff(foe)')
        self.assertEqual(tuple(got), (0, 24000 - 3750, True, True))

    def test_landed_stop_path_is_unchanged(self):
        got = self.world().execute(r'''
          local foe = mkfoe(903, {name = 'imp'})
          local f = strike(mage, foe, {slow = true})
          return f.target.addedStatusEffects[STOP], f.target.statusEffectDurations[STOP],
                 works[903].currentChargeTime, (R.isStaggered(903, works[903], foe))
        ''')
        self.assertEqual(tuple(got), (1, 50, 24000, False))

    def test_the_fallback_never_feeds_the_build_up(self):
        got = self.world().execute(r'''
          local foe = mkfoe(904, {name = 'bossy'})
          local first = landStop(foe)
          wearOff(foe)
          for _ = 1, 3 do strike(mage, foe, {slow = true}); foeActs(foe) end
          wearOff(foe, 31)
          return first, landStop(foe)
        ''')
        self.assertEqual(tuple(got), (100, 75))

    def test_stage_three_window_ends_when_the_foe_acts(self):
        got = self.world().execute(r'''
          local foe = mkfoe(905, {name = 'bossy', immune = {3}})
          local before = strike(ally, foe)
          strike(mage, foe, {slow = true})
          local inside = strike(ally, foe)
          local again = strike(ally, foe)
          foeActs(foe)
          local after = strike(ally, foe)
          local function payoff(f) return f.caster.addedStatusEffects[HASTE] .. ':' .. f.target.removedHp end
          return payoff(before), payoff(inside), payoff(again), payoff(after), inside.target.addedStatusEffects[STOP]
        ''')
        self.assertEqual(tuple(got), ('0:50', '1:57', '1:57', '0:50', 0))

    def test_an_unstaggered_foe_opens_no_window(self):
        got = self.world().execute(r'''
          local foe = mkfoe(906, {name = 'bossy', immune = {3}})
          works[906].lastChargeTime = 23000
          strike(mage, foe, {slow = true})
          local f = strike(ally, foe)
          return works[906].currentChargeTime, f.caster.addedStatusEffects[HASTE], f.target.removedHp
        ''')
        self.assertEqual(tuple(got), (24000, 0, 50))

    def test_the_apply_block_is_after_the_push(self):
        src = prototype('proficiency_runtime')
        push = src.index('R.pushAllowance(target.address, w, wanted, member.address, target)')
        note = src.index('P.noteDetonated(target.address, a.detonate)')
        self.assertLess(push, note)
        self.assertRegex(src, re.compile(r'a\.detonate and target .*R\.isStaggered\(target\.address, w, target\)'))


if __name__ == '__main__':
    unittest.main()
