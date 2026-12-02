-- Damage formula: Forge's attack - defense with a floor, so high defense blunts a hit but never zeroes it.
-- A foe's physical hit on a party member keeps 50% (heavy), 60% (light) or 70% (mystic) of its attack term, by body armour
-- (keep +0x56), never more than the same hit with no body armour; party hits keep a quarter, daggers and ninja swords an eighth.
local M = {version = '0.8.2', FLOOR_DIVISOR = 4, FOE_FLOOR_DIVISOR = 2, GLANCING_DIVISOR = 8, ATTACK = 150}
M.GLANCING = {dagger = true, ninjaSword = true}
M.PHYSICAL = {[20] = true, [21] = true, [22] = true, [23] = true, [24] = true, [25] = true, [26] = true, [27] = true,
              [28] = true, [29] = true, [64] = true, [103] = true, [104] = true}
-- Body armour item ids by type (section 13) and the share of a foe's physical attack term each type lets through.
M.ARMOUR_TYPES = {{first = 4376, last = 4396, kind = 'light'}, {first = 4397, last = 4417, kind = 'mystic'},
                  {first = 4418, last = 4435, kind = 'heavy'}}
M.TYPE_SHARE = {heavy = 0.5, light = 0.6, mystic = 0.7}
-- Defense each body armour adds to the wearer's defense term (section 13, ids 4376-4435).
M.BODY_DEFENSE = {
  [4376] = 4, [4377] = 5, [4378] = 6, [4379] = 8, [4380] = 10, [4381] = 12,
  [4382] = 14, [4383] = 17, [4384] = 20, [4385] = 23, [4386] = 26, [4387] = 28,
  [4388] = 30, [4389] = 32, [4390] = 33, [4391] = 35, [4392] = 37, [4393] = 39,
  [4394] = 39, [4395] = 39, [4396] = 41, [4397] = 2, [4398] = 3, [4399] = 4,
  [4400] = 5, [4401] = 6, [4402] = 7, [4403] = 9, [4404] = 11, [4405] = 13,
  [4406] = 14, [4407] = 15, [4408] = 16, [4409] = 17, [4410] = 19, [4411] = 20,
  [4412] = 21, [4413] = 22, [4414] = 24, [4415] = 24, [4416] = 24, [4417] = 25,
  [4418] = 7, [4419] = 8, [4420] = 10, [4421] = 13, [4422] = 16, [4423] = 19,
  [4424] = 24, [4425] = 29, [4426] = 32, [4427] = 34, [4428] = 38, [4429] = 41,
  [4430] = 44, [4431] = 48, [4432] = 51, [4433] = 55, [4434] = 55, [4435] = 59,
}

-- The armour type of the body armour `unit` wears, or nil (none, a guest or reserve row, or unreadable).
function M.armourType(unit)
  local armour = unit.armor
  if type(armour) ~= 'number' then return nil end
  for _, range in ipairs(M.ARMOUR_TYPES) do
    if armour >= range.first and armour <= range.last then return range.kind end
  end
  return nil
end

-- Whether Forge 113/126 will turn this hit into healing (the target absorbs it): their own test, inverted.
function M.heals(formula)
  local absorb, reverse = formula.absorbState, formula.target.statusEffects.reverse
  return not ((absorb == 1 and reverse == 1) or (absorb == 0 and reverse == 0))
end

-- Side is read on its own; an unreadable formula reads as not a damaging physical hit.
function M.kind(formula, caster, target)
  local okSide, foeOnParty = pcall(function() return caster.type == 1 and target.type == 0 end)
  if not (okSide and foeOnParty == true) then return false, false, true end
  local ok, physical, heals = pcall(function() return M.PHYSICAL[formula.identifier] == true, M.heals(formula) end)
  if not ok then return true, false, true end
  return true, physical == true, heals ~= false
end

-- The attack term for an attack value against a defense value, or nil when Forge's own subtraction already applies.
function M.floor(attack, defense, divisor)
  if type(attack) ~= 'number' or type(defense) ~= 'number' or attack <= 0 or defense <= 0 then return nil end
  local least = attack / (divisor or M.FLOOR_DIVISOR)
  if attack - defense >= least then return nil end
  return least
end

-- Glancing floor: a party dagger or ninja sword Attack in a Legacy campaign. Family deps are read at call time.
function M.glancing(formula, caster, deps)
  local Family = rawget(_G, 'IvaliceLegacyFamily')
  deps = deps or (type(Family) == 'table' and type(Family.deps) == 'function' and Family.deps()) or nil
  if type(deps) ~= 'table' or type(deps.active) ~= 'function' or type(deps.category) ~= 'function' then return false end
  if formula.action ~= M.ATTACK or caster.type ~= 0 or deps.active() ~= true then return false end
  return M.GLANCING[deps.category(caster)] == true
end

-- Wrap Forge 113 (or 126); multiplier and modifier are restored afterwards so later Forge functions see native fields.
function M.wrap(original, deps)
  return function(formula, caster, target, functions, classes, helpers)
    if formula.outcomeType == 10 then
      return original(formula, caster, target, functions, classes, helpers)
    end
    local attack, defense = formula.multiplier, formula.modifier
    local foeOnParty, physical, heals = M.kind(formula, caster, target)
    local divisor = foeOnParty and M.FOE_FLOOR_DIVISOR or nil
    local bodyHit = foeOnParty and physical and not heals
    local bare  -- the term with the worn piece's Defense removed, at the bare half floor
    if bodyHit then
      local okT, kind = pcall(M.armourType, target)
      local share = okT and kind and M.TYPE_SHARE[kind]
      if type(share) == 'number' and share > 0 then
        divisor = 1 / share
        local piece = M.BODY_DEFENSE[target.armor]
        if type(piece) == 'number' and type(defense) == 'number' and type(attack) == 'number' then
          local without = math.max(0, defense - piece)
          bare = M.floor(attack, without, M.FOE_FLOOR_DIVISOR) or (attack - without)
        end
      end
    end
    if not divisor then
      local okG, glancing = pcall(M.glancing, formula, caster, deps)
      if okG and glancing then divisor = M.GLANCING_DIVISOR end
    end
    local term = M.floor(attack, defense, divisor)
    if not term then return original(formula, caster, target, functions, classes, helpers) end
    -- armour never increases damage: never above the hit with no piece
    if bare and bare < term then term = bare end
    formula.multiplier, formula.modifier = term, 0
    local result = table.pack(pcall(original, formula, caster, target, functions, classes, helpers))
    formula.multiplier, formula.modifier = attack, defense
    if not result[1] then error(result[2], 0) end
    return table.unpack(result, 2, result.n)
  end
end

return M
