# esposc

**English** | [Русский](README.ru.md)

**A standalone groovebox on an ESP32-S3:** a drum machine plus four synth voices (V1–V4), played from an
Arturia BeatStep Pro over USB MIDI (the board is the USB host) and an optional 4" touch panel. Audio goes out
through a PCM5102A I2S DAC at 48 kHz stereo. With nothing plugged in it plays a built-in demo song.

**[Live performance](docs/design/live-performance.md)** · [Silent PERF demo](docs/design/live-performance.html). PERF shows five tracks, queued patterns, mute/solo and a temporary SNAP / RETURN point. Pin keys and encoders independently. Update both ESP32 firmwares together.

**[Lid controls](docs/design/lid-controls.md)** support eight editable key layouts and six independent encoder banks. Open SETTINGS → CONTROLS to remap the hardware, or tap JAM in the header to switch layouts. Update both the synth and panel firmware.

In AUTO on V1–V4 → SEQ, E3 selects a step. Tap **SETTINGS → SEQ E3** to switch back to HITS. **[SETTINGS → CONSOLE](docs/design/console.md)** opens two experimental games with keypad controls and separate effects. Update both the panel and synth together.

**Sound**

- Two synths, each one of: a TB-303 style bass voice, any of the 24 Mutable Instruments Plaits models,
  "Petri dish" (a wavetable voice whose waveform is an orbit through a live Gray-Scott reaction-diffusion
  simulation running on the touch panel), or `DRAW` (a drawable 4x4 2D wavetable with wavefolder). Each synth has
  a second layer voice (`V3`/`V4`), glide, and its own step sequencer (up to 256 steps per pattern with parameter locks).
- Drums: synthesized kick, snare, clap and hats with velocity; sampled crash/ride/bell (Naked Drums, IMA ADPCM
  from a separate flash partition); toms, rimshot and cowbell with five synthesis models each.
- Mutable Instruments Grids generator with a "drummer" that maps it to limbs, plus a bank of classic patterns,
  4 user patterns, swing and a triplet grid.
- Master section: sidechain-style pumping, DJ filter, drive, tempo-synced delay, stutter, stereo panning, and a
  tonal layer that transposes the synths through up to 8 steps per bar cycle.
- Four modulators (LFO shapes, S&H, drift, envelope; free-running, tempo-synced or triggered by notes and drums),
  up to 4 targets each; custom knob pages, macros, scenes and an XY pad.
- Every knob is remembered across power cycles (NVS).

**Engineering**

- Dual-core real-time rendering: 2 ms blocks with dynamic per-chunk core balancing (`split_plan`). Voices sleep when
  silent, and a 4-stage load guard sheds work before the audio can underrun.
- The DSP core (`components/acid`) is plain C with no ESP-IDF dependency: it builds on a PC, renders the demo to
  WAV and has 89 host test suites (`host/`).
- Touch panel: Guition ESP32-S3-4848S040 (480x480, LVGL 9), its own firmware in `panel/`, linked to the synth over
  a 1 Mbaud UART protocol (`components/panel_link`), with WiFi OTA updates for both boards and optional stereo WAV
  recording to a USB flash drive (`REC` on `PERF → MORE`).

**Hardware:** ESP32-S3-DevKitC-1 N8R2 powered from a shared 5 V rail (Type-C power inlet), BeatStep Pro (or a USB
flash drive for WAV recording) plugged directly into the board's native USB OTG port, PCM5102A DAC on GPIO 4/5/6
(BCK/WS/DIN), optional Guition 4848S040 panel on UART1 (GPIO 17/18). Details and wiring: [README.ru.md](README.ru.md#железо).

**Synth flash layout.** The 8 MiB board uses two 960 KiB OTA slots and 128 KiB of NVS. Boards with the old
24 KiB NVS need a [one-time migration over COM](README.ru.md#переход-синта-с-nvs-24-киб-на-128-киб)
before regular updates. The sample bank stays at `0x210000`.

**Build** (ESP-IDF 6.1):

```sh
idf.py build && idf.py -p /dev/ttyACM0 flash monitor     # synth firmware
idf.py -C panel -p /dev/ttyUSB0 -b 460800 flash           # touch panel firmware
cmake -S host -B host/build && cmake --build host/build && ctest --test-dir host/build   # PC tests
host/build/acid_render --song metal out.wav 180           # render the demo to WAV
```

Never connect the board's native USB port to a PC: it is a USB host port powered from the 5 V rail. Flash through the
COM (UART bridge) port. The cymbal sample image is built and flashed separately, see [README.ru.md](README.ru.md#тарелки-сборка-и-заливка-набора).

**Docs:** the knob reference is [docs/controls.html](docs/controls.html) (visual, open in a browser); the current
parametric 3D enclosure (OpenSCAD + ready-to-print STLs) is in [docs/cad/openscad/README.md](docs/cad/openscad/README.md).
The full documentation (every knob, page, panel screen and internals) is in Russian: [README.ru.md](README.ru.md),
machine translation handles it well. Issues and PRs in English are welcome.

**License:** GPLv3. Includes Mutable Instruments Grids (GPLv3) and Plaits/stmlib (MIT) by Emilie Gillet,
Naked Drums samples by Wilkinson Audio (CC-BY 4.0, not in the repo), Barlow fonts (SIL OFL 1.1).

## Extended sequencer

The panel sequencer supports four tracks, 256 steps per pattern, independent
length/rate, voice routing presets, and step parameter locks edited on the
panel or with BSP. Pattern settings and voice routing have separate panels;
the main editor retains 16 large steps. User drum cycles support lengths of
1–32 steps (1–24 in triplet mode). Pattern/page copying includes locks and
rejects operations that exceed the pool of 64 locks per pattern (four per step).
Update both synth and panel firmware together; older saved patterns migrate.
See [the detailed controls](README.ru.md#секвенсер-длинные-паттерны-голоса-и-локи).
