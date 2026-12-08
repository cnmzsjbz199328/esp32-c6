-- legal but heavy: ~150 ms of work per frame, under the 250 ms budget
function update(dt)
  local t0 = sys.millis()
  local x = 0
  while sys.millis() - t0 < 150 do x = x + 1 end
end
function draw() gfx.clear(gfx.rgb(40, 0, 0)) gfx.text("BUSY", 40, 60, 65535, 2) end
