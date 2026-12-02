-- MP economy parameters (version, DIVISOR and CAP x100) for the co-op battle menus, read from mp_economy.lua.
-- Without the file, or with values the settings record cannot carry, the menus show the game's own costs.
local M = {}

M.PATH = 'scripts/IvaliceLegacy/mp_economy.lua'

local function byte(v)
  v = tonumber(v)
  if v == nil or v ~= math.floor(v) or v < 0 or v > 255 then return nil end
  return math.tointeger(v)
end

local function x100(v, lo, hi)
  if type(v) ~= 'number' or v ~= v then return nil end
  local n = math.floor(v * 100 + 0.5)
  if n < lo or n > hi then return nil end
  return math.tointeger(n)
end

-- The economy module's table -> {major, minor, patch, divisor, cap} (x100), or nil.
function M.params(E)
  if type(E) ~= 'table' or type(E.version) ~= 'string' then return nil end
  local a, b, c = E.version:match('^(%d+)%.(%d+)%.(%d+)$')
  local major, minor, patch = byte(a), byte(b), byte(c)
  local divisor, cap = x100(E.DIVISOR, 100, 25500), x100(E.CAP, 100, 1600)
  if not (major and minor and patch and divisor and cap) then return nil end
  return {major = major, minor = minor, patch = patch, divisor = divisor, cap = cap}
end

-- store.create's `economy` provider: reads the file once and returns the same table every time; nil on failure.
function M.provider(loader, env)
  local done, found = false, nil
  return function()
    if not done then
      done = true
      local ok, value = pcall(function()
        local chunk = (loader or loadfile)(M.PATH, 't', env)
        if not chunk then return nil end
        return M.params(chunk())
      end)
      found = ok and value or nil
    end
    return found
  end
end

return M
