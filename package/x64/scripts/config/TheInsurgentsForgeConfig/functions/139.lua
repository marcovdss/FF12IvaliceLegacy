-- Shear, when the party uses it, takes as much Magick Resist as Addle takes Magick.
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/139.lua', 't', _ENV))()

-- The cut also makes the foe Broken for 10 s (family_identities.lua). Any failure keeps the original effect, and a
-- failed load is not retried on every cast.
local loadFailed = false
local function noteBroken(formula, target, caster)
  local Family = rawget(_G, 'IvaliceLegacyFamily')
  if not Family then
    if loadFailed then return end
    local chunk = loadfile('scripts/IvaliceLegacy/family_identities.lua', 't', _ENV)
    local ok, mod = pcall(chunk or error)
    if not ok or type(mod) ~= 'table' or mod.register() ~= true then loadFailed = true return end
    Family = mod
    rawset(_G, 'IvaliceLegacyFamily', Family)
  end
  if formula.skipState == 1 then return end
  local deps = Family.deps()
  if deps and deps.active() == true then Family.noteBroken(target, deps.clock(), caster.address) end
end

return function(formula, caster, target, functions, classes, helpers)
  if caster.type ~= 0 or target.magickResist <= 0 then
    return original(formula, caster, target, functions, classes, helpers)
  end
  formula.target.magickResist = target.magickResist * 0.7
  pcall(noteBroken, formula, target, caster)
end
