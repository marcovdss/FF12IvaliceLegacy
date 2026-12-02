-- MP economy: a cast's MP returns are capped at RETURN_SHARE of what the game actually charged for it.
-- CAP is 1 (no surcharge); DIVISOR and CAP stay because the co-op menu reads them.
local M = {version = '0.3.0'}

M.MAGICK_CATEGORY = 1      -- battle menu category of Magicks (Technicks 2, items 3, Quickenings 6, Espers 5)
M.DIVISOR = 30             -- kept for the co-op menu's settings record (it is read, not used here)
M.CAP = 1                  -- the most a spell can cost, as a multiple of what the game charges: 1, no surcharge
M.RETURN_SHARE = 0.5       -- the most one cast can give back as MP, as a share of what it cost

-- Augment bits (Forge classes/getAugments.lua) of the native MP-cost rule.
M.AUGMENTS = {offering = 32, parsimony = 36, spellspring = 51, channeling3 = 91, channeling2 = 92, channeling1 = 93}
M.CHANNELING = {'channeling3', 'channeling2', 'channeling1'}

-- The game does these steps in float32; rounding to float32 keeps every cost identical to the native one
-- (30 MP with 50% Channeling is 14 natively, 15 in double precision).
local f32 = function(x) return x end
if type(string.pack) == 'function' then
  f32 = function(x) return (string.unpack('<f', string.pack('<f', x))) end
end
local function trunc(x) return x >= 0 and math.floor(x) or math.ceil(x) end

-- The MP the game charges for a listed cost. `has(name)` tells whether the caster has that augment; `param(bit)` is the
-- augment table's parameter for that augment bit. Offering pays in gil and Spellspring is free: both are 0 MP.
function M.paid(cost, has, param)
  if type(cost) ~= 'number' or cost <= 0 then return 0 end
  if type(has) ~= 'function' then return cost end
  if has('offering') then return 0 end
  local reduction = 0
  for _, name in ipairs(M.CHANNELING) do
    if has(name) then
      local p = type(param) == 'function' and param(M.AUGMENTS[name]) or 0
      if type(p) == 'number' then reduction = reduction + p end
    end
  end
  local amount = trunc(f32(cost - f32(f32(cost / 100) * reduction)))
  if has('spellspring') then return 0 end
  if has('parsimony') then amount = trunc(amount / 2) end
  return math.max(0, amount)
end

-- An augment reader over Forge unit views (formula.caster.augments, keep.permanentAugments, keep.temporaryAugments):
-- an augment counts when any view has it. Parameters come from battle pack section 58, as Forge's own functions read.
function M.reader(views)
  local function has(name)
    for _, view in ipairs(views or {}) do
      local ok, v = pcall(function() return view[name] end)
      if ok and v == 1 then return true end
    end
    return false
  end
  local function param(bit)
    local ok, v = pcall(function() return bpack.section58[bit].parameter end)
    return ok and type(v) == 'number' and v or 0
  end
  return has, param
end

-- The multiple of the listed cost a caster with this Magick pays.
function M.factor(magick)
  if type(magick) ~= 'number' or magick <= M.DIVISOR then return 1 end
  return math.min(M.CAP, magick / M.DIVISOR)
end

-- Total MP a cast costs a caster with this Magick, from what the game charged (`paid`, default the listed cost).
function M.total(cost, magick, paid)
  local base = paid or cost
  if type(base) ~= 'number' or base <= 0 then return 0 end
  return math.floor(base * M.factor(magick) + 0.5)
end

-- MP charged on top of what the game charged.
function M.surcharge(cost, magick, paid)
  local base = paid or cost
  if type(base) ~= 'number' or base <= 0 then return 0 end
  return M.total(cost, magick, base) - base
end

-- The most MP one cast may hand back.
function M.returnCap(cost, magick, paid)
  return math.floor(M.total(cost, magick, paid) * M.RETURN_SHARE)
end

-- Is this action record a Magick the economy prices?
function M.priced(record)
  return type(record) == 'table' and record.category == M.MAGICK_CATEGORY and type(record.mpOrMistCost) == 'number'
    and record.mpOrMistCost > 0
end

return M
