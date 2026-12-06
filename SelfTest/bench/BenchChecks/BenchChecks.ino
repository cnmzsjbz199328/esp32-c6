// BenchChecks.ino -- standalone bench sketch for V4-V8 of
// SelfTest/docs/01_PENDING_BENCH_CHECKS.md (Waveshare ESP32-C6-LCD-0.85).
//
//   V4  LCD offsets       1 px border, one colour per edge, plus an inner white
//                         frame 3 px in: every edge and an even 2 px gap visible?
//   V5  LED ring order    LED 0..7 lit one at a time (LCD shows the index), then
//                         LED0=red, LED1=green, LED2=blue held: where/which way?
//   V6  Backlight PWM     LEDC on GPIO6, 5 kHz / 10 bit, 100/50/25/0 % steps
//   V7  Full-frame flush  128x128 Arduino_Canvas (32 KB), mean of 100 flush()es
//   V8  Heap              ESP.getFreeHeap()/getMaxAllocHeap()/getMinFreeHeap()
//                         at each stage: boot, gfx, LED, canvas, Wi-Fi scan
//
// On boot it runs V8 + V7 automatically (serial only), then shows the V4
// pattern. Visual checks are triggered over serial so the person watching the
// board and the host log stay in step:
//   '4' border   '5' LED order   '6' backlight steps   '7' flush benchmark
//   '8' heap now 'w' Wi-Fi scan with heap before/after
//   'f' next LCD SPI clock (27 -> 40 MHz requested) + V7 again + detail pattern
//   'd' detail pattern (colour bars + 1 px checker) at the current clock
//   'p' LED step mode: one LED lit, PLUS (or 'n') steps 0..7 at the observer's pace
//   'b' backlight step mode: PLUS (or 'n') steps 100/50/25/0 %, 'q' quits
//   'h' help
// PLUS (GPIO18) also cycles 4 -> 5 -> 6 for use without a host.
//
// Build: pins.h is SelfTest's (one source of truth), so the compile needs an
// extra include path; bench_baseline.sh adds it for any sketch under bench/:
//   SKETCH_DIR=SelfTest/bench/BenchChecks LOG_PREFIX=bench bash SelfTest/tools/bench_baseline.sh
// (by hand: --build-property 'compiler.cpp.extra_flags="-I{build.source.path}/../.."')
// Same SPI2 rules as SelfTest: the bus is started once, no second SPIClass,
// never SPI.end() (see SelfTest.ino spi_bus_begin()).

#include <Arduino_GFX_Library.h>
#include <SPI.h>
#include <FastLED.h>
#include <WiFi.h>

#if __has_include("pins.h")
#include "pins.h"
#else
#error "pins.h not found: build with --build-property 'compiler.cpp.extra_flags=\"-I{build.source.path}/../..\"'"
#endif

static const uint32_t kBlFreqHz = 5000;   // official BSP: 5 kHz
static const uint8_t kBlResBits = 10;     // official BSP: 10-bit
static const int kFlushIters = 100;

Arduino_DataBus *bus = new Arduino_HWSPI(PIN_LCD_DC, PIN_LCD_CS, PIN_SPI_SCLK, PIN_SPI_MOSI, PIN_SPI_MISO,
                                         &SPI, true /* shared bus */);
Arduino_GFX *gfx = new Arduino_ST7735(bus, PIN_LCD_RST, 0 /* rotation */, true /* IPS */,
                                      LCD_W, LCD_H, 2 /* col offset */, 3 /* row offset */);
Arduino_Canvas *canvas = nullptr;

static CRGB s_leds[RGB_LED_COUNT];
static bool s_bl_ledc = false;
// LCD SPI clock. Arduino_ST7735::begin() asks for 27 MHz when given none. On
// the C6 with core 3.3.11 the SPI clock is divided down from the 40 MHz XTAL
// (APB_CLK_FREQ = 40 MHz) and never rounds up, so a 27 MHz request runs at
// 20 MHz and 40 MHz is the ceiling: asking for more still gives 40 MHz.
// (Corrected 2026-12-06 after the P0 acceptance review; an earlier version
// assumed an 80 MHz source and also listed an 80 MHz step, never tested.)
static const uint32_t kSpiSpeeds[] = {27000000, 40000000};
static int s_spi_idx = 0;

// ---- helpers ---------------------------------------------------------------

static void heap_report(const char *stage) {
    Serial.printf("[V8] %-22s free=%6u  max_alloc=%6u  min_free=%6u\n", stage,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(),
                  (unsigned)ESP.getMinFreeHeap());
}

static void bl_set_percent(int pct) {
    const uint32_t max_duty = (1u << kBlResBits) - 1;
    const uint32_t duty = (uint32_t)pct * max_duty / 100;
    ledcWrite(PIN_LCD_BL, duty);
    Serial.printf("[V6] backlight %3d%%  duty=%4lu/%lu  @%lu Hz\n", pct, (unsigned long)duty,
                  (unsigned long)max_duty, (unsigned long)kBlFreqHz);
}

static void spi_bus_begin(void) {
    pinMode(PIN_LCD_CS, OUTPUT);
    digitalWrite(PIN_LCD_CS, HIGH);
    pinMode(PIN_SD_CS, OUTPUT);
    digitalWrite(PIN_SD_CS, HIGH);
    if (!SPI.begin(PIN_SPI_SCLK, PIN_SPI_MISO, PIN_SPI_MOSI)) {
        Serial.println("SPI.begin() failed");
    }
}

static void big_label(const char *line1, const char *line2, uint16_t fg, uint16_t bg) {
    gfx->fillScreen(bg);
    gfx->setTextColor(fg);
    gfx->setTextSize(2);
    gfx->setCursor(16, 40);
    gfx->print(line1);
    gfx->setTextSize(1);
    gfx->setCursor(16, 70);
    gfx->print(line2);
}

// ---- V4: border pattern ------------------------------------------------------

static void show_border(void) {
    gfx->fillScreen(RGB565_BLACK);
    // Outermost pixel rows/columns, one colour per edge (drawn last-wins at
    // the corners, which is fine: the edges are what matters).
    gfx->drawFastHLine(0, 0, LCD_W, RGB565_RED);              // top
    gfx->drawFastVLine(LCD_W - 1, 0, LCD_H, RGB565_GREEN);    // right
    gfx->drawFastHLine(0, LCD_H - 1, LCD_W, RGB565_BLUE);     // bottom
    gfx->drawFastVLine(0, 0, LCD_H, RGB565_YELLOW);           // left
    // Inner white frame 3 px in: leaves an even 2 px black gap on all sides.
    gfx->drawRect(3, 3, LCD_W - 6, LCD_H - 6, RGB565_WHITE);
    gfx->setTextColor(RGB565_WHITE);
    gfx->setTextSize(1);
    gfx->setCursor(22, 30);
    gfx->print("V4 EDGE TEST");
    gfx->setCursor(22, 50);
    gfx->print("top    = RED");
    gfx->setCursor(22, 60);
    gfx->print("right  = GREEN");
    gfx->setCursor(22, 70);
    gfx->print("bottom = BLUE");
    gfx->setCursor(22, 80);
    gfx->print("left   = YELLOW");
    gfx->setCursor(22, 98);
    gfx->print("gap 2px all round");
    Serial.println("[V4] border shown: top=RED right=GREEN bottom=BLUE left=YELLOW, white frame at inset 3");
}

// ---- V5: LED ring order ------------------------------------------------------

static void led_order(void) {
    Serial.println("[V5] lighting LED 0..7 one at a time, 1.5 s each, two rounds");
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < RGB_LED_COUNT; i++) {
            FastLED.clear();
            s_leds[i] = CRGB::White;
            FastLED.show();
            char num[8];
            snprintf(num, sizeof(num), "LED %d", i);
            big_label(num, "^ screen top is up", RGB565_WHITE, RGB565_BLACK);
            Serial.printf("[V5] LED %d on\n", i);
            delay(1500);
        }
    }
    FastLED.clear();
    s_leds[0] = CRGB::Red;
    s_leds[1] = CRGB::Green;
    s_leds[2] = CRGB::Blue;
    FastLED.show();
    big_label("0R 1G 2B", "held: red->green->blue", RGB565_WHITE, RGB565_BLACK);
    Serial.println("[V5] holding LED0=RED LED1=GREEN LED2=BLUE");
}

// Self-paced variant: one LED at a time, PLUS (or serial 'n') steps to the
// next, so the observer can write down each index's position without a timer.
static int s_step_led = -1;  // -1 = step mode off

// Current LED bright white, the previous one dim red, so the observer only has
// to judge "is white next to red, clockwise or counter-clockwise".
static void led_step_show(void) {
    FastLED.clear();
    if (s_step_led > 0) s_leds[s_step_led - 1] = CRGB(40, 0, 0);
    s_leds[s_step_led] = CRGB::White;
    FastLED.show();
    char num[8];
    snprintf(num, sizeof(num), "LED %d", s_step_led);
    big_label(num, "PLUS = next LED", RGB565_WHITE, RGB565_BLACK);
    gfx->setCursor(16, 90);
    if (s_step_led > 0) gfx->printf("red = LED %d", s_step_led - 1);
    else gfx->print("12 o'clock = top");
    Serial.printf("[V5] step: LED %d on (white)%s\n", s_step_led, s_step_led > 0 ? ", previous dim red" : "");
}

static void led_step_begin(void) {
    s_step_led = 0;
    led_step_show();
}

static void led_step_next(void) {
    if (s_step_led < 0) return;
    if (++s_step_led >= RGB_LED_COUNT) {
        s_step_led = -1;
        FastLED.clear();
        FastLED.show();
        show_border();
        Serial.println("[V5] step mode done");
        return;
    }
    led_step_show();
}

// ---- V6: backlight PWM ---------------------------------------------------------

static void backlight_steps(void) {
    static const int kSteps[] = {100, 50, 25, 0};
    Serial.println("[V6] backlight steps 100/50/25/0 %, 3 s each, two rounds");
    for (int round = 0; round < 2; round++) {
        for (int pct : kSteps) {
            char label[8];
            snprintf(label, sizeof(label), "%d%%", pct);
            big_label(label, "backlight duty", RGB565_BLACK, RGB565_WHITE);
            bl_set_percent(pct);
            delay(3000);
        }
    }
    bl_set_percent(100);
    big_label("100%", "backlight duty", RGB565_BLACK, RGB565_WHITE);
    Serial.println("[V6] done, back at 100%");
}

// Self-paced variant: PLUS (or serial 'n') steps 100 -> 50 -> 25 -> 0 -> 100 ...
// The LED ring shows which step is active (4/2/1/0 dim LEDs) because the LCD
// label can't be read at 0 %. Serial 'q' leaves the mode at 100 %.
static const int kBlSteps[] = {100, 50, 25, 0};
static int s_bl_step = -1;  // -1 = mode off

static void bl_step_show(void) {
    const int pct = kBlSteps[s_bl_step];
    char label[8];
    snprintf(label, sizeof(label), "%d%%", pct);
    big_label(label, "PLUS = next level", RGB565_BLACK, RGB565_WHITE);
    bl_set_percent(pct);
    static const int kLedsForStep[] = {4, 2, 1, 0};
    FastLED.clear();
    for (int i = 0; i < kLedsForStep[s_bl_step]; i++) s_leds[i] = CRGB(0, 0, 40);
    FastLED.show();
}

static void bl_step_begin(void) {
    s_bl_step = 0;
    bl_step_show();
}

static void bl_step_next(void) {
    if (s_bl_step < 0) return;
    s_bl_step = (s_bl_step + 1) % (int)(sizeof(kBlSteps) / sizeof(kBlSteps[0]));
    bl_step_show();
}

static void bl_step_end(void) {
    if (s_bl_step < 0) return;
    s_bl_step = -1;
    bl_set_percent(100);
    FastLED.clear();
    FastLED.show();
    show_border();
    Serial.println("[V6] step mode done, back at 100%");
}

// ---- V7: full-frame flush timing -------------------------------------------------

static void flush_benchmark(void) {
    if (!canvas) {
        Serial.println("[V7] no canvas (allocation failed)");
        return;
    }
    uint32_t total = 0, lo = UINT32_MAX, hi = 0;
    for (int i = 0; i < kFlushIters; i++) {
        // Change the content every frame so nothing could be skipped.
        canvas->fillScreen((i & 1) ? RGB565_NAVY : RGB565_DARKGREEN);
        canvas->setCursor(30, 60);
        canvas->setTextColor(RGB565_WHITE);
        canvas->setTextSize(2);
        canvas->printf("#%03d", i);
        const uint32_t t0 = micros();
        canvas->flush();
        const uint32_t dt = micros() - t0;
        total += dt;
        lo = min(lo, dt);
        hi = max(hi, dt);
    }
    const float mean_ms = total / 1000.0f / kFlushIters;
    Serial.printf("[V7] flush %dx%d RGB565 (%u B) x%d: mean=%.2f ms  min=%.2f  max=%.2f  -> %.1f FPS max\n",
                  LCD_W, LCD_H, (unsigned)(LCD_W * LCD_H * 2), kFlushIters, mean_ms, lo / 1000.0f,
                  hi / 1000.0f, 1000.0f / mean_ms);
    Serial.printf("[V7] SPI clock requested %lu MHz, CPU %lu MHz\n",
                  (unsigned long)(kSpiSpeeds[s_spi_idx] / 1000000), (unsigned long)getCpuFrequencyMhz());
}

// Fine-detail frame pushed through the canvas at the current SPI clock, for
// eyeballing corruption: edge colours, 8 colour bars, a 1 px checkerboard.
static void show_detail_pattern(void) {
    if (!canvas) return;
    static const uint16_t kBars[8] = {RGB565_WHITE, RGB565_YELLOW, RGB565_CYAN, RGB565_GREEN,
                                      RGB565_MAGENTA, RGB565_RED, RGB565_BLUE, RGB565_BLACK};
    canvas->fillScreen(RGB565_BLACK);
    for (int i = 0; i < 8; i++) canvas->fillRect(i * 16, 16, 16, 40, kBars[i]);
    for (int y = 64; y < 112; y++)
        for (int x = 8; x < 120; x++)
            canvas->drawPixel(x, y, ((x + y) & 1) ? RGB565_WHITE : RGB565_BLACK);
    canvas->drawFastHLine(0, 0, LCD_W, RGB565_RED);
    canvas->drawFastVLine(LCD_W - 1, 0, LCD_H, RGB565_GREEN);
    canvas->drawFastHLine(0, LCD_H - 1, LCD_W, RGB565_BLUE);
    canvas->drawFastVLine(0, 0, LCD_H, RGB565_YELLOW);
    canvas->setTextColor(RGB565_WHITE);
    canvas->setTextSize(1);
    canvas->setCursor(30, 4);
    canvas->printf("SPI %lu MHz", (unsigned long)(kSpiSpeeds[s_spi_idx] / 1000000));
    canvas->setCursor(14, 116);
    canvas->print("bars+checker ok?");
    canvas->flush();
}

static void next_spi_speed(void) {
    s_spi_idx = (s_spi_idx + 1) % (int)(sizeof(kSpiSpeeds) / sizeof(kSpiSpeeds[0]));
    bus->begin(kSpiSpeeds[s_spi_idx]);  // only updates the clock; the bus is already up
    Serial.printf("[V7] LCD SPI clock -> %lu MHz\n", (unsigned long)(kSpiSpeeds[s_spi_idx] / 1000000));
    flush_benchmark();
    show_detail_pattern();
}

// ---- V8 (part 2): Wi-Fi scan with heap before/after ----------------------------------

static void wifi_scan_heap(void) {
    heap_report("before Wi-Fi scan");
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    const int n = WiFi.scanNetworks();
    heap_report("after scan, Wi-Fi on");
    Serial.printf("[V8] scan result: %d networks\n", n);
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
    delay(50);
    heap_report("after WIFI_OFF");
}

static void help(void) {
    Serial.println("[cmd] 4=border 5=LED order 6=backlight 7=flush bench 8=heap w=Wi-Fi scan+heap "
                   "f=next LCD SPI clock + bench + detail pattern d=detail pattern "
                   "p=LED step mode (PLUS or n = next) b=backlight step mode (PLUS or n = next, q = quit) "
                   "h=help");
}

void setup(void) {
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== BenchChecks V4-V8 ===");
    heap_report("boot");

    spi_bus_begin();
    if (!gfx->begin()) Serial.println("gfx->begin() failed!");
    // Backlight via LEDC instead of a plain HIGH (V6 needs PWM).
    s_bl_ledc = ledcAttach(PIN_LCD_BL, kBlFreqHz, kBlResBits);
    if (!s_bl_ledc) Serial.println("[V6] ledcAttach failed");
    bl_set_percent(100);
    gfx->fillScreen(RGB565_BLACK);
    heap_report("after gfx begin");

    // RGB order (pins.h, found 2026-12-06 after V5/V6 ran with GRB: the V5
    // step marker "dim red" actually showed green, but V5's judgments were
    // relative, so its result stands; V6's level LEDs are blue, unaffected).
    FastLED.addLeds<WS2812B, PIN_RGB_LED, RGB_LED_ORDER>(s_leds, RGB_LED_COUNT);
    FastLED.setBrightness(40);
    FastLED.clear();
    FastLED.show();
    heap_report("after FastLED");

    // Canvas before Wi-Fi (plan R3). GFX_SKIP_OUTPUT_BEGIN: gfx is already up.
    canvas = new Arduino_Canvas(LCD_W, LCD_H, gfx);
    if (!canvas->begin(GFX_SKIP_OUTPUT_BEGIN)) {
        Serial.println("[V8] canvas allocation FAILED");
        delete canvas;
        canvas = nullptr;
    }
    heap_report("after canvas alloc");

    flush_benchmark();
    wifi_scan_heap();
    heap_report("end of setup");

    pinMode(PIN_BTN_PLUS, INPUT_PULLUP);
    show_border();
    help();
    Serial.println("[READY]");
}

void loop(void) {
    if (Serial.available()) {
        const int c = Serial.read();
        switch (c) {
            case '4': show_border(); break;
            case '5': led_order(); break;
            case '6': backlight_steps(); break;
            case '7': flush_benchmark(); show_border(); break;
            case '8': heap_report("on request"); break;
            case 'w': wifi_scan_heap(); break;
            case 'f': next_spi_speed(); break;
            case 'd': show_detail_pattern(); break;
            case 'p': led_step_begin(); break;
            case 'b': bl_step_begin(); break;
            case 'n': if (s_bl_step >= 0) bl_step_next(); else led_step_next(); break;
            case 'q': bl_step_end(); break;
            case 'h': help(); break;
            default: break;
        }
        if (strchr("45678wfdpbnq", c)) Serial.println("[READY]");
    }
    // PLUS steps the LED in step mode; otherwise it cycles the visual checks
    // for use without a host. 30 ms debounce.
    static bool plus_prev = false;
    static uint32_t plus_t = 0;
    static int next = 0;
    const bool plus_now = digitalRead(PIN_BTN_PLUS) == LOW;
    if (plus_now != plus_prev && millis() - plus_t > 30) {
        plus_t = millis();
        plus_prev = plus_now;
        if (plus_now) {
            Serial.println("[btn] PLUS");
            if (s_step_led >= 0) {
                led_step_next();
            } else if (s_bl_step >= 0) {
                bl_step_next();
            } else {
                if (next == 0) show_border();
                else if (next == 1) led_order();
                else backlight_steps();
                next = (next + 1) % 3;
            }
        }
    }
    delay(10);
}
