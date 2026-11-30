# ESP32 e-CzasPL receiver

Host-testable core for the PCSK-225 (225 kHz) time service. This tree starts
with the frame codec: CRC-8, scramble, Reed-Solomon RS(15,9) and the 12-byte
time frame. The same `core/` sources are a plain static library on the host
and an ESP-IDF component when `ESP_PLATFORM` is set.

## Layout

- `core/` — C11 library `eczas_core` (no ESP-IDF headers)
- `tests/` — ctest binaries and the on-air vectors from the plan, section 3.10
- `tools/ci_host.sh` — Release build, ASan/UBSan build, ctest, header check

## Host build

```
cd ESP32 && tools/ci_host.sh
```

Or by hand:

```
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

`eczas_frame_encode` / `eczas_frame_decode` speak the on-air byte order.
Time fields stay in UTC: `unix = 946684800 + 3 * n3`. Local offset is `tz`.

The host tree is gcc, not clang. `demod.c` has a pre-existing unused
variable that clang rejects under `-Werror`, and this VM's clang has no
ASan runtime. `tools/ci_host.sh` exports `CC=gcc`.

## eczas-host

One binary, four subcommands. Build it with the host tree:

```
cd ESP32
CC=gcc cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
build/eczas-host selftest --quick
```

`tools/ci_host.sh` builds Release and ASan, runs ctest (including
`cli_pty`), then `build/release/eczas-host selftest --quick`. ctest stays
red on `demod_snr` and `demod_offsets`. Selftest exit 0 or 2 is accepted;
exit 1 is not. The script still exits non-zero while those two demod
tests fail.

### synth

Writes WAV or raw S16LE and a sibling `<output>.truth.jsonl` (stdout raw
writes `truth.jsonl` in the current directory). The modulator is
`eczas_synth_render`. There is no second one.

Omitted `--am-rms`, `--dcc-db`, `--image-dbc` and `--cnr-db` leave those
impairments off, which is the library default. Passing the flag turns the
impairment on and sets the value. The plan's reference points are
`--am-rms 0.2`, `--dcc-db 6.4`, `--image-dbc -30` (also sets the DSB image
on) and whatever `--cnr-db` the scenario names. `--image-dbc` accepts a
leading minus.

`--slots` defaults to `all` (a time frame every eligible 3 s slot) so a
plain file can lock the app. The library default remains one frame. Other
slot names: `first`, `decoy` (same as `time+decoy`), `random`, `none`.

```
build/eczas-host synth --fs 40000 --start 2026-11-30T10:30:00Z \
    --duration 300 --cnr-db 25 -o /tmp/t.wav
```

### decode

WAV, raw S16LE, or `-` for raw stdin. Raw input needs `--fs`. `--if`
defaults to 988.7. `--mode` is `coherent`, `differential`, or `both`
(the default). Text lines:

```
FRM,<t0_us>,<24 hex>,<status>,<rs_nerr>,<D>,<C|D>,<utc|->
TIME,<utc>
```

`TIME` is printed only for OK, OK_RS and OK_SK1. `--json` prints one
object per line (`kind` `frm` or `time`).

### selftest

`eczas-host selftest` prints S1–S15. `--quick` is the short run (under
30 s) and uses the same exit rule:

- 0 when every row is PASS or SKIP
- 2 when the only non-PASS rows are the known DEFER rows
- 1 when any other row fails

DEFER is a measured miss against the plan's threshold. The threshold is
not lowered to force a PASS. S15 is SKIP when both wav files under
`ESP32/.samples` are absent, and PASS when `tools/fetch_samples.sh` has
put them there. The wavs are not committed.

### board

The firmware app, through `hal_host`.

```
build/eczas-host board --source wav:/tmp/t.wav --nmea-out /tmp/n.txt
build/eczas-host board --source synth:fs=8000,duration=12 --realtime --pty
```

`--source` is `synth`, `synth:k=v,...`, `wav:PATH`, or `stdin` (raw,
needs `--fs`). The same long flags as `synth` work on the command line.
PPS and LED lines go to stdout:

```
PPS,<sample>,<utc>
LED,<n>,<0|1>,<sample>
```

NMEA goes to `--nmea-out`, the pty, or stdout. Diag goes to `--diag-out`
or stdout. `--pty` prints the slave path and flushes it before audio
starts. `--realtime` paces on the system clock and, for a synth source,
starts at the current UTC second. `tests/test_cli_pty.sh` is the ctest
`cli_pty`: a 3 s read of the slave yields at least two `$GPRMC` sentences
with a valid XOR checksum.

## Firmware

ESP32-DevKitC image, PlatformIO `espressif32@6.13.0` / ESP-IDF 5.5.3,
`board = esp32dev`, `framework = espidf`. Pinout, flash, monitor and the
boot lines are in `firmware/README.md`.

```
cd ESP32/firmware && pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor
```

`firmware/CMakeLists.txt` adds `../core` and `../app` as components. The
HAL is `firmware/src`. `core/` and `app/` still have no ESP-IDF or
FreeRTOS includes. `tools/ci_host.sh` is unchanged and still exits
non-zero while `demod_snr` and `demod_offsets` fail.
