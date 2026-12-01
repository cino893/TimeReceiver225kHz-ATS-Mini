# e-CzasPL receiver on ESP32 / Seeed Studio XIAO ESP32-S3

[![CI](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml/badge.svg)](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml)

Host-tested receiver, decoder, and Rev 2.0 KiCad 10 two-board hardware design for the Polish long-wave time service (PCSK-225, 225 kHz, Solec Kujawski). Targets a **Seeed Studio XIAO ESP32-S3** on a 2-layer PCB (with legacy **ESP32-DevKitC V4** firmware support) paired with a remote 225 kHz ferrite antenna head. Produces 1PPS (100 ms high) and NMEA `$GPRMC` UTC output, plus `STS` / `FRM` / `EVT` diagnostics over USB.

Full technical documentation lives in [`ESP32/README.md`](ESP32/README.md), [`ESP32/firmware/README.md`](ESP32/firmware/README.md), [`ESP32/hardware/README.md`](ESP32/hardware/README.md), and [`ESP32/NOTES.md`](ESP32/NOTES.md).

## Repository layout

| Path | Contents |
| --- | --- |
| [`ESP32/core/`](ESP32/core/) | Portable C11 DSP & frame codec (CRC-8, RS(15,9), scramble, streaming demodulator). No ESP-IDF/FreeRTOS headers. |
| [`ESP32/app/`](ESP32/app/) | FIX state machine, 2 h timekeeper, leap-second handling & retirement, 1PPS scheduler, NMEA `$GPRMC`, diagnostics, LED logic. |
| [`ESP32/host/`](ESP32/host/) | Signal synthesizer, WAV I/O, simulated HAL, and the `eczas-host` CLI (`synth`, `decode`, `selftest`, `board`). |
| [`ESP32/firmware/`](ESP32/firmware/) | Dual-target ESP-IDF 5.5.3 HAL (`seeed_xiao_esp32s3` Rev 2.0 default + legacy `esp32dev`) on PlatformIO `espressif32@6.13.0` (`adc_continuous`, LEDC LO, GPTimer 1PPS, dedicated NMEA UART). |
| [`ESP32/hardware/`](ESP32/hardware/) | Rev 2.0 KiCad 10 two-board projects (`head/` 45×28 mm + `main/` 94×56 mm 2-layer PCBs, ready-to-order Gerbers, BOMs, PDFs, preview PNGs, custom `lib/`), Python generators (`gen_schematics.py`, `gen_pcbs.py`), and stdlib verifier (`verify_hardware.py`). |
| [`ESP32/tests/`](ESP32/tests/) | 26 CTests covering core codec/RS/CRC/demod/edge cases, host synth/WAV, app/timekeeper/NMEA, header-only firmware math/LO checks, and CLI PTY integration. |
| [`ESP32/tools/`](ESP32/tools/) | `ci_host.sh` (full host build & test runner) and `fetch_samples.sh` (downloads pinned on-air 225 kHz WAV recordings). |
| [`doc/`](doc/) | Design analysis/plan (`doc/esp32-analiza-i-plan.md`), task queue (`doc/esp32-kolejka.md`), and reference PCSK-225 / e-CzasPL PDFs. |

## Quickstart

### Host build, tests, and selftest

```sh
./ESP32/tools/fetch_samples.sh   # optional: enables on-air WAV tests (demod_real_wav, S15)
./ESP32/tools/ci_host.sh         # header guard, Clang -Werror, GCC Release + ASan/UBSan (26 CTests), selftest --quick
```

### Firmware (PlatformIO / ESP-IDF 5.5.3)

```sh
cd ESP32/firmware

# Rev 2.0 default PCB: Seeed Studio XIAO ESP32-S3
pio run -e seeed_xiao_esp32s3
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3

# Legacy Rev 1.0: ESP32-DevKitC V4
pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor -e esp32dev
```

### Hardware verification

```sh
python3 ESP32/hardware/verify_hardware.py   # KiCad 10 HEAD+MAIN schematics, netlists, BOMs, 2-layer PCBs, Gerbers & HAL parity (stdlib only)
```

## CI & verification matrix

GitHub Actions (`.github/workflows/ci.yml`) runs three jobs on every push and pull request:

| Job | Checks |
| --- | --- |
| `host-ci` | `shellcheck` (`ESP32/tools/*.sh`, `ESP32/tests/*.sh`), `cppcheck` (`--enable=warning,performance,portability --std=c11 --error-exitcode=1`), forbidden-header guard (`core/` + `app/`), Clang Release `-Werror`, GCC Release + ASan/UBSan running all 26 CTests (including on-air WAVs), and `eczas-host selftest --quick` (S1–S15). |
| `firmware-esp32` | Full PlatformIO (`espressif32@6.13.0` / ESP-IDF 5.5.3, Wi-Fi & Bluetooth compiled out) firmware builds for **both** `esp32dev` and `seeed_xiao_esp32s3`. |
| `hardware-check` | `verify_hardware.py` (KiCad 10 `head/` + `main/` schematics, netlists, BOMs, 2-layer PCBs, Gerbers, and ESP32/XIAO-S3 firmware HAL pinout parity). |

## Design notes & reference documents

The design notes are [`doc/esp32-analiza-i-plan.md`](doc/esp32-analiza-i-plan.md). Schematic and 2-layer PCB previews, without needing KiCad, are embedded in [`ESP32/hardware/README.md`](ESP32/hardware/README.md).

The frame and modulation documents this design was checked against stay in `doc/`:

- `doc/PCSK-225 - Distribution of official time on long waves.pdf`
- `doc/e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf`
- `doc/Simple Time Receiver for PCSK-225.pdf`
- `doc/e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf`
