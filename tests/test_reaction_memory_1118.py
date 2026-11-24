"""The "right after" memory fix of 2026-11-18 (Proficiency 0.5.11), approved.

Two working bugs, both demonstrated with decide() before the fix:
  1. A swung counter erased the reaction memory: the counter swing is itself a hit, and its hit event overwrote
     m.last before the follow-up spell arrived, so Omniscience III ("a damage spell right after a counter") and
     Runeguard III ("your first damage spell after a parry or block") never paid once counters paid only on a
     real swing (0.1.34). The runtime now tags the swing (hook 240 records it, hook 165 marks it s.counterSwing),
     and the reaction lives in m.reaction, which the swing does not erase. A stage that pays on the reaction uses
     it up, so "your first hit after a parry" still pays once.
  2. Reaction memories never expired: Kaji II paid "your first hit after a heal" for a hit 15 minutes later. Every
     entry now expires after H.REACTION_WINDOW (10 s) when both events carry a clock; without a clock anywhere the
     entry arms as it always did, so older callers keep working.

No game is needed: the rule tests load prototypes/proficiency.lua and prototypes/hybrid_proficiency.lua under
Lupa; the runtime checks read the file text.
"""
from pathlib import Path
import unittest

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = (ROOT/'prototypes/proficiency_runtime.lua').read_text(encoding='utf-8')


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class ReactionMemoryTest(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        g = self.lua.globals()
        g.P = self.lua.execute((ROOT/'prototypes/proficiency.lua').read_text(encoding='utf-8'))
        g.H = self.lua.execute((ROOT/'prototypes/hybrid_proficiency.lua').read_text(encoding='utf-8'))
        self.lua.execute(r'''
          H.attach(P)
          P.reset()
          T0 = 9000000000
          function idx(name) for i, l in ipairs(H.LINES) do if l.line == name then return i end end end
          function jobOf(name) return H.FIRST_ID + idx(name) - 1 end
          function S(job, t_)
            local s = {job=job, actorId=1, self=100, targetId=9, target=900, foe=true, kill=false, damage=100,
                       targetStatus={}, casterStatus={}, targetMp=50, targetMaxMp=100, attackerMaxMp=100, casterHpPct=100, casterMp=50,
                       casterMaxMp=100, selfMaxHp=1000, targetHpPct=80,
                       party={{address=100, job=job, hpPct=100, mp=50, maxMp=100, status={}}},
                       foes={{address=901, status={}}},
                       roll=function() return true end}
            for k, v in pairs(t_ or {}) do s[k] = v end
            return s
          end
          function counter(name, rank, t_)
            local s = S(jobOf(name), {outcome='counter', guardOutcome='parry', attacker=901, attackerStatus={}})
            for k, v in pairs(t_ or {}) do s[k] = v end
            return P.decide('guard', s, rank)
          end
          function parry(name, rank, t_)
            local s = S(jobOf(name), {outcome='parry', attacker=901, attackerStatus={}})
            for k, v in pairs(t_ or {}) do s[k] = v end
            return P.decide('guard', s, rank)
          end
          function swing(name, rank, now)
            return P.decide('hit', S(jobOf(name), {counterSwing=true, now=now}), rank)
          end
          function spell(name, rank, now)
            return P.decide('magick', S(jobOf(name), {element=1, now=now}), rank)
          end
          function heal(name, rank, now)
            return P.decide('heal', S(jobOf(name), {target=200, overflow=0, now=now}), rank)
          end
          function plainHit(name, rank, now)
            return P.decide('hit', S(jobOf(name), {now=now}), rank)
          end
        ''')

    def test_the_real_scenarios(self):
        self.lua.execute(r'''
          -- ---------- Omniscience III: a damage spell right after a counter ----------
          local sf = jobOf('Omniscience')
          -- the swing is tagged by the runtime; here s.counterSwing marks it
          P.reset()
          counter('Omniscience', 9, {now = T0})
          swing('Omniscience', 9, T0 + 100000)   -- Spellfist has no hit stages: the swing pays nothing itself
          local a = spell('Omniscience', 9, T0 + 200000)
          assert(a and a.damage == 1.2, 'the spell right after a swung counter pays, got ' .. tostring(a and a.damage))
          -- a plain (untagged) hit between counter and spell still consumes the strict chain
          P.reset()
          counter('Omniscience', 9, {now = T0})
          plainHit('Omniscience', 9, T0 + 100000)   -- no hit stages: the plain hit pays nothing, but breaks the chain
          assert(spell('Omniscience', 9, T0 + 200000) == nil, 'a plain hit still breaks "right after a counter"')
          -- no counter, no pay
          P.reset()
          assert(spell('Omniscience', 9, T0) == nil)

          -- ---------- Runeguard III: your first damage spell after a parry or block ----------
          -- (stage I of the line pays Lure on every spell, so "paid" here means stage III's damage, not non-nil)
          local rk = jobOf('Runeguard')
          P.reset()
          parry('Runeguard', 9, {now = T0})
          local r1 = spell('Runeguard', 9, T0 + 100000)
          assert(r1 and r1.damage == 1.2, 'the first spell after a parry pays, got ' .. tostring(r1 and r1.damage))
          local r2 = spell('Runeguard', 9, T0 + 200000)
          assert(not (r2 and r2.damage), 'the second spell does not pay again')
          P.reset()
          counter('Runeguard', 9, {now = T0})
          swing('Runeguard', 9, T0 + 100000)
          local r3 = spell('Runeguard', 9, T0 + 200000)
          assert(r3 and r3.damage == 1.2, 'the spell after a swung parry-counter pays, got ' .. tostring(r3 and r3.damage))
          -- and the reaction itself expires: the spell past the window does not pay
          P.reset()
          counter('Runeguard', 9, {now = T0})
          swing('Runeguard', 9, T0 + 100000)
          local r4 = spell('Runeguard', 9, T0 + 100000 + H.REACTION_WINDOW + 1)
          assert(not (r4 and r4.damage), 'a stale counter reaction no longer arms the spell')

          -- ---------- Sword Saint II: your first hit after a parry or block ----------
          local ss = jobOf('Iai')
          P.reset()
          parry('Iai', 5, {now = T0})
          assert(plainHit('Iai', 5, T0 + 100000) ~= nil and plainHit('Iai', 5, T0 + 200000) == nil,
                 'the first hit after a parry pays, the second does not')
          P.reset()
          counter('Iai', 5, {now = T0})
          assert(swing('Iai', 5, T0 + 100000) ~= nil, 'the swing is the first hit and pays')
          assert(plainHit('Iai', 5, T0 + 200000) == nil, 'the next hit after the swing does not pay again')
          -- a fists counter (no parry under it) is not a parry for afterGuard
          P.reset()
          local s = S(ss, {outcome='counter', attacker=901, attackerStatus={}, now=T0})
          P.decide('guard', s, 5)   -- Iai pays nothing on a fists counter; it must not arm afterGuard either
          assert(plainHit('Iai', 5, T0 + 100000) == nil, 'a fists counter does not arm afterGuard')

          -- ---------- the window: stale memories expire, clockless callers arm as before ----------
          local kj = jobOf('Kaji')   -- II: 'your first hit after a heal'
          P.reset()
          heal('Kaji', 5, T0)
          assert(plainHit('Kaji', 5, T0 + 1000000) ~= nil, 'a hit a second after the heal pays')
          P.reset()
          heal('Kaji', 5, T0)
          assert(plainHit('Kaji', 5, T0 + H.REACTION_WINDOW + 1) == nil, 'the arm expires after the window')
          P.reset()
          heal('Kaji', 5, T0)
          assert(plainHit('Kaji', 5) ~= nil, 'no clock on the hit: armed, as before')
          local al = jobOf('Alternation')   -- I: 'your first hit after a spell'
          P.reset()
          spell('Alternation', 1, T0)
          assert(plainHit('Alternation', 1, T0 + 1000000) ~= nil)
          P.reset()
          spell('Alternation', 1, T0)
          assert(plainHit('Alternation', 1, T0 + H.REACTION_WINDOW + 1) == nil, 'afterMagick expires too')

          -- ---------- the reaction survives its own swing, nothing else ----------
          P.reset()
          counter('Omniscience', 9, {now = T0})
          swing('Omniscience', 9, T0 + 100000)
          plainHit('Omniscience', 9, T0 + 200000)
          assert(spell('Omniscience', 9, T0 + 300000) == nil, 'the first plain hit after the swing breaks the chain')
          P.reset()
          counter('Omniscience', 9, {now = T0})
          parry('Omniscience', 9, {now = T0 + 100000})
          assert(spell('Omniscience', 9, T0 + 200000) == nil, 'a plain parry replaces the counter reaction')
        ''')

    def test_the_reaction_window_is_a_real_window(self):
        self.assertLess(self.lua.eval('H.REACTION_WINDOW'), 20000000)
        self.assertEqual(self.lua.eval('H.REACTION_WINDOW'), 10000000)

    def test_the_runtime_tags_the_swing_and_stamps_the_clocks(self):
        self.assertIn('R.COUNTER_SWING_WINDOW = 3000000', RUNTIME)
        self.assertIn('R.counterSwing[target.address] = clock()', RUNTIME)
        self.assertIn('s.counterSwing = true', RUNTIME)
        self.assertIn('R.counterSwing[caster.address] = nil', RUNTIME)
        self.assertIn('R.counterSwing = {}', RUNTIME)
        self.assertIn('s.now = clock()   -- 0.5.11: a heal arms', RUNTIME)
        self.assertIn("s.now = now   -- 0.5.11", RUNTIME)

    def test_the_proficiency_version_moved(self):
        self.assertEqual(self.lua.eval('P.version'), '0.5.11')


if __name__ == '__main__':
    unittest.main()
