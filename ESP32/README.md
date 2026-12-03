# ESP32 PCSK-225 receiver

Host-tested receiver for the Polish long-wave time service (PCSK-225, 225 kHz).
The on-air frame is 12 bytes at 50 bit/s, phase-modulated on the AM carrier.
This tree is the ESP32 design: codec, demodulator, application, host tool,
firmware HAL, and the Rev 2.1 KiCad 10 hardware design. The official protocol
PDFs it was checked against live in [`doc/spec/`](../doc/spec/) (indexed in
[`doc/README.md`](../doc/README.md)); for the Polish beginner quickstart see
[`doc/START.md`](../doc/START.md). Implementation notes live in
[`NOTES.md`](NOTES.md).

## Architecture

```
antenna head (225 kHz LC + JFET) -- cable -- mixer (74HC4053D, LO on GPIO9/D10)
        -- audio ~989 Hz -- ADC GPIO1/D0 -- demodulator -- app -- 1PPS / NMEA
```

| Directory | Role |
| --- | --- |
| `core/` | C11 library. CRC-8, RS(15,9), scramble, frame codec, streaming demodulator. No ESP-IDF or FreeRTOS headers. Static library on the host, ESP-IDF component in the firmware. |
| `app/` | FIX, sanity check, timekeeper, 1PPS schedule, NMEA RMC, `STS` / `FRM` / `EVT`, LED logic. Hardware access is the function table in `app/include/eczas_app/hal.h`. |
| `host/` | Signal synthesizer, WAV I/O, simulated HAL, and the `eczas-host` binary. |
| `firmware/` | Seeed Studio XIAO ESP32-S3 (`seeed_xiao_esp32s3`) HAL only: ADC, LEDC local oscillator, GPTimer 1PPS, `UART_NUM_1` NMEA, native USB-Serial/JTAG console. |
| `hardware/` | Rev 2.1 KiCad 10 two-board projects (`head/` + `main/` schematics, 2-layer PCBs, JLCPCB PCBA bundles, Gerbers, BOMs, PDFs, preview PNGs), Python generators (`gen_schematics.py`, `gen_pcbs.py`, `gen_jlcpcb.py`), and stdlib verifier (`verify_hardware.py`). |
| `tests/` | 26 ctest targets (core codec/RS/CRC/demod/edge, host synth/WAV, app FIX/holdover/NMEA/timing, header-only firmware `lo_check`/`hal_math`, and `cli_pty`). Recordings are not committed. |
| `tools/ci_host.sh` | Header check, clang Release `-Werror` build when clang is on PATH, gcc Release and ASan/UBSan builds, all 26 ctests, `selftest --quick`. |

Time fields stay UTC. `unix = 946684800 + 3 * N`, where `N` counts 3 s
periods since 2000-01-01. The local offset `tz` is not added into RMC.
`t0` is the start of the first preamble ramp. The demodulator reports it
as a Q16 input-sample index with CIC and FIR group delay already removed.

Variant B (SI4735) is not in this tree.

## Host build

`tools/ci_host.sh` exports `CC=gcc` for `build/release` and `build/asan`.
This environment's clang has no ASan runtime, so the sanitizer tree stays
on gcc. When `clang` is on `PATH`, the script first configures and builds
`build/clang` as Release with `-Wall -Wextra -Werror` and without ASan
(`CC=clang`). That build runs before ctest.

```
cd ESP32 && tools/ci_host.sh
```

That script builds `build/clang` when clang is available, then
`build/release` and `build/asan`, runs all 26 ctests in both gcc trees,
then `build/release/eczas-host selftest --quick`. ctest and that selftest
both have to exit 0. `demod_snr` and `demod_offsets` are in that bar.

Static analysis and lint checks run in GitHub Actions (`.github/workflows/ci.yml`):

```
shellcheck ESP32/tools/*.sh ESP32/tests/*.sh
cppcheck --enable=warning,performance,portability --std=c11 \
    --error-exitcode=1 --suppress=missingIncludeSystem --inline-suppr \
    -I ESP32/core/include -I ESP32/app/include -I ESP32/host -I ESP32/firmware/src \
    ESP32/core/src ESP32/app/src ESP32/host ESP32/firmware/src
python3 ESP32/hardware/verify_hardware.py
```

By hand:

```
cd ESP32
CC=gcc cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
build/eczas-host selftest --quick
```

Flags are C11 with `-Wall -Wextra -Werror`. The ASan/UBSan tree is
`build/asan` inside `tools/ci_host.sh`.

On-air WAVs are fetched, not committed:

```
cd ESP32 && tools/fetch_samples.sh
```

That checks `224k_1836.wav` and `224k_2102.wav` into `ESP32/.samples/`
from sp5wwp/e-Czas commit `4f3d056`. With both files present, selftest
row S15 runs instead of SKIP.

## Firmware build

PlatformIO `espressif32@6.13.0` / ESP-IDF 5.5.3 (`framework = espidf`) targeting **Seeed Studio XIAO ESP32-S3** (`seeed_xiao_esp32s3`, Rev 2.1 KiCad 10 PCB). Pinouts, 1-click Web Flasher, `merge_bin.py`, monitor, and boot lines are in [`firmware/README.md`](firmware/README.md).

```
cd ESP32/firmware
pio run -e seeed_xiao_esp32s3
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3
```

`firmware/CMakeLists.txt` adds `../core` and `../app`. Wi-Fi and
Bluetooth are not initialized. `core/` and `app/` still have no ESP-IDF
includes.

## eczas-host

One binary, four subcommands. The modulator is `eczas_synth_render`.

```
cd ESP32
CC=gcc cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target eczas-host
```

### synth

Writes WAV or raw S16LE and a sibling `<output>.truth.jsonl`. Omitted
`--am-rms`, `--dcc-db`, `--image-dbc`, and `--cnr-db` leave that
impairment off. Passing the flag turns it on. The plan's reference
points are `--am-rms 0.2`, `--dcc-db 6.4`, `--image-dbc -30`.
`--slots` defaults to `all` (a time frame on every 3 s slot). The
library default is still one frame.

```
build/eczas-host synth --fs 40000 --start 2026-11-30T10:30:00Z \
    --duration 300 --cnr-db 25 -o /tmp/t.wav
```

### decode

WAV, raw S16LE, or `-` for raw stdin. Raw input needs `--fs`. `--if`
defaults to 988.7. `--mode` is `coherent`, `differential`, or `both`
(the default).

```
build/eczas-host decode -i /tmp/t.wav --fs 40000 --if 988.7
```

```
FRM,<t0_us>,<24 hex>,<status>,<rs_nerr>,<D>,<C|D>,<utc|->
TIME,<utc>
```

`TIME` is printed only for `OK`, `OK_RS`, and `OK_SK1`. `--json` prints
one object per line.

### selftest

`eczas-host selftest` prints the S1–S15 table from plan §7.
`--quick` is the short run and uses the same exit rule:

- 0 when every row is PASS or SKIP
- 1 when any row fails

S2-diff is differential CNR 20 dB (AM 0.2, image −30 dBc) at 95%.
S3-coh is coherent CNR 12 dB at 80%, and S3-10dB is coherent CNR 10 dB
at 20%. S3-false stays at CNR 10 dB and requires no accepted wrong time.
S15 is SKIP when both wav files are absent and PASS when
`tools/fetch_samples.sh` has installed them.

### board

The firmware application behind `hal_host`.

```
build/eczas-host board --source wav:/tmp/t.wav --nmea-out /tmp/n.txt
build/eczas-host board --source synth:fs=8000,duration=12 --realtime --pty
```

`--source` is `synth`, `synth:k=v,...`, `wav:PATH`, or `stdin`.
PPS and LED lines go to stdout:

```
PPS,<sample>,<utc>
LED,<n>,<0|1>,<sample>
```

NMEA goes to `--nmea-out`, the pty, or stdout. Diagnostics go to
`--diag-out` or stdout. `--pty` prints the slave path before audio
starts. `--realtime` paces on the system clock. `tests/test_cli_pty.sh`
is the ctest `cli_pty`.

## Calibrating ECZAS_T0_OFFSET_US and the analog delay

`t0` in the `FRM` line is the raw local time of the ramp start, before
delays are removed, so the log shows the uncalibrated stamp.
`D_total = digital_delay_us + analog_delay_us + prop_delay_us - t0_offset_us`.
The timekeeper sees `corrected = raw - D_total`. A larger `D_total`
fires 1PPS earlier.

`digital_delay_us` stays 0. The demodulator already subtracts the CIC
and FIR group delay (about 31 ms). Subtracting it again would advance
1PPS by that much.

The other three are macros in `core/include/eczas/config.h`, all default
0. `firmware/src/main.c` copies them into the app config.

| Macro | What it is | Who reads it |
| --- | --- | --- |
| `ECZAS_ANALOG_DELAY_US` | LC tank plus the MFB low-pass. The plan's estimate is about 900 µs (85 µs + 0.82 ms) until a measurement replaces it. | Firmware only |
| `ECZAS_PROP_DELAY_US` | Ground-wave delay, about 1 ms per 300 km. Solec Kujawski to Warsaw is about 0.8 ms. | Firmware only |
| `ECZAS_T0_OFFSET_US` | Residual after those two: ramp-start versus half-depth (up to 9.5 ms) and the transmitter's fixed delay. | Firmware and `eczas_app_config_init` on the host |

Positive `ECZAS_T0_OFFSET_US` moves the ESP32 pulse later.

Procedure, plan §8 R1:

1. Put the analog estimate and the path delay into the two macros. Leave the t0 macro at 0. Flash the firmware.
2. For at least one hour, record `GPIO7` / `D8` (`J5` pin 3 after `R26`) against a GPS 1PPS on a scope or a logic analyzer. Use the rising edges.
3. Take the mean of `(t_GPS - t_ESP32)` in microseconds. Add it to `ECZAS_T0_OFFSET_US`. A positive mean means the ESP32 edge is early.
4. Rebuild, flash, and check that the mean is near zero.

Without a GPS, NTP on a PC (±5 ms) only shows errors of about 10 ms or larger.

`ECZAS_T0_OFFSET_US` is also the host default. `eczas-host selftest` and
`tools/ci_host.sh` expect 0. Analog and propagation macros do not move
the host. For a board-only residual, assign `cfg.t0_offset_us` in
`firmware/src/main.c` and leave the macro at 0.

## Known limits

- **DSB image.** The `SN74LV4053AD` mixer does not reject the other sideband. Programme audio near 2 kHz folds into the phase detector. The plan estimates 1–7° of extra phase noise. There is no SSB filter in variant A.
- **No AGC.** Level is the RV1 trim. Phase decisions do not use amplitude, but the ADC still has to stay inside the 12 dB window (about 150–2450 mV). The target at the ADC is 0.8 V peak-to-peak.
- **ADC sample rate.** The continuous ADC is asked for 40 kHz. The real rate is not known without a board. The firmware fits sample index to the 1 MHz GPTimer and prints one `EVT,adc fs` line after a 2 s span. More than about 100 ppm is absorbed by that HAL fit from sample index to microseconds, not by rewriting `fs_in`. The demodulator's 3 s grid is a separate fit and does not use that map.
- **Demodulator bars.** Coherent decode is ≥ 99% at CNR 15 dB, ≥ 80% at 12 dB, and ≥ 20% at 10 dB. Differential decode is ≥ 95% at CNR 20 dB; the 15 dB row is printed and is not a bar. The old plan bars (80% coherent at 10 dB, 95% differential at 15 dB) are above an ideal detector with the Z06 repair budget, so they are not the tests. Ramps of 1 ms and 10 ms, and preamble `0x680C`, are inside the 99% bar at CNR 20 dB. Counts and the ideal-detector numbers are in `NOTES.md` under T10-Z07.
- **LO reading.** A good boot is divider `0xB100` (177.0, fraction 0), tick 1, and no `EVT,LO`. The info log may still show `get_freq` 225989, because ESP-IDF 5.5.3 rounds 225988.70 Hz; that number is not a failure. See `NOTES.md` T10-Z04.
- **Absolute time.** The GPS comparison above is still open (plan §8 R1). Nothing in this environment has a 1PPS reference.
- **T08.** The SI4735 fallback was not built.

## Sources

Official protocol and reference receiver PDFs are archived in [`doc/spec/`](../doc/spec/) (summarized in [`doc/README.md`](../doc/README.md)). The pieces this tree implements are:

- Frame, CRC, RS, and on-air vectors: checked against the PCSK-225 PDFs as well as sp5wwp/e-Czas `4f3d056` and sp6hfe/e-CzasPL `01c450fc`. The reference decoders were not copied.
- Modulation and the 1PPS instant: Sadowski, Metrol. Meas. Syst. 32(4) 2025, and the GUM PCSK-225 specifications.
- Service quality and transmitter emission drift: Sadowski et al., IEEE Access 14, 2026, doi:10.1109/ACCESS.2026.3710428 ([`doc/spec/`](../doc/spec/Evaluation_of_the_e-Czas_Radio_Time_Dissemination_Service_Quality_Based_on_Real_Measurements.pdf), CC BY-NC-ND 4.0). Same 40 Hz baseband LPF and preamble-triangle correlation as `core/`. Their reference receivers measured a slow emission-time drift (−3.8 ms in July 2025 to +8.1 ms in March 2026), which `ECZAS_T0_OFFSET_US` cannot follow; only a GPS 1PPS comparison shows it.
- NMEA sentences: `$GPRMC` UTC output matching the original e-Czas receiver format.
- Recordings: `tools/fetch_samples.sh` (GPL-3.0 upstream, not committed).
- Front end: Rev 2.1 KiCad 10 design in [`hardware/README.md`](hardware/README.md), ferrite data from J-K-Kowalski PCSK225-Antenna.
