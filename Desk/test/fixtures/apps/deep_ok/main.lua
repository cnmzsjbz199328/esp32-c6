-- worst legal C-stack case: deep parser nesting and nested pcall chains
local v = (((((((((((((((((((((((((((((((((((((((((((((((((((((((((((1)))))))))))))))))))))))))))))))))))))))))))))))))))))))))))
local function nest(k) if k == 0 then return 1 end local ok, r = pcall(nest, k - 1) return r end
function init() print("deep ok", v, nest(55)) end
function draw() gfx.clear(0) gfx.text("DEEP OK", 30, 60, 65535, 2) end
