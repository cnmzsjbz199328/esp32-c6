local frames = 0
function update(dt)
  frames = frames + 1
  if frames == 5 then local t = nil; return t.field end
end
function draw() gfx.clear(0) end
