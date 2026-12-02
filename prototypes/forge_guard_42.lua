-- Forge 42: Guard fatigue on the bow evade roll (formula 25, three crossbows included).
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/42.lua', 't', _ENV))()
local Family = rawget(_G, 'IvaliceLegacyFamily')
if not Family then
  local chunk = loadfile('scripts/IvaliceLegacy/family_identities.lua', 't', _ENV)
  local ok, mod = pcall(chunk or error)
  if not ok or type(mod) ~= 'table' or mod.register() ~= true then
    print('Legacy Family: module not loaded (' .. tostring(mod) .. '); Forge 42 unchanged')
    return original
  end
  Family = mod
  rawset(_G, 'IvaliceLegacyFamily', Family)
end
if type(Family.guardWrap) ~= 'function' then return original end
return Family.guardWrap(original)
