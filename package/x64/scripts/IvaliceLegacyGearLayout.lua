-- Loads gear_layout.lua (weapon Hit/Amplify on the stats line) through Dynamic Description's public API.
local chunk, err = loadfile('scripts/IvaliceLegacy/gear_layout.lua', 't', _ENV)
if not chunk then
  print('Legacy gear layout: not loaded (' .. tostring(err) .. ')')
  return
end
local ok, L = pcall(chunk)
if not ok or type(L) ~= 'table' then
  print('Legacy gear layout: not loaded (' .. tostring(L) .. ')')
  return
end
local registered, why = pcall(L.register)
if not registered then
  print('Legacy gear layout: not started (' .. tostring(why) .. ')')
  return
end
rawset(_G, 'IvaliceLegacyGearLayout', L)
