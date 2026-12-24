#pragma once

#include <Arduino.h>
#include <AD9833.h>
#include <SPI.h>
#include <Preferences.h>
#include "config.h"

// Frequencies are double: float has 24 bits of mantissa, so above ~2 MHz its
// spacing is 0.25 Hz or more and adding a 0.1 Hz step changes nothing
#define FREQ_MIN      0.1
#define FREQ_MAX  12000000.0
#define DDS_CLOCK_HZ  25000000.0   // AD9833 module crystal

enum WaveType : uint8_t {
    WAVE_SINE     = 0,
    WAVE_TRIANGLE = 1,
    WAVE_SQUARE   = 2,
    WAVE_SQUARE2  = 3,
    WAVE_COUNT    = 4
};

enum FreqStep : uint8_t {
    STEP_01HZ   = 0,
    STEP_1HZ    = 1,
    STEP_10HZ   = 2,
    STEP_100HZ  = 3,
    STEP_1KHZ   = 4,
    STEP_10KHZ  = 5,
    STEP_100KHZ = 6,
    STEP_1MHZ   = 7,
    STEP_COUNT  = 8
};

class SignalGenerator {
public:
    SignalGenerator();

    void begin();
    // Returns false if NVS could not be written
    bool saveSettings();

    // Rounds to 0.01 Hz and returns the value that was actually applied
    double setFrequency(double hz);
    void  setWaveByIndex(int idx);
    void  setStepByIndex(int idx);

    void stepUp();
    void stepDown();
    void nextWave();
    void nextStep();

    // ── Output enable ─────────────────────────────────────
    // false: AD9833_OFF (sleep DAC+MCLK, output ~0 V) + stops the sweep.
    // Waveform and frequency are kept and reapplied when turned back on.
    // Saved to NVS with the other settings, so OFF survives a reboot
    void setOutput(bool on);
    bool getOutput() const { return _outOn; }

    // ── Sweep ─────────────────────────────────────────────
    // Linear or logarithmic run from f0 to f1 over durMs.
    // Returns false if the parameters are out of range or the output is off.
    // A manual setFrequency() (encoder or web) cancels an active sweep.
    bool sweepStart(double f0, double f1, uint32_t durMs, bool logMode);
    void sweepStop();
    bool sweepActive()   const { return _swActive; }
    // Call every SWEEP_TICK_MS WITH the mutex held. true — the frequency changed
    bool sweepTick(uint32_t nowMs);
    double   sweepF0()       const { return _swF0; }
    double   sweepF1()       const { return _swF1; }
    uint32_t sweepDurMs()    const { return _swDurMs; }
    bool     sweepIsLog()    const { return _swLog; }
    int      sweepProgress() const;   // 0–100 %

    double     getFrequency() const { return _freq; }
    WaveType   getWave()      const { return _wave; }
    FreqStep   getStep()      const { return _step; }
    double     getStepHz()    const;

    const char* waveLabel() const;
    const char* stepLabel() const;
    String      freqLabel() const;

private:
    AD9833      _dds;
    Preferences _prefs;
    double      _freq;
    WaveType    _wave;
    FreqStep    _step;
    bool        _outOn = true;

    // ── Sweep state ───────────────────────────────────────
    bool     _swActive  = false;
    bool     _swLog     = false;
    double   _swF0      = 0;
    double   _swF1      = 0;
    uint32_t _swDurMs   = 0;
    uint32_t _swStartMs = 0;
    double   _swRetFreq = 0;   // freq before the sweep — restored on finish

    // Set the frequency WITHOUT cancelling the sweep (used by sweepTick)
    void _applyFreq(double hz);
    void _writeFreq();

    void _applyWave();
    void _loadSettings();
};
