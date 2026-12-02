-- Forge 34 (evasion modifiers): Cameo Belt (4468) zeroes a marked foe's dodge (evadeParry, outcome 5) after the original,
-- so Evasion Boost cannot add it back; parry and block still count.
local N = 34
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/' .. N .. '.lua', 't', _ENV))()
local CAMEO_BELT = 4468

-- Second Accessory's sa_saveMem: u16 per party member, stride 4, indexed by the keep's identifier byte.
local secondMem
local function secondAccessory(unit)
  if secondMem == nil then
    local ok, mem = pcall(memory.getSymbol, 'sa_saveMem')
    secondMem = ok and type(mem) == 'number' and mem ~= 0 and mem or false
  end
  local index = unit.identifier
  if not secondMem or type(index) ~= 'number' or index < 0 or index >= 40 then return nil end
  return memory.u16[secondMem + index * 4]
end

local function wearer(caster)
  if caster.type ~= 0 or type(caster.address) ~= 'number' or caster.address == 0 then return false end
  return caster.accessory == CAMEO_BELT or secondAccessory(caster) == CAMEO_BELT
end

local logged = {}
local function census(target, classes, helpers, before, gated)
  if target.type == 0 or type(target.address) ~= 'number' or target.address == 0 then return end
  local work = helpers.getBattleUnitWork(target.address)
  if type(work) ~= 'number' or work == 0 then return end
  local okName, species = pcall(function() return classes.getBattleUnitWork(work).ardUnit.name end)
  -- an unreadable species is logged once per unit, never folded into one shared key
  local key = (okName and species ~= nil) and species or ('unit@' .. tostring(target.address))
  if logged[key] then return end
  logged[key] = true
  if not (okName and species ~= nil) then species = '?' end
  print(string.format('Legacy Cameo: species=%s target=%s evadeParry in=%s gated=%s', tostring(species),
                      tostring(target.identifier), tostring(before), tostring(gated)))
end

return function(formula, caster, target, functions, classes, helpers)
  local before = formula.evadeParry
  original(formula, caster, target, functions, classes, helpers)
  local okWearer, own = pcall(wearer, caster)
  if okWearer and own then pcall(census, target, classes, helpers, before, formula.evadeParry) end
  -- a mark another member set (a second Cameo wearer included) is spent here; the marker's own attack never spends it
  if type(formula.evadeParry) ~= 'number' or formula.evadeParry <= 0 then return end   -- nothing to remove: keep the mark
  local R = rawget(_G, 'IvaliceLegacyProficiency')
  if type(R) ~= 'table' or type(R.spotter34) ~= 'function' then return end
  local ok, spotted = pcall(R.spotter34, formula, caster, target, classes, helpers)
  if ok and spotted == true then formula.evadeParry = 0 end
end
