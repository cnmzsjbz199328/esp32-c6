-- test helper: logs every key event and keeps a persistent counter
local n = 0
function init() n = store.get("n", 0) print("echo init n=" .. n) end
function on_key(k, kind) print("key " .. k .. " " .. kind) if k == "a" and kind == "click" then n = n + 1 end end
function draw() gfx.clear(0) gfx.text("ECHO " .. n, 20, 56, 65535, 2) end
function on_exit() store.set("n", n) print("echo exit n=" .. n) end
