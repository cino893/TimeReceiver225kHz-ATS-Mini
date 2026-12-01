# e-CzasPL receiver on ESP32

[![CI](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml/badge.svg)](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml)

Host-tested receiver and decoder for the Polish long-wave time service (PCSK-225, 225 kHz, Solec Kujawski), targeting an off-the-shelf ESP32-DevKitC V4 with a 225 kHz ferrite antenna head (variant A). Produces 1PPS (100 ms high) and NMEA `$GPRMC` UTC output, plus `STS` / `FRM` / `EVT` diagnostics over USB UART0.

Full technical documentation lives in [`ESP32/README.md`](ESP32/README.md), [`ESP32/firmware/README.md`](ESP32/firmware/README.md), [`ESP32/hardware/README.md`](ESP32/hardware/README.md), and [`ESP32/NOTES.md`](ESP32/NOTES.md).

## Repository layout

| Path | Contents |
| --- | --- |
| [`ESP32/core/`](ESP32/core/) | Portable C11 DSP & frame codec (CRC-8, RS(15,9), scramble, streaming demodulator). No ESP-IDF/FreeRTOS headers. |
| [`ESP32/app/`](ESP32/app/) | FIX state machine, 2 h timekeeper, leap-second handling & retirement, 1PPS scheduler, NMEA `$GPRMC`, diagnostics, LED logic. |
| [`ESP32/host/`](ESP32/host/) | Signal synthesizer, WAV I/O, simulated HAL, and the `eczas-host` CLI (`synth`, `decode`, `selftest`, `board`). |
| [`ESP32/firmware/`](ESP32/firmware/) | ESP32-DevKitC V4 HAL (`adc_continuous`, LEDC LO, GPTimer 1PPS, UART2 NMEA) on PlatformIO `espressif32@6.13.0` / ESP-IDF 5.5.3. |
| [`ESP32/hardware/`](ESP32/hardware/) | KiCad 8 schematic (`kicad/`), deterministic generator (`gen_schematic.py`), netlist & consistency verifiers (`check_netlist.py`, `verify_hardware.py`), BOM, PDF, and [`png/`](ESP32/hardware/png/) renders. |
| [`ESP32/tests/`](ESP32/tests/) | 26 CTests covering core codec/RS/CRC/demod/edge cases, host synth/WAV, app/timekeeper/NMEA, header-only firmware math/LO checks, and CLI PTY integration. |
| [`ESP32/tools/`](ESP32/tools/) | `ci_host.sh` (full host build & test runner) and `fetch_samples.sh` (downloads pinned on-air 225 kHz WAV recordings). |
| [`doc/`](doc/) | Design analysis/plan (`doc/esp32-analiza-i-plan.md`), task queue (`doc/esp32-kolejka.md`), and reference PCSK-225 / e-CzasPL PDFs. |

## Quickstart

### Host build, tests, and selftest

```sh
./ESP32/tools/fetch_samples.sh   # optional: enables on-air WAV tests (demod_real_wav, S15)
./ESP32/tools/ci_host.sh         # header guard, Clang -Werror, GCC Release + ASan/UBSan (26 CTests), selftest --quick
```

### ESP32 firmware (PlatformIO / ESP-IDF 5.5.3)

```sh
cd ESP32/firmware
pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor
```

### Hardware verification

```sh
python3 ESP32/hardware/verify_hardware.py   # BOM, netlist, schematics, and hal_esp32.c GPIO cross-check (stdlib only)
python3 ESP32/hardware/gen_schematic.py     # regenerate KiCad 8 schematics (requires kicad-symbols)
```

## CI & verification matrix

GitHub Actions (`.github/workflows/ci.yml`) runs three jobs on every push and pull request:

| Job | Checks |
| --- | --- |
| `host-ci` | `shellcheck` (`ESP32/tools/*.sh`, `ESP32/tests/*.sh`), `cppcheck` (`--enable=warning,performance,portability --std=c11 --error-exitcode=1`), forbidden-header guard (`core/` + `app/`), Clang Release `-Werror`, GCC Release + ASan/UBSan running all 26 CTests (including on-air WAVs), and `eczas-host selftest --quick` (S1–S15). |
| `firmware-esp32` | Full ESP32-DevKitC build via PlatformIO (`espressif32@6.13.0` / ESP-IDF 5.5.3, Wi-Fi & Bluetooth compiled out). |
| `hardware-check` | `verify_hardware.py` (BOM ↔ netlist ↔ KiCad schematics ↔ firmware GPIO pinout) and `gen_schematic.py` + `git diff --exit-code ESP32/hardware/kicad` determinism check. |

## Design notes & reference documents

The design notes are [`doc/esp32-analiza-i-plan.md`](doc/esp32-analiza-i-plan.md). Schematic renders, without needing KiCad, are in [`ESP32/hardware/png/`](ESP32/hardware/png/).

The frame and modulation documents this design was checked against stay in `doc/`:

- `doc/PCSK-225 - Distribution of official time on long waves.pdf`
- `doc/e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf`
- `doc/Simple Time Receiver for PCSK-225.pdf`
- `doc/e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf`
