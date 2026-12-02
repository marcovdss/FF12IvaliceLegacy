-- Ordinary foe tint: rgb = L(1 + w), L, L(1 - w), L = 1 +- U(0.02, 0.04), w = U(-0.012, 0.012). Writes foe.color
-- only, and never over a colour the foe already has.
local T = {version = '0.1.0'}

T.BRIGHT_LOW, T.BRIGHT_HIGH = 0.02, 0.04
T.LEAN = 0.012
T.NEUTRAL = 0.005

-- uniform(lo, hi) -> number; sign() -> 1 or -1
function T.roll(uniform, sign)
  local level = 1 + sign() * uniform(T.BRIGHT_LOW, T.BRIGHT_HIGH)
  local lean = uniform(-T.LEAN, T.LEAN)
  return level * (1 + lean), level, level * (1 - lean)
end

function T.neutral(color)
  return math.abs(color.r - 1) <= T.NEUTRAL and math.abs(color.g - 1) <= T.NEUTRAL
    and math.abs(color.b - 1) <= T.NEUTRAL
end

-- true when the colour was written
function T.apply(foe, uniform, sign)
  local color = foe.color
  if not color or not T.neutral(color) then return false end
  local r, g, b = T.roll(uniform, sign)
  color.r, color.g, color.b = r, g, b
  return true
end

return T
