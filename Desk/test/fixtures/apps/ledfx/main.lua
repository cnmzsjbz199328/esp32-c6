local step = 1
local names = {"progress", "busy", "breathe", "flash ok", "flash bad", "raw", "off"}
local function show()
  if step == 1 then led.progress(0.5,20,80,255)
  elseif step == 2 then led.busy(20,80,255)
  elseif step == 3 then led.breathe(255,140,0,2000)
  elseif step == 4 then led.flash(0,255,60,1)
  elseif step == 5 then led.flash(255,0,0,2)
  elseif step == 6 then led.stop()
  else led.clear() end
  print("LED " .. names[step])
end
function init() assert(sys.api==2); led.fill(10,20,30); show() end
function on_key(k,kind) if k=="a" and kind=="click" then step=step%7+1; show() end end
function draw() gfx.clear(0); gfx.text(names[step],10,50,65535); gfx.text("A NEXT",10,80,65535) end
