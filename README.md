# DDS Signal Generator — ESP32 + AD9833 with Web UI

![build](https://github.com/che711/signal-generator-esp32-ad9833/actions/workflows/build.yml/badge.svg)

A compact, standalone function generator built with an ESP32 microcontroller
and the AD9833 DDS module. Controlled via a rotary encoder or a built-in
web interface, with status shown on a 0.96" SSD1306 OLED screen.
Settings (frequency, waveform, step, output on/off) are persisted to flash (NVS) and
restored on boot.

---

## Features

| Feature | Details |
|---------|---------|
| Frequency range | **0.1 Hz – 12 MHz** (clean sine up to ~5 MHz, see [Output Notes](#output-notes)) |
| Frequency resolution | **0.1 Hz** |
| Waveforms | Sine, Triangle, Square, Square/2 |
| Frequency steps | 0.1 Hz / 1 Hz / 10 Hz / 100 Hz / 1 kHz / 10 kHz / 100 kHz / 1 MHz |
| Acceleration | Fast encoder spin = 10× bigger step |
| Web interface | Embedded single-page UI: set frequency/waveform/step, sweep control, curl cheatsheet, live system stats |
| Sweep | Linear / logarithmic frequency sweep, 0.2 s – 1 h, phase-continuous |
| Output enable | Mute button (web/API): DDS sleep, settings kept, state survives reboot. An encoder click also turns the output back on |
| Addressing | IP address shown on the OLED at boot; optional mDNS alias `http://dds-gen.local` |
| Persistence | Auto-save to NVS 5 s after the last change + manual save from web UI. During a sweep the pre-sweep frequency is saved |
| WiFi watchdog | Automatic reconnect if the connection drops |
| Display | SSD1306 128×64 OLED (I2C), frequency shown down to the current step |
| Control | KY-040 rotary encoder (interrupt-driven quadrature decoder) |
| Output | Isolated BNC socket, ~300 Ω source (not a 50 Ω output) |
| Power | 5 V over the ESP32 board's USB port |

---

## Controls

### Rotary encoder

| Action | Result |
|--------|--------|
| Rotate encoder | Increase / decrease frequency by current step. A step that would leave the frequency range is skipped; steps of 1 Hz and larger stop at 1 Hz |
| Fast rotation | Step × 10 acceleration (turning down, at most 10% of the frequency per click, but never less than one step) |
| Short press | Cycle waveform (SINE → TRI → SQR → SQR/2). If the output is OFF, turn it on |
| Long press (>0.8s) | Cycle frequency step decade |

The encoder responds once the main screen appears: up to 8 s of waiting for
WiFi, plus 3 s for the IP screen. Rotation before that is ignored.

### Web interface

Open `http://<device-ip>` — the IP is shown on the OLED at boot and printed
to the serial monitor. The page lets you type an exact frequency, pick the
waveform and step, nudge the frequency by the current step, save settings to
memory, and shows live system stats (RSSI, CPU load, RAM, chip temperature,
uptime).

> **mDNS (`http://dds-gen.local`) is a convenience, not a guarantee.** It
> depends on both the client OS and the router: many consumer routers do not
> forward mDNS between wired and wireless clients or across guest/VLAN
> networks, and some block multicast entirely. Windows needs Bonjour or
> Windows 10 1803+; Android support is patchy. If `.local` does not resolve,
> use the IP address — it always works. For scripts and automation, prefer
> the IP (or a DHCP reservation for it) over the hostname.

HTTP API used by the page (usable from scripts too):

| Endpoint | Effect |
| -------- | ------ |
| `GET /status` | JSON: frequency, waveform, step + system stats |
| `GET /set/freq?v=<hz>` | Set frequency (0.1 – 12 000 000 Hz) |
| `GET /set/wave?v=<name>` | Waveform: `sine`, `tri`, `sqr`, `sqr2` (legacy `0`-`3` accepted) |
| `GET /set/step?v=<size>` | Encoder step, Hz added per click: `0.1`,`1`,`10`,`100`,`1k`,`10k`,`100k`,`1m` (legacy `0`-`7`) |
| `GET /step/up`, `GET /step/down` | Move the frequency by one encoder step |
| `GET /set/out?v=<0\|1>` | Output enable: `0` mutes the DDS (sleep, ~0 V out), `1` restores the selected waveform (`off`/`on` and `false`/`true` also work) |
| `GET /save` | Persist current settings to NVS |
| `GET /reboot` | Save settings, then restart the device (`ESP.restart()`) |
| `GET /sweep/start?f0=&f1=&t=&mode=` | Frequency sweep f0 → f1 Hz over `t` seconds, `mode` = `lin` (default) \| `log`. The output must be on |
| `GET /sweep/stop` | Stop sweep mid-run: frequency stays at its current value. A sweep that finishes on its own returns to the pre-sweep frequency |

Every `/set/*`, `/step/*` and `/sweep/*` endpoint replies with the same JSON as
`/status`, reflecting the state actually applied. `/set/freq` clamps the
frequency to the valid range.

Errors come back as plain text with the reason:

| Code | When |
| ---- | ---- |
| `400` | Missing or invalid argument. Frequencies and times must be plain numbers: `10000`, not `10k` |
| `409` | `/sweep/start` while the output is off |
| `500` | `/save` could not write to NVS |
| `503` | The generator is busy, try again |

<details>
<summary><b>curl examples</b> — scripts, Robot Framework, lab automation</summary>

Replace `192.168.1.45` with your device's IP (a DHCP reservation on the
router keeps it stable). `dds-gen.local` also works where mDNS is available.

```bash
DDS=192.168.1.45

# Device state: frequency, waveform, sweep, RSSI, heap, uptime
curl http://$DDS/status

# 10 kHz sine
curl "http://$DDS/set/freq?v=10000"
curl "http://$DDS/set/wave?v=sine"   # sine | tri | sqr | sqr2

# One encoder step up
curl http://$DDS/step/up

# Log sweep 10 Hz -> 100 kHz over 10 s (Bode plot on the scope)
curl "http://$DDS/sweep/start?f0=10&f1=100000&t=10&mode=log"
curl http://$DDS/sweep/stop

# Persist settings to NVS
curl http://$DDS/save
```

Robot Framework setup example:

```robotframework
*** Settings ***
Library    RequestsLibrary

*** Variables ***
${DDS_HOST}    http://192.168.1.45

*** Keywords ***
Set Reference Signal
    [Arguments]    ${freq}    ${wave}=sine
    GET    ${DDS_HOST}/set/freq    params=v=${freq}
    GET    ${DDS_HOST}/set/wave    params=v=${wave}
```

</details>

---

## Hardware

| Component | Description |
|-----------|-------------|
| ESP32 DevKit / Super Mini | Main controller |
| AD9833 module | DDS signal generator (SPI) |
| SSD1306 0.96" | OLED display (I2C) |
| KY-040 | Rotary encoder with push button |
| USB cable + 5 V USB supply (≥ 500 mA) | Power, plugged into the ESP32 board's USB port; the same port is used for flashing |
| BNC socket (isolated) | Output connector |
| 100 Ω resistor | Series protection on BNC output |
| RG58 coax cable + BNC plugs | Output cable to oscilloscope |
| 3D-printed case | See [Case](#case) |

---

## Wiring

See [wiring.md](wiring.md) for full pin mapping and ASCII schematic.

### Quick reference (ESP32 DevKit)

```
AD9833  CLK  → GPIO 18
AD9833  DAT  → GPIO 23
AD9833  FSYNC→ GPIO  5

OLED    SDA  → GPIO 21
OLED    SCL  → GPIO 22

KY-040  CLK  → GPIO 34
KY-040  DT   → GPIO 35
KY-040  SW   → GPIO 32

AD9833 OUT → [100Ω] → BNC centre
AD9833 GND          → BNC shell
```

All pins are defined in [src/config.h](src/config.h).

---

## Case

3D-printed enclosure, 50 × 130 × 25 mm (frame, top panel, bottom cover).
The main file is [docs/case/signal_generator_case.3mf](docs/case/signal_generator_case.3mf):
a Bambu Studio project (Bambu Lab A1 mini, 0.4 mm nozzle, 0.2 mm layers),
with every part on its plate, the filament of each part and the print settings.

| Plate | Parts | Filament |
|-------|-------|----------|
| 1 `bottom_cover` | bottom cover with a "signal generator" label | PLA grey + PLA black (label) |
| 2 | encoder spacer and bracket, printed hardware | PETG |
| 3 `knob_and_hardware` | encoder knob, printed hardware | PETG |
| 4 `top_panel` | top panel (OLED window, encoder cut-out, ↶↷ label), 30 mm clamp | PLA grey + PLA black (label) |
| 5 `frame` | frame with vents and the `OUT` label | PLA grey + PLA black (label) |

Printed hardware: 4 × M3×16 screws, 3 × M3 square nuts, 6 × M3 hex nuts,
2 × M3 washers, 6 × 6×4×0.4 mm spacer rings, 6 × 2×10 mm pins. Metal screws
and nuts of the same sizes can be used instead and are stronger.

Openings and features of the frame:

- **USB slot** (9 × 3.5 mm) at one end: the only power input, and it also
  gives access for flashing without opening the case.
- **BNC hole** (Ø 11.5 mm) at the other end, with an `OUT` label next to it:
  a 0.6 mm deep inlay in its own colour, flush with the wall.
- **Vents** in both long walls: 43 hexagons per side, 4.5 mm across flats
  with 1.5 mm webs. They stand flat side up, so the top of each hole is a
  short 2.6 mm bridge and the frame prints standing without supports.

### STL files

STL holds one plain mesh, without colours or materials, so each coloured
label is a separate file in [docs/case/stl/](docs/case/stl/), in the same
coordinates as its part:

| Part | Body | Label |
|------|------|-------|
| Frame | `frame.stl` | `frame_label_OUT.stl` |
| Top panel | `top_panel.stl` | `top_panel_label_arrows.stl` |
| Bottom cover | `bottom_cover.stl` | `bottom_cover_label.stl` |
| Knob, encoder spacer, encoder bracket | `knob.stl`, `encoder_spacer.stl`, `encoder_bracket.stl` | — |

The 30 mm clamp and the printed hardware have no STL, they are only in the `.3mf`.

For a multicolour print from STL, open the body and the label together and
load them as **one object with several parts** (Bambu Studio, OrcaSlicer and
PrusaSlicer offer this when several files are opened at once), then give the
label part its own filament. For a single-colour print, use the body STL only.

---

## Configuration

Before flashing, create `src/secrets.h` with your WiFi credentials (2.4 GHz
network, the ESP32 has no 5 GHz radio):

```c
#pragma once
#define WIFI_SSID      "YourNetwork"
#define WIFI_PASSWORD  "YourPassword"
```

The file is listed in `.gitignore`, so the password never gets into a commit.
Without it the firmware still builds, with a warning and placeholder
credentials, and the device stays offline.

Everything else is in [src/config.h](src/config.h):

```c
#define MDNS_HOSTNAME  "dds-gen"      // optional alias → http://dds-gen.local
#define OLED_ADDR      0x3C           // some OLED modules use 0x3D
```

`MDNS_HOSTNAME` only sets up the optional `.local` alias; the device is
always reachable by IP regardless of whether mDNS resolves on your network.

If WiFi is unavailable the generator still works standalone with the
encoder and OLED, after waiting up to 8 s for the network at boot. It keeps
trying to connect in the background, and the OLED shows the IP once it succeeds.

> Don't commit real WiFi credentials to a public repository.

---

## Build & Flash

### PlatformIO (recommended)

The project uses the [pioarduino](https://github.com/pioarduino/platform-espressif32)
platform (Arduino core 3.x / ESP-IDF 5.x); dependencies are resolved
automatically from `platformio.ini`.

```bash
git clone https://github.com/che711/signal-generator-esp32-ad9833
cd signal-generator-esp32-ad9833
pio run --target upload
pio device monitor
```

### Arduino IDE

1. Install ESP32 board support (arduino-esp32 core 3.x)
2. Install libraries:
   - `AD9833` by Rob Tillaart
   - `U8g2` by olikraus
3. Copy the contents of `src/` into a sketch (rename `main.cpp` to the sketch `.ino`)
4. Select board: **ESP32 Dev Module**
5. Upload

---

## Project Structure

```
signal-generator-esp32-ad9833/
├── src/
│   ├── main.cpp          # Setup & main loop, autosave logic
│   ├── config.h          # Pins, timings, network settings
│   ├── secrets.h         # WiFi credentials (create it yourself, ignored by git)
│   ├── generator.h/.cpp  # AD9833 wrapper (frequency, waveform, step, NVS)
│   ├── encoder.h/.cpp    # KY-040 encoder (ISR quadrature decoder, debounced button)
│   ├── display.h/.cpp    # SSD1306 OLED screens
│   └── webui.h/.cpp      # WiFi, web server, mDNS, embedded HTML UI
├── docs/
│   └── case/
│       ├── signal_generator_case.3mf  # Bambu Studio project: all parts, colours, print settings
│       └── stl/                       # STL files of the case parts, coloured labels as separate STLs
├── .github/workflows/build.yml        # CI: PlatformIO build on push / PR
├── wiring.md             # Full wiring guide + ASCII schematic
├── platformio.ini
└── README.md
```

---

## Display Layout

```
┌────────────────────────┐
│ WAVE: SINE         [W] │  ← inverted top bar, [W] = WiFi connected
├────────────────────────┤
│      1.000 kHz         │  ← large frequency (centred)
├────────────────────────┤
│ STP: 1kHz              │
│ NET: MyNetwork         │  ← SSID
│ IP:  192.168.1.45      │  ← web UI address
└────────────────────────┘
```

---

## Output Notes

- **Amplitude:** ~0.6 Vpp for sine and triangle, fixed. Square is a logic-level
  signal of about 3.3 Vpp. For more amplitude or an adjustable level add an
  op-amp stage (e.g. AD8051, TL071).
- **Output impedance is not 50 Ω.** The AD9833 output already has an internal
  200 Ω load, and the 100 Ω series resistor (short-circuit protection) adds to
  it: the source is roughly 300 Ω. Feed a high-impedance input (a 1 MΩ scope
  input). A 50 Ω termination forms a divider with it and leaves only about
  0.1 Vpp. The BNC socket is just the connector.
- **Upper frequency:** the DDS clock is 25 MHz, so 12 MHz is close to the
  Nyquist limit (12.5 MHz), and AD9833 modules have no reconstruction filter.
  The sine is clean up to about 1 MHz, usable up to about 5 MHz, and strongly
  distorted above that (image components at 25 MHz − f). For a clean sine
  above ~5 MHz add an external low-pass filter with its cutoff around 5–6 MHz.
- **Cable:** RG58 with BNC plugs works; keep it short (≤ 1 m) above 1 MHz.

---

## Serial Monitor

At 115200 baud the device prints events:

```
[DDS] Booting...
[GEN] Settings loaded from NVS
[GEN] freq=1000.00Hz wave=0 step=4
[WiFi] Connecting to MyNetwork
[WiFi] IP: 192.168.1.45
[mDNS] http://dds-gen.local
[Web] http://192.168.1.45
[DDS] Ready
[ENC] CW → 2000.00 Hz
[BTN] wave → TRI
[Web] freq → 5000.00 Hz
[GEN] Settings saved to NVS
```

---