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
