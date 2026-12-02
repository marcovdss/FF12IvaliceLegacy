-- Loader entry for scripts/IvaliceLegacy/number_colors.lua.
local chunk, err = loadfile('scripts/IvaliceLegacy/number_colors.lua', 't', _ENV)
if not chunk then
  print('Legacy numbers: not loaded (' .. tostring(err) .. ')')
  return
end
local ok, N = pcall(chunk)
if not ok or type(N) ~= 'table' then
  print('Legacy numbers: not loaded (' .. tostring(N) .. ')')
  return
end
local started, why = pcall(N.register)
if not started then print('Legacy numbers: not started (' .. tostring(why) .. ')') end
rawset(_G, 'IvaliceLegacyNumberColors', N)
