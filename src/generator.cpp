#include "generator.h"

static const double STEP_HZ_TABLE[] = {
    0.1, 1.0, 10.0, 100.0,
    1000.0, 10000.0, 100000.0, 1000000.0
};
static const char* STEP_LABELS[] = {
    "0.1Hz","1Hz","10Hz","100Hz",
    "1kHz","10kHz","100kHz","1MHz"
};
static const char* WAVE_LABELS[] = {
    "SINE","TRI","SQR","SQR/2"
};

SignalGenerator::SignalGenerator()
    : _dds(GEN_CS_PIN),
      _freq(1000.0),
      _wave(WAVE_SINE),
      _step(STEP_1KHZ)
{}

void SignalGenerator::begin() {
    // MISO is unused (the AD9833 is write-only), and the default MISO pin
    // GPIO12 is a strapping pin (MTDI): a pull-up on it at boot switches the
    // flash voltage and can brick the boot. Hence MISO = -1.
    SPI.begin(GEN_SCK_PIN, -1, GEN_MOSI_PIN, GEN_CS_PIN);
    // Settings come first and a muted DDS is put to sleep before the frequency
    // is written: _dds.begin() wakes the chip, so this keeps the blip minimal
    _loadSettings();
    _dds.begin();
    if (!_outOn) _dds.setWave(AD9833_OFF);
    _writeFreq();
    _applyWave();                   // does nothing while the output is off
    Serial.printf("[GEN] freq=%.2fHz wave=%d step=%d\n",
                  _freq, (int)_wave, (int)_step);
}

// ── NVS ───────────────────────────────────────────────────

void SignalGenerator::_loadSettings() {
    _prefs.begin(NVS_NAMESPACE, true);
    // Older firmware stored "freq" as a 4-byte float; saveSettings() replaces
    // it with a double
    double   f = (_prefs.getBytesLength("freq") == sizeof(float))
                     ? _prefs.getFloat("freq", 1000.0f)
                     : _prefs.getDouble("freq", 1000.0);
    uint8_t  w = _prefs.getUChar("wave", 0);
    uint8_t  s = _prefs.getUChar("step", 4);
    _outOn     = _prefs.getUChar("out", 1) != 0;
    _prefs.end();

    if (isnan(f)) f = 1000.0;       // constrain() lets NaN through
    _freq = constrain(f, FREQ_MIN, FREQ_MAX);
    _wave = (w < WAVE_COUNT) ? (WaveType)w : WAVE_SINE;
    _step = (s < STEP_COUNT) ? (FreqStep)s : STEP_1KHZ;
    Serial.println("[GEN] Settings loaded from NVS");
}

bool SignalGenerator::saveSettings() {
    if (!_prefs.begin(NVS_NAMESPACE, false)) {
        Serial.println("[GEN] NVS open failed, settings not saved");
        return false;
    }
    bool changed = false;
    bool ok      = true;
    // During a sweep _freq is only a passing value: store the frequency the
    // sweep returns to, otherwise a reboot starts at a random point of the run
    double freq = _swActive ? _swRetFreq : _freq;

    // Write only what actually changed — saves flash erase/write cycles
    if (_prefs.getBytesLength("freq") != sizeof(double) ||
        _prefs.getDouble("freq", -1.0) != freq)
        { ok &= _prefs.putDouble("freq", freq) > 0; changed = true; }
    if (_prefs.getUChar("wave", 255) != (uint8_t)_wave)
        { ok &= _prefs.putUChar("wave", (uint8_t)_wave) > 0; changed = true; }
    if (_prefs.getUChar("step", 255) != (uint8_t)_step)
        { ok &= _prefs.putUChar("step", (uint8_t)_step) > 0; changed = true; }
    if (_prefs.getUChar("out", 255) != (uint8_t)_outOn)
        { ok &= _prefs.putUChar("out", (uint8_t)_outOn) > 0; changed = true; }

    _prefs.end();
    if      (!ok)     Serial.println("[GEN] NVS write failed");
    else if (changed) Serial.println("[GEN] Settings saved to NVS");
    else              Serial.println("[GEN] NVS: nothing changed, skip write");
    return ok;
}

// ── Frequency ─────────────────────────────────────────────

double SignalGenerator::setFrequency(double hz) {
    _swActive = false;          // manual change cancels a running sweep
    // 0.1 has no exact binary form: rounding to 0.01 Hz (what /status reports,
    // finer than the DDS step of ~0.093 Hz) keeps repeated steps from drifting
    _applyFreq(round(hz * 100.0) / 100.0);
    return _freq;
}

void SignalGenerator::_applyFreq(double hz) {
    hz = constrain(hz, FREQ_MIN, FREQ_MAX);
    if (hz == _freq) return;
    _freq = hz;
    _writeFreq();
}

// AD9833::setFrequency() takes a float and would lose the 0.1 Hz step again,
// so the 28-bit tuning word is computed here
void SignalGenerator::_writeFreq() {
    uint32_t word = (uint32_t)lround(_freq * 268435456.0 / DDS_CLOCK_HZ);  // 2^28
    _dds.writeFrequencyRegister(0, word);
}

// A step that does not fit is skipped instead of being clamped to the limit:
// otherwise one click at 1 kHz with a 1 kHz step drops to 0.1 Hz, and the way
// back up gives 1000.1 Hz. Below 1 Hz only the 0.1 Hz step can go
void SignalGenerator::stepUp() {
    double next = _freq + getStepHz();
    // The margin absorbs binary rounding: 11999999.9 + 0.1 must reach 12 MHz
    setFrequency(next > FREQ_MAX + 0.001 ? _freq : next);
}

void SignalGenerator::stepDown() {
    double next   = _freq - getStepHz();
    double lowest = (_step == STEP_01HZ) ? FREQ_MIN : 1.0;
    // Still goes through setFrequency(): any turn cancels a running sweep
    setFrequency(next < lowest ? _freq : next);
}

// ── Sweep ─────────────────────────────────────────────────
//
// Every SWEEP_TICK_MS the frequency is recomputed from progress p = t/T:
//   lin: f = f0 + (f1 - f0) * p          — equal steps in hertz
//   log: f = f0 * (f1/f0)^p              — equal steps in octaves; the right
//        mode for frequency response, since decades 10→100→1k→10k Hz each
//        take the same time, as on a Bode plot
// The AD9833 changes frequency without a phase discontinuity, so the output
// stays clean — no clicks.

bool SignalGenerator::sweepStart(double f0, double f1, uint32_t durMs, bool logMode) {
    if (!_outOn) return false;          // a sweep nobody can see or measure
    // Written as !(in range) so that NaN is rejected too
    if (!(f0 >= FREQ_MIN && f0 <= FREQ_MAX)) return false;
    if (!(f1 >= FREQ_MIN && f1 <= FREQ_MAX)) return false;
    if (f0 == f1)                       return false;
    if (durMs < SWEEP_MIN_MS || durMs > SWEEP_MAX_MS) return false;

    // Remember where to return when the sweep ends. A restart mid-run keeps the
    // original value: _freq is already somewhere inside the previous sweep
    if (!_swActive) _swRetFreq = _freq;
    _swF0      = f0;
    _swF1      = f1;
    _swDurMs   = durMs;
    _swLog     = logMode;
    _swStartMs = millis();
    _swActive  = true;
    _applyFreq(f0);
    Serial.printf("[GEN] sweep %s %.1f -> %.1f Hz, %lu ms\n",
                  logMode ? "log" : "lin", f0, f1, (unsigned long)durMs);
    return true;
}

void SignalGenerator::sweepStop() {
    if (!_swActive) return;
    _swActive = false;
    Serial.printf("[GEN] sweep stopped at %.2f Hz\n", _freq);
}

bool SignalGenerator::sweepTick(uint32_t nowMs) {
    if (!_swActive) return false;

    double p = (double)(nowMs - _swStartMs) / (double)_swDurMs;
    if (p >= 1.0) {                     // finished: restore the pre-sweep freq.
        _swActive = false;              // A manual /sweep/stop instead keeps the
        _applyFreq(_swRetFreq);         // current one, to catch a point by hand
        Serial.printf("[GEN] sweep done, back to %.2f Hz\n", _freq);
        return true;
    }

    double f = _swLog
        ? _swF0 * pow(_swF1 / _swF0, p)
        : _swF0 + (_swF1 - _swF0) * p;
    _applyFreq(f);
    return true;
}

int SignalGenerator::sweepProgress() const {
    if (!_swActive) return 0;
    uint32_t el = millis() - _swStartMs;
    if (el >= _swDurMs) return 100;
    return (int)(el * 100UL / _swDurMs);
}

// ── Output ────────────────────────────────────────────────

void SignalGenerator::setOutput(bool on) {
    if (on == _outOn) return;
    _outOn = on;
    if (on) {
        _applyWave();               // restore the selected waveform
    } else {
        _swActive = false;          // OFF also kills a running sweep
        _dds.setWave(AD9833_OFF);   // sleep: DAC + MCLK, output ~0 V
    }
    Serial.printf("[GEN] output %s\n", on ? "ON" : "OFF");
}

// ── Wave ──────────────────────────────────────────────────

// Set directly by index. Negative/out-of-range idx is ignored: in C++
// (-1 % 4) == -1, which would index past the start of the label tables.
void SignalGenerator::setWaveByIndex(int idx) {
    if (idx < 0 || idx >= WAVE_COUNT) return;
    _wave = (WaveType)idx;
    _applyWave();
}

void SignalGenerator::nextWave() {
    setWaveByIndex((_wave + 1) % WAVE_COUNT);
}

void SignalGenerator::_applyWave() {
    if (!_outOn) return;            // waveform is remembered, applied on ON
    switch (_wave) {
        case WAVE_SINE:     _dds.setWave(AD9833_SINE);     break;
        case WAVE_TRIANGLE: _dds.setWave(AD9833_TRIANGLE); break;
        case WAVE_SQUARE:   _dds.setWave(AD9833_SQUARE1);  break;
        case WAVE_SQUARE2:  _dds.setWave(AD9833_SQUARE2);  break;
        default:            _dds.setWave(AD9833_SINE);     break;
    }
}

// ── Step ──────────────────────────────────────────────────

void SignalGenerator::setStepByIndex(int idx) {
    if (idx < 0 || idx >= STEP_COUNT) return;
    _step = (FreqStep)idx;
}

void SignalGenerator::nextStep() {
    setStepByIndex((_step + 1) % STEP_COUNT);
}

// ── Labels ────────────────────────────────────────────────

double SignalGenerator::getStepHz() const {
    return STEP_HZ_TABLE[_step];
}

const char* SignalGenerator::waveLabel() const {
    return WAVE_LABELS[_wave];
}

const char* SignalGenerator::stepLabel() const {
    return STEP_LABELS[_step];
}

String SignalGenerator::freqLabel() const {
    double f = _freq;
    // Enough decimals to see one encoder step: 0.1 Hz is the 4th decimal in
    // kHz and the 7th in MHz, each bigger step (x10) needs one less
    int khzDec = (_step < 1) ? 4 : 3;
    int mhzDec = (_step < 3) ? 7 - _step : 4;
    if      (f >= 1000000.0) return String(f / 1000000.0, mhzDec) + " MHz";
    else if (f >= 1000.0)    return String(f / 1000.0,    khzDec) + " kHz";
    // Below 1 kHz the fractional part matters (step can be 0.1 Hz),
    // so 123.5 Hz must not be shown as "123 Hz"
    double frac = f - (long)f;
    if (frac > 0.001) return String(f, 1) + " Hz";
    return String((long)f) + " Hz";
}
