# 02 · C6 Desk mini-app API (API version 2)

Written for: people writing apps for the device. Status: **API 2 implemented (2026-12-08); independent review deferred to the next phase**. API 1 apps remain compatible (see §8 and the API 2 additions below).

A mini-app is a Lua 5.4 script (32-bit integers and floats) packaged as a `.mapk` file. It runs in a sandbox: it can only draw on the screen, read the two keys, set the LED ring, keep a small private store, and read the time. It cannot touch pins, the SD card, Wi-Fi, other apps' files or the system settings.

## 1. Smallest app

`app.json`

```json
{ "id": "my.counter", "name": "My Counter", "version": "1.0.0", "api": 1 }
```

`main.lua`

```lua
local n = 0
function init() n = store.get("n", 0) end
function on_key(key, kind)
  if key == "a" and kind == "click" then n = n + 1 end
end
function draw()
  gfx.clear(0)
  gfx.text(tostring(n), 50, 50, gfx.rgb(255, 255, 255), 3)
end
function on_exit() store.set("n", n) end
```

Build and install:

```sh
python Desk/tools/mapk.py build my_counter -o my_counter.mapk
# then upload it on the phone page (Apps -> Install or update a package)
```

Or write it straight on the phone page: **New app** builds the package in the browser and installs it.

## 2. Lifecycle

All callbacks are optional global functions.

| Callback | When | Time budget |
|---|---|---|
| top-level chunk | when the app starts | 1000 ms (shared with `init`) |
| `init()` | once, after the chunk | 1000 ms |
| `update(dt)` | every frame, `dt` = milliseconds since the previous frame (capped at 250) | 250 ms |
| `draw()` | every frame after `update` | 250 ms |
| `on_key(key, kind)` | key event (§4) | 250 ms |
| `on_pause()` / `on_resume()` | the system covers the app (for example the timer alarm) and later returns | 250 ms |
| `on_exit()` | the app is closing (B held 1 s, `sys.exit()`, update, uninstall) | 200 ms |

Frames run at up to 30 per second (`sys.set_fps(5..30)` lowers that). The canvas is **not** cleared between frames: draw the whole frame in `draw()`. The system may draw overlays (exit progress, toasts) on top.

**Budgets.** Every call into the script runs under a deadline checked every 1000 VM instructions. Going over it kills the app ("killed: update exceeded its 250 ms time budget"); `pcall`/`xpcall` cannot catch a kill. A legal app that uses 150 ms per frame keeps running (measured: 6 FPS).

**Failure.** Any uncaught error, a kill, or running out of memory closes the app, records the error (phone page → Errors), and shows an error page on the device: **A** retries, **B** goes back. The host attempts a separate budgeted save after failure; storage errors can prevent persistence. A failed quota downgrade leaves the previous store file intact.

## 3. Graphics (`gfx`)

Screen: 128 × 128, RGB565 colours, origin top-left. Coordinates may be fractional (they are floored) and must lie within ±4096; radii 0–512. Drawing outside the screen is clipped.

| Function | Notes |
|---|---|
| `gfx.W`, `gfx.H` | 128 |
| `gfx.rgb(r, g, b)` → colour | 0–255 each |
| `gfx.clear([c])` | fill the screen (default black) |
| `gfx.pixel(x, y, c)` | |
| `gfx.hline(x, y, w, c)`, `gfx.vline(x, y, h, c)` | |
| `gfx.line(x0, y0, x1, y1, c)` | |
| `gfx.rect(x, y, w, h, c)`, `gfx.fill_rect(...)` | `w`/`h` ≤ 0 draws nothing |
| `gfx.round_rect(x, y, w, h, r, c)`, `gfx.fill_round_rect(...)` | note the order: radius, then colour |
| `gfx.circle(x, y, r, c)`, `gfx.fill_circle(...)` | |
| `gfx.tri(x0, y0, x1, y1, x2, y2, c)`, `gfx.fill_tri(...)` | |
| `gfx.text(s, x, y, c[, size])` → width | built-in 6 × 8 font, size 1–4, ASCII 32–126 (others shown as `?`), up to 64 characters per call |
| `gfx.text_width(s[, size])` | `6 × chars × size` |
| `gfx.vgradient(x, y, w, h, c_top, c_bottom[, band])` | banded vertical gradient, band 1–64 px (default 4) |
| `gfx.image(path)` → image | loads an R565 file from the app package (`mapk.py r565` converts PNGs); max 128 × 128; counts against the memory quota |
| `gfx.draw(img, x, y[, key])` | pixels equal to `key` are transparent |
| `gfx.image_size(img)` → w, h | |

## 4. Keys (`input`, `on_key`)

| Key | Events delivered to the app |
|---|---|
| `"a"` = PLUS | `"down"`, `"up"`, `"click"` (released within 600 ms), `"long"` (held 600 ms, once) |
| `"b"` = BOOT | `"click"` only, on release within 600 ms |

Holding **B for 1 s always exits the app**; the app cannot block or see it, and a long B press never produces a click first. `input.held("a")` / `input.held("b")` return the current state (use it for "hold to climb"). A press that started on another screen is ignored until released.

## 5. LED ring (`led`, needs `"caps": ["led"]`)

| Function | Notes |
|---|---|
| `led.set(slot, r, g, b)` | slot 0–7, 0 = 12 o'clock, clockwise; values 0–255 (the system caps brightness) |
| `led.fill(r, g, b)`, `led.clear()` | |

API 2 additions are listed at the end of this document and in 33 §6.

Without the capability the `led` table does not exist. The system clears the ring when the app exits and may override it (timer alarm).

## 6. System (`sys`) and store (`store`)

| Function | Notes |
|---|---|
| `sys.millis()` | ms since the app started (monotonic) |
| `sys.time()` | `{year, month, day, hour, min, sec, wday}` in local time, or **nil** when the clock has never been set |
| `sys.random(lo, hi)` | hardware random integer; `math.random` is also seeded from it |
| `sys.log(...)` / `print(...)` | one line to the app log (phone page → Device); at most 20 lines per second, 120 characters |
| `sys.exit()` | close after the current callback |
| `sys.set_fps(n)` | 5–30 |
| `sys.mem()` → used, limit | Lua heap in bytes |
| `sys.api`, `sys.app_id`, `sys.app_version` | |
| `store.get(key[, default])` | |
| `store.set(key, value)` | key `[A-Za-z0-9_.-]{1,32}`; value nil (delete), boolean, number or string ≤ 1024 bytes; at most 128 keys; total size ≤ `storage_kb` |
| `store.save()` → bool | explicit writes: once per callback and at most once per second; false when throttled or writing fails. Automatic exit/failure writes bypass throttling |
| `store.keys()` | array of keys |

The store lives in `/data/<id>/`, separate from the program files: updating the app keeps it; uninstalling asks whether to keep it.

## 7. Language and limits

Available: `string` (no `string.dump`), `table`, `math`, `utf8`, and the base functions except `load`, `loadfile`, `dofile`. `require("name")` loads `name.lua` (dots become `/`) from the app's own package, at most 16 modules. Not available: `io`, `os`, `debug`, `package`, `coroutine`, bytecode loading, and `__gc` metamethods (finalizers run with debug hooks off, so they could not be stopped). `collectgarbage` accepts `"count"`, `"collect"`, `"step"`, `"isrunning"`; step size is 0–64 KB. Image metatables are protected.

| Limit | Value |
|---|---|
| Lua heap | `mem_kb` 24–128 (default 64); allocations also stop if the system heap would drop below 48 KB |
| Nesting (syntax depth, nested `pcall`, callbacks from `gsub`/`sort`/metamethods) | `LUAI_MAXCCALLS` 24 counts host wrapper calls too, so the available script nesting varies; deeper nesting fails instead of overflowing the device stack |
| Drawing | 4096 host drawing operations per frame, shared by update/draw/key callbacks |
| File IO | 512 KB of charged IO per callback; reads use bounded chunks; repeated explicit saves are throttled |
| Pattern matching | 500 000 steps per call, 64 recursion levels; plain `string.find` ≤ 16 M compares |
| Numbers | 32-bit integers and 32-bit floats (`LUA_32BITS`) |

## 8. Manifest and compatibility

| Field | Required | Rule |
|---|---|---|
| `id` | yes | `^[a-z][a-z0-9_.-]{2,39}$`, unique on the device |
| `name` | yes | 1–16 printable ASCII |
| `version` | yes | `MAJOR.MINOR.PATCH`, each 0–999; updates must not go down |
| `api` | yes | lowest host API the app needs; devices with a lower API refuse to install it |
| `entry` | no | default `main.lua` |
| `category` | no | `"game"` (Games list) or `"tool"` (Apps list, default) |
| `caps` | no | only `"led"` in API 1; unknown capabilities are refused at install |
| `mem_kb`, `storage_kb` | no | 24–128 (64), 0–32 (8) |
| `color`, `icon`, `desc`, `author` | no | tile colour `#RRGGBB`; 32 × 32 R565 icon in the package; ≤ 80 / ≤ 32 printable ASCII. `author` is informational and never trusted |

Compatibility rules: within API 1 nothing is removed or changes meaning; new functions only appear in new tables or new names, so a script written for API 1 keeps working. A future API 2 device still runs `"api": 1` apps; an API 1 device refuses `"api": 2` packages with "needs API 2". Package format and size limits: `03_PACKAGE_AND_CATALOG.md`.


Budget checks run at C-binding entry/exit, callback return, and inside file/pattern
loops as well as the VM instruction hook. They are cooperative: a single
filesystem/driver operation cannot be preempted by Lua. Flash auto-suspend reduces
cache stalls on supported hardware; actual longest stalls and input response must
still be measured. Parser errors carry the original source/line error; callbacks
include a traceback when the stack permits it.

## 系统计时控制（阶段 C；不属于 Lua API）

经配对授权的 `POST /api/timer?action=...` 接受 `start`（开始/暂停切换）、`pause`、`resume`、`cancel`、`ack`、`countdown`、`pomodoro`。返回 202 表示命令已排队；队列满返回 503，未知命令返回 400，未授权返回 401。模型只由 loop task 修改。

`GET /api/status` 的 `timer` 给出 `state`（idle/running/paused/alarm）、`phase`（countdown/focus/short_break/long_break）、`remaining_ms`、`completed`、`unknown_elapsed`。状态快照约每秒更新，不是精密计时测量接口。

时长通过原 `/api/settings` 的 `countdown_s`、`focus_min`、`short_min`、`long_min`、`cycle_len`、`auto_next` 设置。设置变更通知在 loop task 应用新参数，正在运行的一段不追溯改时长，下一段使用新参数。番茄钟 auto_next 在到时时启动下一段；提醒覆盖层保留至按键或 ack。关闭覆盖层恢复原应用。倒计时到时保持 alarm，确认后回 idle。

RTC 快照持续更新；有校验且 RTC 连续的软复位扣除重启耗时。NVS 在控制命令、阶段到时及运行中每 60 s 保存。无有效连续 RTC 时，NVS 中运行状态恢复为暂停并给出 `unknown_elapsed=true`，不计算断电耗时。实际完全断电验收另行记录，不用软重启代替。

阶段 C 开发候选快照格式由 TIM1 改为 TIM2（增加未知耗时标志）；TIM1 候选检查点不迁移，校验不匹配时安全回到 idle。正式发布前的开发格式不承诺兼容。


## App API 2 · LED additions (2026-12-08)

API 1 apps remain compatible; API 3 is rejected. `sys.api` is now 2.
Only apps declaring `"caps": ["led"]` receive the `led` table.

| Function | Behavior |
|---|---|
| `led.progress(frac,r,g,b)` | Persistent clockwise progress; frac clamped to 0–1. |
| `led.busy(r,g,b)` | Persistent 1000 ms comet. |
| `led.breathe(r,g,b[,period_ms])` | Persistent triangle wave; default2000, clamp600–10000 ms. |
| `led.flash(r,g,b[,n])` | Overlay 1–3 pulses (default1), then restore base; groups on APP at least1000 ms apart, newer request dropped within cooldown. |
| `led.stop()` | End persistent effect and return to retained Raw buffer. |

Colors truncate/clamp to0–255; nonfinite numbers and invalid types raise argument errors. Native rendering applies `led_max` and idle dimming. `set/fill/clear` end the persistent effect; Flash preserves it. Slots and effects follow [33 LED language](33_LED_LANGUAGE.md) §6.
