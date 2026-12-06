-- Counter: the smallest useful C6 Desk app (API 1).
-- A click: +1   A hold: reset   B click: -1   B hold 1 s: exit (system)
local count, best, flash = 0, 0, 0
local BG, CARD, HI = gfx.rgb(10, 12, 30), gfx.rgb(30, 40, 80), gfx.rgb(60, 95, 170)
local WHITE, GOLD, MUTED = gfx.rgb(255, 255, 255), gfx.rgb(255, 210, 80), gfx.rgb(150, 160, 190)

function init()
  count = store.get("count", 0)
  best = store.get("best", 0)
end

local function changed()
  if count > best then best = count end
  flash = 160
  if led then
    led.clear()
    for i = 0, (count % 8) do led.set(i, 0, 20, 60) end
  end
end

function on_key(key, kind)
  if key == "a" and kind == "click" then count = count + 1; changed()
  elseif key == "a" and kind == "long" then count = 0; changed()
  elseif key == "b" and kind == "click" then
    if count > 0 then count = count - 1 end
    changed()
  end
end

function update(dt)
  if flash > 0 then flash = flash - dt end
end

function draw()
  gfx.clear(BG)
  gfx.text("COUNTER", 22, 6, GOLD, 2)
  gfx.fill_round_rect(14, 30, 100, 50, 8, flash > 0 and HI or CARD)
  local s = tostring(count)
  local size = #s > 4 and 2 or 4
  local w = gfx.text_width(s, size)
  gfx.text(s, 64 - w // 2, 55 - 4 * size, WHITE, size)
  gfx.text("BEST " .. best, 64 - gfx.text_width("BEST " .. best) // 2, 88, MUTED)
  gfx.text("A +1  B -1", 34, 104, MUTED)
  gfx.text("HOLD B: EXIT", 28, 116, MUTED)
end

function on_exit()
  store.set("count", count)
  store.set("best", best)
  if led then led.clear() end
end
