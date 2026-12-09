-- Dino Jump (API 2). Ported from the native game/arcade.cpp (same author,
-- originally from msu2-mini/games, released under this repo's Apache-2.0).
-- A down: start / jump (hold for the full arc)   B click: pause / resume
-- B held 1 s: exit (system). Physics runs in fixed 1/30 s steps fed by real
-- elapsed time, so the game speed does not depend on the frame rate.
local W, H = 128, 128
local GROUND, DX = 105, 18
local STEP = 1000 / 30
local MAX_THINGS = 18

local rgb = gfx.rgb
local fr, fc, ft, hl, vl, px, ln, tx = gfx.fill_rect, gfx.fill_circle, gfx.fill_tri, gfx.hline, gfx.vline,
  gfx.pixel, gfx.line, gfx.text
local floor, min, sin, random = math.floor, math.min, math.sin, math.random

local K = {
  black = rgb(5, 7, 18), panel = rgb(18, 25, 46), white = rgb(245, 245, 250), muted = rgb(174, 190, 215),
  gold = rgb(255, 211, 82), red = rgb(245, 88, 76), green = rgb(120, 205, 95), gdark = rgb(27, 65, 39),
  hit = rgb(174, 90, 70), plate = rgb(255, 165, 60), belly = rgb(210, 240, 165), cheek = rgb(255, 140, 150),
  leg = rgb(80, 160, 70), sky0 = rgb(28, 26, 70), sky1 = rgb(255, 190, 120), star = rgb(205, 200, 230),
  sun0 = rgb(255, 200, 120), sun1 = rgb(255, 228, 150), ridge0 = rgb(84, 50, 100), ridge1 = rgb(72, 43, 91),
  rim = rgb(210, 155, 95), dirt = rgb(140, 90, 55), dirt2 = rgb(172, 118, 70), speck0 = rgb(105, 65, 40),
  speck1 = rgb(176, 126, 86), rock0 = rgb(58, 47, 48), rock1 = rgb(147, 126, 116), rock2 = rgb(203, 184, 166),
  rock3 = rgb(93, 74, 70), rock4 = rgb(185, 165, 150), bush0 = rgb(20, 60, 30), bush1 = rgb(60, 150, 70),
  bush2 = rgb(135, 210, 95), post0 = rgb(70, 40, 35), post1 = rgb(170, 120, 95), post2 = rgb(190, 140, 110),
  post3 = rgb(205, 160, 125), post4 = rgb(140, 95, 75), pit0 = rgb(40, 16, 22), pit1 = rgb(225, 80, 30),
  pit2 = rgb(255, 205, 70), egg0 = rgb(150, 110, 60), egg1 = rgb(250, 235, 190), egg2 = rgb(255, 255, 240),
  egg3 = rgb(110, 190, 220), edge = rgb(67, 76, 106),
}

local scene = "ready"   -- ready / play / pause / over
local age, acc, anim, frame = 0, 0, 0, 0
local hi = 0
local y, vy, air, speed, score, dist, next_spawn, eggs, jump_buf, ticks
local things = {}

-- LED output follows state changes; native effects do not run Lua each frame.
local led_scene, led_hundred = nil, 0
local function scene_lights()
  if not led then return end
  if scene ~= led_scene then
    if scene == "ready" then led.breathe(255,140,0,2000)
    elseif scene == "play" then led.stop(); led.clear()
    elseif scene == "pause" then led.breathe(20,80,255,2000)
    elseif scene == "over" then led.flash(255,0,0,2)
    end
    led_scene = scene
  end
  local hundred = floor(score / 100)
  if scene == "play" and hundred > led_hundred then led.flash(255,140,0,1) end
  led_hundred = hundred
end

local function reset()
  y, vy, air = GROUND, 0, false
  speed, score, dist, next_spawn, eggs, jump_buf, ticks = 2.2, 0, 0, 86, 0, 0, 0
  things = {}
end
reset()

local function centered(s, ty, c, size)
  size = size or 1
  tx(s, (W - #s * 6 * size) // 2, ty, c, size)
end

local function add(k, x, ty, w, h)
  if #things < MAX_THINGS then things[#things + 1] = { k = k, x = x, y = ty, w = w, h = h } end
end

local function spawn()
  local pool = { "rock", "bush" }
  if score >= 30 then pool[#pool + 1] = "boulder" end
  if score >= 60 then pool[#pool + 1] = "pit" end
  if score >= 90 then pool[#pool + 1] = "post" end
  if score >= 220 then pool[#pool + 1] = "pair" end
  local k = pool[random(#pool)]
  local w, h = 10, 8
  if k == "boulder" then w, h = 14, 8
  elseif k == "bush" then w, h = 10, 11
  elseif k == "post" then w, h = 8, 17
  elseif k == "pair" then w, h = 23, 9
  elseif k == "pit" then w, h = random(13, 18), 0 end
  add(k, W + 4, GROUND - h, w, h)
  if random(0, 99) < 35 then add("egg", W + w + random(22, 40), random(47, 75), 7, 8) end
  local full_air = 2 * 5.2 / 0.42
  local gap = speed * full_air * 0.55 + 27 + w
  local variation = 38 - min(22, score / 12)
  next_spawn = gap + random(0, floor(variation) - 1)
end

local function over_pit()
  for i = 1, #things do
    local t = things[i]
    if t.k == "pit" and t.x + 1 <= DX + 6 and DX + 13 <= t.x + t.w - 1 then return true end
  end
  return false
end

local function game_over()
  scene, age = "over", 0
  local s = floor(score)
  sys.log(string.format("over score=%d eggs=%d best=%d", s, eggs, math.max(s, hi)))
  if s > hi then
    hi = s
    store.set("hi", hi)
    store.save()   -- may be throttled; the exit save writes it anyway
  end
end

local function collide()
  local top, left, right, bot = y - 15, DX + 4, DX + 16, y - 1
  for i = #things, 1, -1 do
    local t = things[i]
    if t.k ~= "pit" then
      local egg = t.k == "egg"
      local inset = egg and 0 or (t.k == "post" and 1 or 2)
      local tx0, tx1 = t.x + inset, t.x + t.w - inset
      local ty0, ty1 = t.y + (egg and 0 or 2), t.y + t.h
      if left < tx1 and tx0 < right and top < ty1 and ty0 < bot then
        if egg then
          table.remove(things, i)
          eggs, score = eggs + 1, score + 25
          if led then led.flash(0,255,60,1) end
        else
          vy = -2.5
          game_over()
          return
        end
      end
    end
  end
end

local function tick()
  ticks = ticks + 1
  speed = min(4.6, 2.2 + ticks / 30 * 0.035)
  dist = dist + speed
  score = score + speed / 6
  for i = #things, 1, -1 do
    local t = things[i]
    t.x = t.x - speed
    if t.x + t.w < -4 then table.remove(things, i) end
  end
  next_spawn = next_spawn - speed
  if next_spawn <= 0 then spawn() end
  if not air and jump_buf > 0 then
    vy, air, jump_buf = -5.2, true, 0
  elseif jump_buf > 0 then
    jump_buf = jump_buf - 1
  end
  if air then
    -- Releasing A shortens the jump; holding it keeps the full arc.
    if not input.held("a") and vy < -3 then vy = -3 end
    vy = vy + 0.42
    y = y + vy
    if y >= GROUND then
      if not over_pit() then
        y, vy, air = GROUND, 0, false
      elseif y > GROUND + 3 then
        game_over()
        return
      end
    end
  elseif over_pit() then
    game_over()
    return
  end
  collide()
end

local function start()
  reset()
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
  if scene ~= "play" then scene_lights(); return end
  acc = acc + dt
  local n = 0
  while acc >= STEP and scene == "play" and n < 6 do
    acc = acc - STEP
    tick()
    n = n + 1
  end
  if n == 6 then acc = 0 end   -- far behind (e.g. after an overlay): drop, do not fast-forward
  scene_lights()
end

function on_key(key, kind)
  if key == "a" and kind == "down" then
    if scene == "ready" then start()
    elseif scene == "pause" then scene, acc = "play", 0
    elseif scene == "over" then if age >= 450 then start() end
    else jump_buf = 5 end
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
local function rock(x, ty, w, h)
  fc(x + w // 2, ty + h - 2, h // 2 + 1, K.rock0)
  fc(x + w // 2, ty + h - 3, h // 2, K.rock1)
  hl(x + 2, ty + 2, 3, K.rock2)
  px(x + w - 3, ty + h - 3, K.rock3)
end

local function dino(x, ty, airborne, hurt)
  local body = hurt and K.hit or K.green
  ft(x + 1, ty + 10, x + 7, ty + 8, x + 5, ty + 15, K.gdark)
  ft(x + 2, ty + 10, x + 6, ty + 9, x + 5, ty + 13, body)
  fc(x + 9, ty + 10, 7, K.gdark)
  fc(x + 9, ty + 10, 6, body)
  fr(x + 11, ty + 5, 6, 8, body)
  fc(x + 15, ty + 6, 5, K.gdark)
  fc(x + 15, ty + 6, 4, body)
  fr(x + 12, ty + 3, 4, 5, body)
  ft(x + 4, ty + 7, x + 7, ty + 7, x + 6, ty + 3, K.plate)
  ft(x + 8, ty + 5, x + 11, ty + 6, x + 10, ty + 2, K.plate)
  ft(x + 12, ty + 5, x + 14, ty + 5, x + 13, ty + 2, K.plate)
  hl(x + 7, ty + 12, 6, K.belly)
  hl(x + 9, ty + 11, 4, K.belly)
  px(x + 17, ty + 8, K.cheek)
  local leg = (frame // 4) % 2 == 1
  if airborne then
    fr(x + 6, ty + 14, 2, 3, K.leg)
    fr(x + 11, ty + 14, 2, 3, body)
  else
    fr(x + (leg and 6 or 5), ty + 14, 2, leg and 2 or 4, K.leg)
    fr(x + (leg and 10 or 11), ty + 14, 2, leg and 4 or 3, body)
  end
  if hurt then
    ln(x + 13, ty + 4, x + 16, ty + 7, K.black)
    ln(x + 16, ty + 4, x + 13, ty + 7, K.black)
  else
    fr(x + 14, ty + 4, 2, 2, K.white)
    px(x + 15, ty + 4, K.black)
  end
end

local function thing(t)
  local x, ty, k = floor(t.x), floor(t.y), t.k
  if k == "rock" then rock(x, ty, t.w, t.h)
  elseif k == "boulder" then
    rock(x, ty, t.w, t.h)
    hl(x + 8, ty + 4, 3, K.rock4)
  elseif k == "bush" then
    fc(x + 5, ty + 8, 5, K.bush0)
    fc(x + 5, ty + 7, 4, K.bush1)
    ft(x + 1, ty + 7, x + 4, ty + 7, x + 2, ty + 2, K.bush1)
    ft(x + 5, ty + 5, x + 8, ty + 5, x + 7, ty, K.bush1)
    px(x + 5, ty + 3, K.bush2)
  elseif k == "post" then
    fr(x, ty, t.w, t.h, K.post0)
    fr(x + 2, ty + 3, t.w - 4, t.h - 3, K.post1)
    fc(x + t.w // 2, ty + 2, 4, K.post2)
    vl(x + 2, ty + 4, t.h - 5, K.post3)
    for yy = ty + 7, ty + t.h - 2, 4 do hl(x + 2, yy, t.w - 4, K.post4) end
  elseif k == "pair" then
    rock(x, ty, 10, t.h)
    rock(x + 13, ty, 10, t.h)
  elseif k == "pit" then
    fr(x, GROUND, t.w, H - GROUND, K.pit0)
    fr(x + 1, H - 6, t.w - 2, 6, K.pit1)
    for p = x + 2, x + t.w - 3, 4 do
      if (p + frame // 3) % 4 < 2 then px(p, H - 6, K.pit2) end
    end
  elseif k == "egg" then
    local b = floor(1.2 * sin(frame / 6 + t.x / 9) + 0.5)
    fc(x + 3, ty + 4 + b, 4, K.egg0)
    fc(x + 3, ty + 4 + b, 3, K.egg1)
    px(x + 2, ty + 2 + b, K.egg2)
    px(x + 4, ty + 5 + b, K.egg3)
  end
end

local STARS = { 8, 10, 25, 22, 46, 7, 72, 16, 89, 9, 117, 20, 35, 31 }

local function world()
  gfx.vgradient(0, 0, W, H, K.sky0, K.sky1, 8)
  for i = 1, #STARS, 2 do px(STARS[i], STARS[i + 1], K.star) end
  fc(96, 61, 12, K.sun0)
  fc(96, 61, 9, K.sun1)
  local shift = floor(dist / 7) % 80
  ft(-30 - shift, GROUND, 35 - shift, 61, 99 - shift, GROUND, K.ridge0)
  ft(35 - shift, GROUND, 92 - shift, 72, 154 - shift, GROUND, K.ridge1)
  ft(94 - shift, GROUND, 149 - shift, 66, 201 - shift, GROUND, K.ridge0)
  hl(0, GROUND, W, K.rim)
  fr(0, GROUND + 1, W, H - GROUND - 1, K.dirt)
  hl(0, GROUND + 2, W, K.dirt2)
  local d = floor(dist)
  for x = 0, W - 1 do
    local w = x + d
    if (w * 17) % 37 == 0 then px(x, 115 + w % 9, K.speck0) end
    if (w * 11) % 53 == 0 then px(x, 121 - w % 7, K.speck1) end
  end
  for i = 1, #things do thing(things[i]) end
  if scene ~= "over" or y < H then dino(DX, floor(y) - 18, air, scene == "over") end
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
  centered("A:JUMP  B:PAUSE", 118, K.muted)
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
    centered("DINO JUMP", 38, K.gold, 2)
    centered(string.format("BEST %04d", hi), 60, K.white)
    centered("HOLD A = HIGHER", 72, K.muted)
    centered("A:START  HOLD B:EXIT", 82, K.gold)
  elseif scene == "pause" then
    panel(43, 43, K.gold)
    centered("PAUSED", 52, K.white, 2)
    centered("A/B:RESUME", 70, K.muted)
  elseif scene == "over" then
    panel(34, 68, K.red)
    centered("GAME OVER", 40, K.red, 2)
    centered(string.format("SCORE %05d", floor(score)), 62, K.white)
    centered(string.format("EGGS %02d  BEST %04d", eggs, hi), 75, K.muted)
    centered("A:AGAIN  HOLD B:EXIT", 88, age >= 450 and K.gold or K.edge)
  end
end
