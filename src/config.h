#pragma once

// ── Wi-Fi ─────────────────────────────────────────────────
// Real credentials live in src/secrets.h, which git ignores (see README).
// Never put them here: this file is public
#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "src/secrets.h not found: placeholder WiFi credentials, the device will stay offline"
#define WIFI_SSID      "your-ssid"
#define WIFI_PASSWORD  "your-password"
#endif

// ── Web server ────────────────────────────────────────────
#define WEB_PORT                80
#define MDNS_HOSTNAME           "dds-gen"   // http://dds-gen.local

// ── WiFi watchdog ─────────────────────────────────────────
#define WIFI_POLL_MS            250     // how often the link state is checked
#define WIFI_RECONNECT_MS       30000   // time one attempt gets before a restart
#define WIFI_CONNECT_TIMEOUT_MS 8000    // how long setup() waits for WiFi at boot

// ── FreeRTOS tasks ────────────────────────────────────────
#define TASK_WEB_STACK        8192
#define TASK_WEB_PRIORITY        1
#define TASK_WEB_CORE            0    // WebUI runs on core 0
#define TASK_SWEEP_STACK      4096
#define TASK_SWEEP_PRIORITY      2    // above loop(): the OLED redraw must not delay a tick
#define TASK_SWEEP_CORE          1

// Longest wait for the generator mutex. The slowest holder is an NVS write
// (tens of ms), so running into this limit means a real fault
#define GEN_MUTEX_MS           500

// ── Sweep ─────────────────────────────────────────────────
#define SWEEP_TICK_MS      10    // frequency recalc period (100 steps/s)
#define SWEEP_MIN_MS      200    // minimum sweep duration
#define SWEEP_MAX_MS  3600000    // maximum 1 hour

// ── Autosave ──────────────────────────────────────────────
#define AUTOSAVE_MS           5000    // save 5 s after the last change

// ── NVS namespace ─────────────────────────────────────────
#define NVS_NAMESPACE           "ddsgen"

// ── SPI (AD9833) ──────────────────────────────────────────
#define GEN_SCK_PIN             18
#define GEN_MOSI_PIN            23
#define GEN_CS_PIN               5

// ── I2C (SSD1306) ─────────────────────────────────────────
#define OLED_SDA_PIN            21
#define OLED_SCL_PIN            22
#define OLED_ADDR               0x3C    // 7-bit address; some modules use 0x3D

// ── KY-040 encoder ────────────────────────────────────────
#define ENC_CLK_PIN             34
#define ENC_DT_PIN              35
#define ENC_SW_PIN              32

// ── Encoder timing ────────────────────────────────────────
#define BTN_DEBOUNCE_MS   20    // ms of stable level (KY-040 bounces 5-30 ms)
#define LONG_PRESS_MS    800
#define ACCEL_THRESHOLD   80    // ms between detents to count as fast rotation
#define ACCEL_MULTIPLIER  10    // step x 10 while spinning fast
#define ACCEL_DOWN_DIV    10    // fast click down: at most 1/10 of the frequency (min. one step)
