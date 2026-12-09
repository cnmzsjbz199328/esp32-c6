-- Airplane (API 2). Ported from the native game/arcade.cpp (same author,
-- originally from msu2-mini/games, released under this repo's Apache-2.0).
-- Hold A: climb, release: dive   B click: pause / resume   B held 1 s: exit (system)
-- Physics runs in fixed 1/30 s steps fed by real elapsed time.
local W, H = 128, 128
local PX = 20
local STEP = 1000 / 30
local MAX_THINGS = 18
local NSPARK = 20

local rgb = gfx.rgb
local fr, fc, ft, hl, vl, px, ln, tx = gfx.fill_rect, gfx.fill_circle, gfx.fill_tri, gfx.hline, gfx.vline,
  gfx.pixel, gfx.line, gfx.text
local floor, min, max, sin, cos, abs, random = math.floor, math.min, math.max, math.sin, math.cos, math.abs,
  math.random

local K = {
  black = rgb(5, 7, 18), panel = rgb(18, 25, 46), white = rgb(245, 245, 250), muted = rgb(174, 190, 215),
  gold = rgb(255, 211, 82), red = rgb(245, 88, 76), edge = rgb(67, 76, 106), hint = rgb(110, 120, 160),
  sky0 = rgb(120, 170, 235), sky1 = rgb(215, 235, 250), cloud = rgb(65, 70, 100), cloud_rim = rgb(190, 196, 220),
  forest = rgb(36, 93, 54), forest_rim = rgb(150, 215, 100), tree = rgb(74, 145, 66),
  outline = rgb(40, 30, 45), body = rgb(230, 60, 55), body_dark = rgb(160, 35, 40), body_light = rgb(255, 130, 110),
  glass = rgb(120, 210, 255), wing = rgb(245, 245, 250), wing_dark = rgb(180, 185, 200), prop = rgb(70, 70, 85),
  bal0 = rgb(70, 30, 35), bal1 = rgb(240, 80, 70), bal2 = rgb(255, 220, 90), bal3 = rgb(255, 250, 240),
  basket = rgb(150, 100, 60), bird = rgb(45, 40, 60), beak = rgb(240, 180, 60), coin0 = rgb(200, 130, 20),
  coin1 = rgb(255, 205, 50), coin2 = rgb(255, 245, 170), spike0 = rgb(104, 58, 65), spike1 = rgb(222, 106, 91),
  spark0 = rgb(255, 205, 75), spark1 = rgb(245, 88, 55),
}

-- ---------------------------------------------------------------- valley
-- Profile per integer world x in a fixed 256-slot ring (the valley is a pure
-- function of x, so slots never need clearing; drawing and collision share it).
local N = 256
local RW, VT, VB, VBASE, TREE = {}, {}, {}, {}, {}
for i = 1, N do RW[i], VT[i], VB[i], VBASE[i], TREE[i] = -1, 0, 0, 0, 0 end

local function clamp(v, lo, hi) return v < lo and lo or (v > hi and hi or v) end
local function round(v) return floor(v + 0.5) end

local function tree_height(wx)
  wx = max(0, wx)
  local seg, loc = wx // 9, wx % 9
  local peak = 2 + (seg * 7) % 4
  local d = abs(loc - 4)
  return peak > d and peak - d or 0
end

local function profile(wx)
  local i = wx % N + 1
  if RW[i] == wx then return VT[i], VB[i] end
  local center = 64 + 12 * sin(wx * 0.010) + 8 * sin(wx * 0.026 + 1.2)
  local gap = max(42, 84 - max(0, wx) * 0.010)
  local puff = 1.5 + 1.5 * sin(wx / 5) * cos(wx / 13)
  local base = center + gap * 0.5
  local th = tree_height(wx)
  local t = clamp(round(center - gap * 0.5 + puff), 12, 109)
  local b = clamp(round(base - th), 18, 124)
  RW[i], VT[i], VB[i], VBASE[i], TREE[i] = wx, t, b, floor(base), th
  return t, b
end

local function center_at(wx)
  return 64 + 12 * sin(wx * 0.010) + 8 * sin(wx * 0.026 + 1.2)
end

-- ---------------------------------------------------------------- state
local scene = "ready"   -- ready / play / pause / crash / over
local age, acc, anim, frame = 0, 0, 0, 0
local hi = 0
local y, vy, speed, score, dist, next_thing, coins, ticks, ready, ready_ticks
local things, sparks = {}, {}

-- LED output follows state changes; native effects do not run Lua each frame.
local led_scene, led_hundred = nil, 0
local led_risk = 0
local function scene_lights()
  if not led then return end
  if scene ~= led_scene then
    led_risk = 0
    if scene == "ready" then led.breathe(255,140,0,2000)
    elseif scene == "play" then led.stop(); led.clear()
    elseif scene == "pause" then led.breathe(20,80,255,2000)
    elseif scene == "crash" then led.clear(); led.flash(255,0,0,3)
    end
    led_scene = scene
  end
end

local function reset(held)
  y, vy, speed, score, dist, next_thing, coins, ticks = 61, 0, 1.9, 0, 0, 180, 0, 0
  ready, ready_ticks = not held, 0
  things, sparks = {}, {}
end
reset(false)

local function centered(s, ty, c, size)
  size = size or 1
  tx(s, (W - #s * 6 * size) // 2, ty, c, size)
end

local function add(k, x, ty, w, h, from_top)
  if #things < MAX_THINGS then
    things[#things + 1] = { k = k, x = x, y = ty, base = ty, phase = random(0, 59), w = w, h = h, top = from_top }
  end
end

local function spawn()
  local x = W + 6
  local wx = floor(dist + x)
  local top, bottom = profile(wx)
  local roll = random(0, 99)
  if dist > 550 and roll < 24 then
    add("balloon", x, random(0, 1) == 0 and top + 5 or bottom - 19, 11, 15)
  elseif dist > 1100 and roll < 47 then
    add("bird", x, random(top + 8, max(top + 8, bottom - 11)), 9, 6)
  elseif dist > 800 and roll < 67 then
    add("spike", x, 0, 16, random(9, 16), random(0, 1) == 0)
  else
    for i = 0, random(3, 5) - 1 do
      add("coin", x + i * 11, center_at(wx + i * 11) - 4, 7, 8)
    end
  end
  next_thing = random(78, 141)
end

local function save_hi()
  local s = floor(score)
  sys.log(string.format("over score=%d coins=%d best=%d", s, coins, max(s, hi)))
  if s > hi then
    hi = s
    store.set("hi", hi)
    store.save()   -- may be throttled; the exit save writes it anyway
  end
end

local function crash()
  if scene ~= "play" then return end
  save_hi()
  scene, age = "crash", 0
  for i = 1, NSPARK do
    local a, v = random(0, 627) / 100, random(5, 23) / 10
    sparks[i] = { x = PX + 10, y = y + 6, vx = cos(a) * v, vy = sin(a) * v, life = random(12, 23) }
  end
end

local function collide()
  local y0, y1 = y + 4, y + 10
  for x = PX + 3, PX + 16, 3 do
    local top, bottom = profile(floor(dist + x))
    if y0 < top or y1 > bottom then crash() return end
  end
  for i = #things, 1, -1 do
    local t = things[i]
    if t.k == "spike" then
      if PX + 3 < t.x + t.w and t.x < PX + 16 then
        local top, bottom = profile(floor(dist + t.x + t.w / 2))
        if (t.top and y0 < top + t.h) or (not t.top and y1 > bottom - t.h) then crash() return end
      end
    else
      local coin = t.k == "coin"
      local l, r = coin and PX + 1 or PX + 3, coin and PX + 19 or PX + 16
      local tp, bt = coin and y + 1 or y + 4, coin and y + 12 or y + 10
      local inset = coin and 0 or 1
      if l < t.x + t.w - inset and t.x + inset < r and tp < t.y + t.h - inset and t.y + inset < bt then
        if coin then
          table.remove(things, i)
          coins, score = coins + 1, score + 10
          if led then led.flash(255,140,0,1) end
        else
          crash()
          return
        end
      end
    end
  end
end

local function danger_lights()
  if not led then return end
  if scene ~= "play" then led_risk = 0; return end
  local up, down = 999, 999
  for x = PX + 3, PX + 16, 3 do
    local top, bottom = profile(floor(dist + x))
    up, down = min(up,y+4-top), min(down,bottom-y-10)
  end
  local gap = min(up,down)
  local side = up <= down and 1 or -1
  local band = gap < 12 and min(4,max(1,floor((12-gap)/3)+1)) or 0
  local key = side * band
  if key == led_risk then return end
  led_risk = key
  led.clear()
  if band > 0 then
    local level = ({18,40,65,90})[band]
    if side == 1 then
      led.set(7,level,0,0); led.set(0,level,0,0); led.set(1,level,0,0)
    else
      led.set(3,level,0,0); led.set(4,level,0,0); led.set(5,level,0,0)
    end
  end
end

local function tick()
  ticks = ticks + 1
  speed = min(2.9, 1.9 + ticks / 30 * 0.02)
  dist = dist + speed
  score = score + speed / 6
  local held = input.held("a")
  if ready then
    ready_ticks = ready_ticks + 1
    vy = 0
    if held or ready_ticks > 45 then ready = false end
  else
    local target = held and -1.8 or 1.5
    vy = vy + (target - vy) * 0.15
    y = y + vy
  end
  for i = #things, 1, -1 do
    local t = things[i]
    t.phase = t.phase + 1
    t.x = t.x - speed - (t.k == "bird" and 0.9 or 0)
    if t.k == "bird" then t.y = t.base + 2 * sin(t.phase / 5)
    elseif t.k == "balloon" then t.y = t.base + 2.5 * sin(t.phase / 18) end
    if t.x + t.w < -2 then table.remove(things, i) end
  end
  next_thing = next_thing - speed
  if next_thing <= 0 then spawn() end
  collide()
end

local function tick_crash()
  for i = 1, #sparks do
    local p = sparks[i]
    if p.life > 0 then
      p.x, p.y, p.vy, p.life = p.x + p.vx, p.y + p.vy, p.vy + 0.12, p.life - 1
    end
  end
end

local function start()
  reset(input.held("a"))
  scene, age, acc = "play", 0, 0
end

-- ---------------------------------------------------------------- callbacks
function init()
  hi = store.get("hi", 0)
  if type(hi) ~= "number" then hi = 0 end
  sys.log("best " .. hi)
  scene_lights()
end

function update(dt)
  collectgarbage("step", 0)   -- small incremental step each frame instead of rare big cycles
  age = age + dt
  anim = anim + dt
  frame = floor(anim / STEP)
  if scene ~= "play" and scene ~= "crash" then scene_lights(); return end
  acc = acc + dt
  local n = 0
  while acc >= STEP and n < 6 do
    acc = acc - STEP
    n = n + 1
    if scene == "play" then tick()
    elseif scene == "crash" then
      tick_crash()
      if age >= 650 then scene, age = "over", 0 end
    else break end
  end
  if n == 6 then acc = 0 end   -- far behind (e.g. after an overlay): drop, do not fast-forward
  scene_lights()
  danger_lights()
end

function on_key(key, kind)
  if key == "a" and kind == "down" then
    if scene == "ready" then start()
    elseif scene == "pause" then scene, acc = "play", 0
    elseif scene == "over" and age >= 450 then start() end
  elseif key == "b" and kind == "click" then
    if scene == "play" then scene = "pause"
    elseif scene == "pause" then scene, acc = "play", 0 end
  end
  scene_lights()
end

function on_pause()
  if scene == "play" then scene = "pause" end
  scene_lights()
end

function on_exit()
  store.set("hi", hi)
end

-- ---------------------------------------------------------------- drawing
local function plane(x, py, v)
  local yy = py + (v < -0.7 and -1 or (v > 0.7 and 1 or 0))
  ft(x, yy + 2, x + 5, yy + 5, x + 1, yy + 9, K.outline)
  ft(x + 1, yy + 2, x + 4, yy + 5, x + 2, yy + 8, K.body)
  fr(x + 3, yy + 4, 15, 6, K.outline)
  gfx.fill_round_rect(x + 4, yy + 5, 13, 4, 2, K.body)   -- native had radius/colour swapped
  ft(x + 7, yy + 8, x + 14, yy + 8, x + 11, yy + 12, K.outline)
  ft(x + 8, yy + 8, x + 13, yy + 8, x + 11, yy + 10, K.body_dark)
  hl(x + 6, yy + 5, 8, K.body_light)
  fr(x + 10, yy + 3, 4, 3, K.glass)
  fr(x + 7, yy + 7, 7, 2, K.wing)
  hl(x + 7, yy + 9, 7, K.wing_dark)
  px(x + 2, yy + 3, K.body_light)
  if (frame // 2) % 2 == 1 then vl(x + 19, yy + 4, 7, K.prop) else hl(x + 17, yy + 7, 5, K.prop) end
end

local COIN_W = { 6, 4, 2, 4 }

local function thing(t)
  local x, ty, k = floor(t.x), floor(t.y), t.k
  if k == "balloon" then
    fc(x + 5, ty + 5, 6, K.bal0)
    fc(x + 5, ty + 5, 5, K.bal1)
    ft(x + 2, ty + 8, x + 8, ty + 8, x + 5, ty + 12, K.bal1)
    vl(x + 3, ty + 2, 7, K.bal2)
    vl(x + 5, ty + 1, 9, K.bal3)
    fr(x + 4, ty + 13, 3, 2, K.basket)
  elseif k == "bird" then
    if (frame // 4) % 2 == 1 then
      ln(x, ty + 4, x + 4, ty + 1, K.bird)
      ln(x + 4, ty + 1, x + 8, ty + 4, K.bird)
    else
      ln(x, ty + 1, x + 4, ty + 4, K.bird)
      ln(x + 4, ty + 4, x + 8, ty + 1, K.bird)
    end
    px(x + 4, ty + 5, K.beak)
  elseif k == "coin" then
    local w = COIN_W[(frame // 4) % 4 + 1]
    local r = w >= 4 and 3 or 2
    fc(x + 3, ty + 4, r, K.coin0)
    fc(x + 3, ty + 4, r - 1, K.coin1)
    if w >= 4 then vl(x + 3, ty + 2, 4, K.coin2) end
  elseif k == "spike" then
    local top, bottom = profile(floor(dist + x))
    local half = t.w // 2
    if t.top then
      ft(x, top, x + half, top + t.h, x + t.w, top, K.spike0)
      ft(x + 2, top, x + half, top + t.h - 2, x + t.w - 2, top, K.spike1)
    else
      ft(x, bottom, x + half, bottom - t.h, x + t.w, bottom, K.spike0)
      ft(x + 2, bottom, x + half, bottom - t.h + 2, x + t.w - 2, bottom, K.spike1)
    end
  end
end

local function world()
  gfx.vgradient(0, 0, W, H, K.sky0, K.sky1, 8)
  local d = floor(dist)
  for x = 0, W - 1, 2 do
    local top, bottom = profile(d + x)
    fr(x, 0, 2, top, K.cloud)
    fr(x, bottom, 2, H - bottom, K.forest)
    if top > 1 then hl(x, top - 1, 2, K.cloud_rim) end
    if bottom < H - 1 then hl(x, bottom, 2, K.forest_rim) end
  end
  for x = 4, W - 1, 12 do
    local wx = d + x
    profile(wx)
    local slot = wx % N + 1
    local base, h = VBASE[slot], TREE[slot]
    ft(x - 4, base, x, base - h, x + 4, base, K.tree)
  end
  for i = 1, #things do thing(things[i]) end
  if scene ~= "over" then plane(PX, floor(y), vy) end
  for i = 1, #sparks do
    local p = sparks[i]
    if p.life > 0 then fc(p.x, p.y, 1, p.life % 4 >= 2 and K.spark0 or K.spark1) end
  end
end

local hud_hi, hud_score, hud_hi_v, hud_score_v = "", "", -1, -1
local function hud()
  -- Reformat only when a value changes: keeps per-frame garbage near zero.
  local s = floor(score)
  if s ~= hud_score_v then hud_score_v, hud_score = s, string.format("%05d", s) end
  if hi ~= hud_hi_v then hud_hi_v, hud_hi = hi, string.format("HI %04d", hi) end
  fr(0, 0, W, 13, K.black)
  tx(hud_hi, 3, 2, K.muted)
  tx(hud_score, 89, 2, K.white)
  fr(0, 116, W, 12, K.black)
  centered("A:CLIMB  B:PAUSE", 118, K.muted)
end

local function panel(py, ph, edge)
  fr(8, py, 112, ph, K.panel)
  gfx.rect(8, py, 112, ph, edge)
end

function draw()
  world()
  hud()
  if scene == "ready" then
    panel(30, 62, K.gold)
    centered("AIRPLANE", 38, K.gold, 2)
    centered(string.format("BEST %04d", hi), 60, K.white)
    centered("HOLD A = CLIMB", 72, K.muted)
    centered("A:START  HOLD B:EXIT", 82, K.gold)
  elseif scene == "play" and ready then
    fr(27, 44, 74, 28, K.panel)
    gfx.rect(27, 44, 74, 28, K.hint)
    centered("HOLD TO CLIMB", 54, K.gold)
  elseif scene == "pause" then
    panel(43, 43, K.gold)
    centered("PAUSED", 52, K.white, 2)
    centered("A/B:RESUME", 70, K.muted)
  elseif scene == "crash" then
    panel(43, 43, K.red)
    centered("CRASH!", 55, K.red, 2)
  elseif scene == "over" then
    panel(34, 68, K.red)
    centered("GAME OVER", 40, K.red, 2)
    centered(string.format("SCORE %05d", floor(score)), 62, K.white)
    centered(string.format("COINS %02d  BEST %04d", coins, hi), 75, K.muted)
    centered("A:AGAIN  HOLD B:EXIT", 88, age >= 450 and K.gold or K.edge)
  end
end
