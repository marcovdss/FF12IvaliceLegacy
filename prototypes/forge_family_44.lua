-- Forge 44: Family True aim. 44 is formula 27's (guns) whole accuracy stage; Blind halves the rate.
local original = assert(loadfile('scripts/TheInsurgentsForge/functions/44.lua', 't', _ENV))()
local Family = rawget(_G, 'IvaliceLegacyFamily')
if not Family then
  local chunk = loadfile('scripts/IvaliceLegacy/family_identities.lua', 't', _ENV)
  local ok, mod = pcall(chunk or error)
  if not ok or type(mod) ~= 'table' or mod.register() ~= true then
    print('Legacy Family: module not loaded (' .. tostring(mod) .. '); Forge 44 unchanged')
    return original
  end
  Family = mod
  rawset(_G, 'IvaliceLegacyFamily', Family)
end
if type(Family.wrap44) ~= 'function' then return original end
return Family.wrap44(original)
