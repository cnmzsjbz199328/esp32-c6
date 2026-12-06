-- A-gate benchmark: roughly the heaviest frame of the airplane game
-- (scrolling valley of 64 columns with 3 trig calls each, trees, 18 objects,
-- particles, HUD) plus dinosaur-style physics. Logs its own timings.
local sin, cos, floor = math.sin, math.cos, math.floor
local W, H = 128, 128
local dist, frame = 0, 0
local things = {}
for i = 1, 18 do things[i] = { x = math.random(0, 140), y = math.random(10, 110), k = i % 4 } end
local sparks = {}
for i = 1, 20 do sparks[i] = { x = 64, y = 64, vx = cos(i) * 1.5, vy = sin(i) * 1.5 } end
local sky0, sky1 = gfx.rgb(120, 170, 235), gfx.rgb(215, 235, 250)
local cloud, forest, edge1, edge2 = gfx.rgb(65, 70, 100), gfx.rgb(36, 93, 54), gfx.rgb(190, 196, 220), gfx.rgb(150, 215, 100)
local tree, coin, red, white = gfx.rgb(74, 145, 66), gfx.rgb(255, 205, 50), gfx.rgb(230, 60, 55), gfx.rgb(245, 245, 250)

local function center(x) return 64 + 12 * sin(x * 0.010) + 8 * sin(x * 0.026 + 1.2) end
local function gap(x) return math.max(42, 84 - math.max(0, x) * 0.010) end
local function top(x)
  local puff = 1.5 + 1.5 * sin(x / 5) * cos(x / 13)
  return floor(center(x) - gap(x) * 0.5 + puff + 0.5)
end
local function bottom(x) return floor(center(x) + gap(x) * 0.5 + 0.5) end

local upd_sum, drw_sum, n = 0, 0, 0
function update(dt)
  local t0 = sys.millis()
  frame = frame + 1
  dist = dist + 2.4
  for i = 1, #things do
    local t = things[i]
    t.x = t.x - 2.4
    if t.x < -10 then t.x = 140 end
    t.y = t.y + sin((frame + i) / 5) * 0.5
  end
  for i = 1, #sparks do
    local p = sparks[i]
    p.x, p.y, p.vy = p.x + p.vx, p.y + p.vy, p.vy + 0.12
    if p.y > 128 then p.x, p.y, p.vy = 64, 64, sin(i) * 1.5 end
  end
  -- collision probes like the plane game
  for x = 23, 36, 3 do local _ = top(dist + x) + bottom(dist + x) end
  upd_sum = upd_sum + (sys.millis() - t0)
end

function draw()
  local t0 = sys.millis()
  gfx.vgradient(0, 0, W, H, sky0, sky1, 8)
  for x = 0, W - 1, 2 do
    local wx = dist + x
    local t, b = top(wx), bottom(wx)
    gfx.fill_rect(x, 0, 2, t, cloud)
    gfx.fill_rect(x, b, 2, H - b, forest)
    gfx.hline(x, t - 1, 2, edge1)
    gfx.hline(x, b, 2, edge2)
  end
  for x = 4, W - 1, 12 do
    local b = bottom(dist + x)
    gfx.fill_tri(x - 4, b, x, b - 4, x + 4, b, tree)
  end
  for i = 1, #things do
    local t = things[i]
    if t.k == 0 then gfx.fill_circle(t.x, t.y, 3, coin)
    elseif t.k == 1 then gfx.fill_circle(t.x, t.y, 5, red) gfx.fill_tri(t.x - 3, t.y + 3, t.x + 3, t.y + 3, t.x, t.y + 7, red)
    elseif t.k == 2 then gfx.line(t.x, t.y, t.x + 4, t.y - 3, 0) gfx.line(t.x + 4, t.y - 3, t.x + 8, t.y, 0)
    else gfx.fill_tri(t.x, 0, t.x + 8, 12, t.x + 16, 0, red) end
  end
  for i = 1, #sparks do gfx.fill_circle(sparks[i].x, sparks[i].y, 1, coin) end
  gfx.fill_round_rect(20, 60, 13, 4, 2, red)
  gfx.fill_rect(0, 0, W, 13, 0)
  gfx.text(string.format("HI %04d", 1234), 3, 2, white)
  gfx.text(string.format("%05d", floor(dist / 6)), 89, 2, white)
  drw_sum = drw_sum + (sys.millis() - t0)
  n = n + 1
  if n == 150 then
    print(string.format("bench: update avg %.2f ms, draw avg %.2f ms over %d frames, lua mem %d", upd_sum / n, drw_sum / n, n, (sys.mem())))
    upd_sum, drw_sum, n = 0, 0, 0
  end
end
