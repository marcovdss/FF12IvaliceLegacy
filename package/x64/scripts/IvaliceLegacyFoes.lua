-- Enemy layer loader: waits for Instanced Foes' ready flag, then loads foe_layer and its modules.
-- Dynamic Bosses' settings file and kind list are only read.
local chunk, err = loadfile('scripts/IvaliceLegacy/foe_layer.lua', 't', _ENV)
if not chunk then
  print('Legacy foes: not loaded (' .. tostring(err) .. ')')
  return
end
local ok, L = pcall(chunk)
if not ok or type(L) ~= 'table' then
  print('Legacy foes: not loaded (' .. tostring(L) .. ')')
  return
end
local registered, why = pcall(L.register)
if not registered then
  print('Legacy foes: not started (' .. tostring(why) .. ')')
  return
end
rawset(_G, 'IvaliceLegacyFoes', L)
