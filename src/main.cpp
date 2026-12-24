#include <Arduino.h>
#include <atomic>
#include "generator.h"
#include "encoder.h"
#include "display.h"
#include "webui.h"

// ── Globals ───────────────────────────────────────────────
// The mutex guards SignalGenerator against concurrent access from
// the UI loop and the sweep task (core 1) and the web task (core 0)
SemaphoreHandle_t genMutex;

SignalGenerator gen;
Encoder         enc;
Display         disp;
WebUI*          web;   // pointer — constructed after the mutex exists

// Set by the sweep task when the frequency moved, cleared by loop()
static std::atomic<bool> sweepMoved{false};

static bool lockGen(uint32_t timeoutMs = GEN_MUTEX_MS) {
    return xSemaphoreTake(genMutex, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

// ── Sweep task on core 1 ──────────────────────────────────
// Kept out of loop(): one OLED redraw takes ~22 ms, so ticks driven from
// there would come in uneven jumps. The priority is above loop()'s, so the
// task preempts a redraw in progress
void sweepTask(void* param) {
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(SWEEP_TICK_MS));
        // sweepActive() is read without the mutex — it is a lone bool, the
        // worst case is starting one tick late; sweepTick() checks it again.
        // A tick lost to a busy mutex is harmless: the frequency is computed
        // from elapsed time, not from the number of ticks
        if (gen.sweepActive() && lockGen(SWEEP_TICK_MS)) {
            if (gen.sweepTick(millis())) sweepMoved = true;
            xSemaphoreGive(genMutex);
        }
    }
}

// ── Web task on core 0 ────────────────────────────────────
void webTask(void* param) {
    web->begin();

    for (;;) {
        web->handle();
        web->checkWiFi();
        web->updateCpuLoad();
        vTaskDelay(pdMS_TO_TICKS(1));   // yield to the scheduler
    }
}

// ── setup ─────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);
    Serial.println("[DDS] Booting...");

    // Create the mutex first — before anything touches gen
    genMutex = xSemaphoreCreateMutex();

    disp.begin();

    // gen.begin() talks to SPI and NVS; the web task is not running yet,
    // so it is safe to call without taking the mutex
    gen.begin();
    enc.begin();

    xTaskCreatePinnedToCore(
        sweepTask,
        "sweepTask",
        TASK_SWEEP_STACK,
        nullptr,
        TASK_SWEEP_PRIORITY,
        nullptr,
        TASK_SWEEP_CORE
    );

    disp.drawConnecting(WIFI_SSID);

    // Create the WebUI with the mutex and start its task on core 0
    web = new WebUI(gen, genMutex);
    xTaskCreatePinnedToCore(
        webTask,
        "webTask",
        TASK_WEB_STACK,
        nullptr,
        TASK_WEB_PRIORITY,
        nullptr,
        TASK_WEB_CORE
    );

    // Give webTask a moment to bring up WiFi before entering the main loop
    uint32_t waitStart = millis();
    while (!web->isConnected() && millis() - waitStart < WIFI_CONNECT_TIMEOUT_MS)
        delay(100);

    if (web->isConnected()) {
        disp.drawIP(web->ipAddress());
        delay(3000);
    }

    // The encoder interrupt has been counting since enc.begin(). Replaying up
    // to 11 s of turns now would look like a fast spin and jump by x10 steps
    enc.discardPending();

    Serial.println("[DDS] Ready");
}

// ── loop — UI on core 1 ───────────────────────────────────
// Web/WiFi/CPU are serviced by webTask on core 0
static bool     needRedraw  = true;
static bool     savePending = false;
static uint32_t lastSaveMs  = 0;    // last change or failed save attempt
static uint32_t lastDrawMs  = 0;

void loop() {
    // Changes made from the web UI must also refresh the OLED and
    // restart the autosave timer
    if (web->consumeChanged()) {
        needRedraw  = true;
        savePending = true;
        lastSaveMs  = millis();
    }
    if (web->consumeNetChanged())   needRedraw = true;   // [W], SSID, IP
    if (sweepMoved.exchange(false)) needRedraw = true;

    bool changed = false;
    EncoderEvent ev = enc.poll();

    switch (ev) {
        case ENC_CW: {
            int m = enc.isFast() ? ACCEL_MULTIPLIER : 1;
            if (lockGen()) {
                for (int i = 0; i < m; i++) gen.stepUp();
                Serial.printf("[ENC] CW → %.2f Hz\n", gen.getFrequency());
                xSemaphoreGive(genMutex);
                changed = true;
            }
            break;
        }
        case ENC_CCW: {
            int m = enc.isFast() ? ACCEL_MULTIPLIER : 1;
            if (lockGen()) {
                // A fixed x10 would run 750 kHz down to zero in 8 clicks with a
                // 10 kHz step, so a fast click takes a share of the frequency
                int cap = (int)(gen.getFrequency() / gen.getStepHz() / ACCEL_DOWN_DIV);
                m = constrain(cap, 1, m);
                for (int i = 0; i < m; i++) gen.stepDown();
                Serial.printf("[ENC] CCW → %.2f Hz\n", gen.getFrequency());
                xSemaphoreGive(genMutex);
                changed = true;
            }
            break;
        }
        case ENC_CLICK:
            if (lockGen()) {
                // Output off: the click turns it back on. OFF survives a
                // reboot, so without WiFi there would be no other way
                if (!gen.getOutput()) {
                    gen.setOutput(true);
                } else {
                    gen.nextWave();
                    Serial.printf("[BTN] wave → %s\n", gen.waveLabel());
                }
                xSemaphoreGive(genMutex);
                changed = true;
            }
            break;
        case ENC_LONG_CLICK:
            if (lockGen()) {
                gen.nextStep();
                Serial.printf("[BTN] step → %s\n", gen.stepLabel());
                xSemaphoreGive(genMutex);
                changed = true;
            }
            break;
        default:
            break;
    }

    if (changed) {
        needRedraw  = true;
        savePending = true;
        lastSaveMs  = millis();
    }

    // Autosave AUTOSAVE_MS after the last change; a failed save is retried
    // after the same interval
    if (savePending && millis() - lastSaveMs > AUTOSAVE_MS) {
        if (lockGen()) {
            savePending = !gen.saveSettings();
            xSemaphoreGive(genMutex);
        }
        lastSaveMs = millis();
    }

    // Redraw at ~30 fps, and only when something changed
    uint32_t now = millis();
    if (needRedraw && now - lastDrawMs > 33) {
        // Snapshot the state under the mutex, then draw without it:
        // sendBuffer() over I2C takes ~22 ms, far too long to hold the
        // mutex while the web task on core 0 may want it.
        String freqStr, waveStr, stepStr;
        if (lockGen(10)) {
            freqStr = gen.freqLabel();
            // Output disabled — show OFF instead of the waveform
            waveStr = gen.getOutput() ? gen.waveLabel() : "OFF";
            stepStr = gen.stepLabel();
            xSemaphoreGive(genMutex);

            disp.drawMain(
                freqStr,
                waveStr.c_str(),
                stepStr.c_str(),
                web->isConnected(),
                String(WIFI_SSID),
                web->ipAddress()
            );
            lastDrawMs = now;
            needRedraw = false;
        }
        // mutex not acquired → needRedraw stays true, redraw next iteration
    }

    // Short delay so we do not hog core 1
    vTaskDelay(pdMS_TO_TICKS(5));
}

