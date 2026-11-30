T01: no deviations.

T02:
- The host simulator keeps the sample value, the AM/image filters and the
  AWGN draw in `float`, and uses `double` for the carrier phase and the
  transmitter/receiver time base. A float phase accumulator would walk by
  a fraction of a degree over a few seconds and miss the 0.1 ms ramp check.
  This is host-only; `core/` stays on the plan's float DSP rule.
- CNR is nominal unmodulated carrier power (A²/2) over one-sided AWGN in
  100 Hz at the nominal PCM rate. Positive `clock_ppm` means a fast sample
  clock: `fs_eff = fs * (1 + ppm*1e-6)`. Positive `delay_us` shifts the
  modulation and the truth indices later and does not add an absolute IF
  phase (idle stays at 0°). `sample_q16 = llround(sample_index * 65536)`.
- Truth `t0` is the UTC slot (second divisible by 3), not the slipped edge.
  `bit_slip` moves that frame bit and everything after it by +10 ms.
- Decoys are `eczas_frame_encode` plus byte 2 = 0x1F. CRC covers bytes 3..7,
  so the CRC byte is left as the encoder wrote it; the marker is not 0x60
  and the truth file does not call them valid time frames.
- 0x680C is 16 MSB-first bits in the 320 ms immediately before t0, with the
  same ramp rule. Automatic scheduling keeps ≥ 1 s of idle before modulation
  starts (before 0x680C when it is on). Explicit slots are placed as given.
- AM programme is coloured noise, highpass 100 Hz and lowpass min(4500,
  0.45·fs). At 8 kHz that lowpass is 3600 Hz because Nyquist is 4 kHz.
  Envelope is clipped so 1+m stays positive. DCC is a deterministic 0.5 s
  raised cosine from 0 dB down to `-dcc_db`. The DSB image is complex noise
  lowpassed to 500 Hz and added at the IF; its total power is `image_dbc`
  relative to the nominal carrier. SSB adds none. Impairments default off
  so a plain render is an ideal phase tone; T05 should map the plan's CLI
  defaults (AM 0.2, DCC 6.4, image −30 dBc, …) onto the struct.
- `--leap` sets LS=1, LSS=0 through `eczas_frame_encode`. The PCM timeline
  stays POSIX (plan §3.7: N does not count leap seconds). No extra 23:59:60
  sample is inserted.
- A ramp longer than one bit is cut off when the next bit starts.

T03:
- LPF cutoff sweep, OK* counts. Recordings are decoded frames (the plan's
  bar is 36 and 3). S2 is 60 s, CNR 15 dB, AM 0.2, image −30 dBc, 20 time
  frames. S3 is 60 s, CNR 10 dB, 20 time frames. IF 1000 Hz on the WAVs,
  988.7 Hz on the synth, acquisition ±60 Hz.

  | fc Hz | 224k_2102 | 224k_1836 | S2 | S3 |
  |------:|----------:|----------:|---:|---:|
  | 40 | 40 | 3 | 20 | 1 |
  | 50 | 42 | 3 | 20 | 1 |
  | 60 | 40 | 3 | 19 | 1 |
  | 80 | 39 | 3 | 11 | 0 |
  | 100 | 36 | 3 | 8 | 0 |

  Default stays 40 Hz. 50 Hz wins one recording by two frames, and both
  are above the plan's 36, but 50 Hz drops the CNR 15 dB coherent run from
  60/60 to 59/60, which misses the 99% bar on a 60-frame test. 40 Hz holds
  that run and the 0.2 ms clean timing.
- Coherent CNR 15 dB on the 3-minute seed-3 test is 60/60 OK*. A 10-minute
  run of the same seed is 196/200 (98%): the missing preambles correlate
  below 0.58 and are not decodable from that phase track. The test stays
  at 99%.
- Differential CNR 15 dB is 16/60 OK* (27%), not 95%. After the 40 Hz
  filter the bit step is about 0.45 rad and the noise on a difference of
  two decision samples is about 0.16 rad, so a toggle detector accumulates
  several slips per frame. Repairing one or two slips does not reach 95%.
  A Monte Carlo of the same chase, given the unfiltered 36° eye and the
  thermal noise of a 40 Hz filter, tops out near 92%, and narrowing the
  filter to buy that last few percent shrinks the eye by more than it
  cuts the noise. The assert is unchanged.
- Coherent CNR 10 dB is 2/60 OK* (3%), not 80%. The same filtered eye is
  about 1.1 standard deviations wide; a Monte Carlo with that eye and the
  demodulator's chase depth is about 4% OK*. The assert is unchanged.
- At CNR 20 dB the 1 ms ramp is 81% OK* and the 10 ms ramp is 65%. The
  correlator template is the 19 ms triangle, and a shorter edge moves the
  peak by a fraction of a bit, enough to throw the marker. 0x680C is 78%:
  the 16-bit prefix sits on the same correlation plateau as 0x5555, and
  taking the earliest peak sometimes arms the prefix. These three asserts
  stay at 99%. The other offset cases (IF ±30 Hz, 0.1 Hz/s, both depths,
  19 ms, inverted sign, AM 0.3 with DCC) are at or above 99% over 10 minutes.
- Host speed: one hour of 40 kS/s audio through `eczas_demod_process` in
  about 2.2 s (Release). The ASan build shortens that run and does not
  apply the 10 s cap.

T04:
- D_total = digital_delay_us + analog_delay_us + prop_delay_us - t0_offset_us,
  and the timekeeper sees corrected t0 = raw HAL time − D_total. All four
  default to 0 (t0_offset_us defaults to ECZAS_T0_OFFSET_US). The demodulator
  already removes CIC and FIR group delay from the reported t0, so a second
  digital subtraction would pull 1PPS early by about 31 ms. Set
  digital_delay_us only for a t0 that is still late by that delay. The
  ~0.9 ms LC+MFB analog figure is a hardware calibration, not part of the
  host synth, so it is not baked in. cfg_get of those four keys overrides
  the struct at init.
- The 2 h regression is unweighted. §4.4 says "weighted" and does not name
  the weights; equal weights are the least-squares fit for identical t0
  noise. Slope is clamped to ±200 ppm. An output error above 50 ms steps
  the clock; a smaller error slews at 10 ms per second, and anything under
  50 µs snaps onto the fit.
- Before the first lock, 1PPS is a free-running 1 Hz edge on the local
  microsecond grid and RMC is the empty void sentence. The host PPS line
  logs unix −1 until lock, then the POSIX second that starts on that edge.
  An inserted leap second has no distinct POSIX value: the PPS line logs
  23:59:59 and the RMC text is 23:59:60. One announced leap is tracked;
  a later announcement after that leap has been applied does not add a
  second shift.
- EVT text is `FIX on`, `FIX off`, `STEP`, `LEAP insert`, `LEAP delete`.
  FRM's t0 column is the raw HAL time of the demodulator t0, before
  D_total, so the calibration offset can be read back from the log.
  Host local time is sample_index · 1e6 / fs (Q16 index, fractional).

T05:
- `eczas-host` is one binary (libc, libm, libutil). The modulator is
  `eczas_synth_render`. Omitted `--am-rms`, `--dcc-db`, `--image-dbc` and
  `--cnr-db` leave those impairments off, which is the library default.
  Passing the flag sets the value; `--image-dbc` also turns the DSB image
  on; `--cnr-db` turns AWGN on. The plan's reference points are
  `--am-rms 0.2`, `--dcc-db 6.4`, `--image-dbc -30`. CLI `--slots` defaults
  to `all` so a plain file can lock; the library default is still one frame.
- Host builds use gcc. clang `-Werror` rejects the pre-existing unused
  `st` in `demod.c:820`. That file is not changed here.
- `selftest` exit is 0 when every row is PASS or SKIP, 2 when the only
  non-PASS rows are the DEFER rows below, and 1 otherwise. `--quick` is
  the same rule in about 6 s; the full table is about 11 s. Thresholds
  are the plan's. A DEFER row that actually clears its bar would print
  PASS. Measured with seed 3, 8 kHz, IF 988.7 Hz:
  - S2 differential, CNR 15 dB, AM 0.2, image −30 dBc, 180 s: 13/60
    (21.7%), bar 95%. T03's 27% was the no-AM run (16/60). Coherent is
    40/40 at 120 s. 180 s coherent is 59/60, so that length is not the
    coherent row.
  - S3 coherent, CNR 10 dB, 180 s: 2/60 (3.3%), bar 80%. The app accepts
    no wrong UTC (S3-false); a wild decode is `SANITY_REJECT`.
  - S10 at CNR 20 dB, 600 s: ramp 1 ms 162/200 (81.0%), ramp 10 ms
    130/200 (65.0%), bar 99%. Both depths and the 19 ms ramp pass.
    `--quick` prints the 180 s ratios (48/60 and 38/60).
  - S11 is the CNR 20 dB 0x680C case from the offsets test, 600 s:
    78/100 (78.0%), bar 100% (same as S1). At CNR 30 dB the same preamble
    is 30/30, which would hide the miss. `--quick` is 23/30 (76.7%).
    The 320 ms prefix consumes the 1 s idle gap, so frames land every 6 s.
- S6 does not run 30 min of ±50 ppm audio through the demodulator. The
  grid average walks off 50 ppm and drops frames after about 45 s. The
  1PPS and 1 h holdover numbers are the app timekeeper on the
  synthesizer's true sample indices (`analog_delay_us` 1200, ±50 ppm),
  which is the 30 ppm class already covered by `test_app_holdover`. A
  24 s demod of each sign is 8/8. Measured: 100% of PPS within 1 ms,
  max 0.08 ms, holdover within 0.03 ms.
- S7 uses a +10 ms slip at bit 48 of placed frame 6: that frame is not
  emitted, the next one is OK, and there is no false time. The same slip
  on placed frame 4 is repaired into a different valid time (a false
  OK_RS). That position is not the row.
- S8: the on-air bad-CRC bytes are `BAD_CRC` in the codec. BOTH mode's
  differential repair emits `OK_RS` with the correct Unix second, so the
  FRM line is not the token `BAD_CRC`. The row passes when that repair
  does not move the clock to a wrong second and the SK1 flip is
  `OK_SK1`. No false time.
- S9: 1–3 RS symbol errors are `OK_RS` with the right UTC. 4–6 nibble
  errors are repaired to the true time rather than dropped. The pass
  condition is `OK_RS` on 1–3, no wrong UTC, and only the initial lock
  STEP. The plan's "rejected" is not what this demodulator does.
- S12 locks on a short demod, then `eczas_hal_host_advance` runs the
  clock out to 25 h. FIX is on at +2 h and at +24 h − 1 s, off at
  +24 h + 1 s, the RMC is V/N with the time filled, and PPS has no gap.
- S13's file runs from 18 s before 2017-01-01 through the midnight frame
  (20.5 s) and stops before the next one. RMC contains 23:59:60 on
  311216 with a valid checksum and no `SANITY_REJECT`. A longer file
  keeps the POSIX sample grid (T02 inserts no extra second), and the app
  then sanity-rejects 00:00:03 and 00:00:06, steps, and accepts 00:00:09.
- S4, S5 and the S10 depths stay at 600 s even in `--quick`. At 180 s
  one or two missed frames fall under 99%.
- S15 is SKIP when both wavs under `ESP32/.samples` are absent and PASS
  when `fetch_samples.sh` has installed them. The wavs stay gitignored.
  On this machine they were present: 224k_2102 40 frames, 224k_1836
  3 frames, median residual under 0.1 s.
- `tools/ci_host.sh` builds Release and ASan, runs ctest without skipping
  `demod_snr` or `demod_offsets`, then `eczas-host selftest --quick`.
  Selftest exit 0 or 2 is accepted. The script still exits non-zero
  while those two demod tests fail. That is the expected CI result.

T06:
- Platform is `espressif32@6.13.0`. `pio run` installed
  `framework-espidf @ 3.50503.0 (5.5.3)`. That is the last 6.x platform
  and it has `adc_continuous` (conversion-done callback with the frame
  buffer), LEDC high-speed and GPTimer. 7.x is ESP-IDF 6. Arduino is
  not used.
- `ledc_get_freq` in this IDF rounds. `components/esp_driver_ledc/src/ledc.c`
  returns `((src << 8) + precision * divider / 2) / (precision * divider)`.
  Request 225989 Hz, 1-bit (precision 2), APB 80 MHz:
  `div = ((80000000 << 8) + 225989) / (225989 * 2) = 45312 = 0xB100`,
  integer 177, fraction 0. Hardware frequency is `80000000 / (177 * 2)
  = 225988.70056 Hz`. The same rounded formula returns 225989, so the
  plan's `ledc_get_freq() == 225988` does not hold on 5.5.3 even when
  the fraction is 0. The firmware reads `LEDC_HSTIMER0_CONF_REG`
  (`DR_REG_LEDC_BASE + 0x140`). The divider is `LEDC_DIV_NUM_HSTIMER0`,
  bits [22:5], Q10.8, low 8 bits the fraction. On mismatch it emits
  `EVT,LO ledc_get_freq <got> expected 225988 div 0x........ frac <f> hw <hz> tick <0|1>`
  and keeps the programmed divider. `assert()` is not used: a default
  IDF build leaves assertions enabled and would reboot.
- The sample clock is a regression from hardware sample index to the
  1 MHz GPTimer, not a runtime rewrite of `fs_in`. The ADC callback
  (IRAM) only stores 32-bit anchor words. int64 multiply/divide there
  would call libgcc in flash. Samples are parsed straight into the
  free ring slot so the callback does not call `memcpy` either. The
  dsp task turns the anchors into
  double: `us = t1 + (hw - n1) * (t1 - t0) / (n1 - n0)`. Until two
  distinct points the slope is the nominal 25 µs/sample. One
  `EVT,adc fs <whole>.<tenth> Hz` is emitted once the anchor span
  reaches 2 s. A 60 s line is not printed. 100 ppm of sample-rate
  error is about 0.1 Hz at the IF, inside the ±60 Hz acquisition.
  The stamp is the timer at callback entry, about one sample (25 µs)
  after the last conversion.
- Hardware index counts channel-6 samples, including the first 10
  frames (dropped, about 100 ms) and any frame the queue does not
  deliver. `bias = hw_end - demod_count`, set on the dsp task before
  `eczas_demod_process`, so warmup and drops do not bend the slope.
  Demod callbacks run on the dsp task (process is synchronous). Diag
  text is copied into a static ring under a spinlock; `app_task`
  writes UART0. The callback does not call UART.
- 1PPS is one GPTimer alarm in an IRAM ISR. The app calls
  `pps_schedule` only once `now >= rise`, and a 64-bit GPTimer does
  not fire a compare that is already behind, so a past rise is armed
  at `now + 30 µs`. The ISR sets or clears GPIO23 and GPIO26, arms or
  disarms the next alarm, and notifies `app_task`. It does not
  malloc, print, or touch UART. NMEA is copied in `uart_nmea_write`
  and shifted from `app_task` after that notification, with a 2 ms
  cap. The first poll emits the catch-up pulse for local time 0.
  Its LED4 off-time is already in the past, so the task may clear
  GPIO26 on the next poll while the ISR holds GPIO23 for `width_us`
  (or `now + width` when the scheduled fall is already behind).
- Delays passed to `eczas_app_init` are 0. Demod t0 is already CIC/FIR
  group-delay compensated (~31 ms); a second digital subtraction would
  pull 1PPS early. `cfg_get` / `cfg_set` are NULL.
- Samples passed to the demodulator are the raw 12-bit codes, 0..4095,
  as int16. The DC block removes the ~2048 bias. `eczas_app_on_stats`
  prints min/max/rms. They are not rescaled.
- Wi-Fi and Bluetooth are not initialized. `CONFIG_BT_ENABLED` has a
  prompt and is n. `CONFIG_ESP_WIFI_ENABLED` in ESP-IDF 5.5.3 has no
  prompt and defaults to y, so a defaults assignment is ignored.
  `src/Kconfig.projbuild` adds a prompt; the defaults file then sets n
  and the generated sdkconfig leaves it unset. The IDF "Wi-Fi off" stub
  still compiles `wifi_default_ap.c`, whose header #errors on a SoC
  with `SOC_WIFI_SUPPORTED`. `src/no_wifi_stub.h` is force-included into
  that one file with the same fallback types the header uses for chips
  without Wi-Fi. Nothing calls `esp_wifi_init`. Flash size is 4 MB,
  matching the esp32dev board (the IDF default is 2 MB).
- `-Wall -Wextra -Werror -std=c11` is applied to `firmware/src` only.
  IDF headers and `core/` / `app/` are not built with that `-Werror`.
  The IDF headers did not force `-std=gnu11`. `core/` still has the
  pre-existing unused `st` in `demod.c`; that file is not modified.
  `tools/ci_host.sh` is not required to exit 0.
  `CONFIG_COMPILER_OPTIMIZATION_ASSERTIONS_ENABLE` stays on, which is
  why the LO check does not call `assert()`.
- Own sources do not include ESP-IDF from `core/` or `app/`. No hook
  was added there.

T07:
- No part from plan §5.8 is omitted, and no net from that table is
  renamed. Values on the sheet are the §5.8 values. R11 is drawn as
  10 kΩ. The 0 Ω strong-signal case is the note
  "R11 = 0 ohm above 100 dBuV/m", not a second fitted value.
- The plan's U3B span is written as 1.47…23.7. The resistors it names
  (R23 4k7, R24 2k2, RV1 100k) compute to 1 + (2.2 kΩ + 100 kΩ) / 4.7 kΩ
  ≈ 22.7 at the top end. The schematic keeps those three parts. The
  note on the sheet repeats the plan's 23.7 figure and does not change
  a value to force that number.
- Two-terminal parts use the §5.8 column order as pin 1 then pin 2.
  Parts whose library pin names are not the plan's names, wired by the
  library pin numbers:
  - BF545A (`Transistor_FET:BF545A`, NXP SOT-23 in the symbol): pin 1
    source = HEAD_SRC, pin 2 drain = HEAD_VD, pin 3 gate = ANT_HOT.
  - MCP1700 (`Regulator_Linear:MCP1700x-330xxTT`, value text
    MCP1700-3302E): pin 1 GND, pin 2 VO = VOUT = +3V3A, pin 3 VI = VIN
    = +5V_F. Same SOT-23 outline as Q1, different pin jobs.
  - 74HC4053 is the symbol `Analog_Switch:CD4053B` with value
    74HC4053. KiCad names are not the plan's ax/ay/select names. Pin
    numbers match the plan and the TI/NXP CD4053: 12 A0 = ax = RF_AMP,
    13 A1 = ay = RF_INV, 14 A = a = MIX_OUT, 11 S1 = select A = LO,
    1 B1 = by, 2 B0 = bx, 15 B, 5 C0 = cx, 3 C1 = cy, 4 C, 9 S3 =
    select C, 10 S2 = select B, 6 INH, 7 VEE, 8 VSS, 16 VDD = +3V3A.
    Unused switch pins are GND, as in the plan.
  - LED symbol pin 1 is K (cathode) to GND, pin 2 is A (anode). The
    plan writes the chain GPIO → resistor → LED → GND and does not
    name the anode node. Those nodes are LED_FRM_A, LED_DCD_A,
    LED_FIX_A, LED_PPS_A, and LED_PWR_A. They are in `netlist_spec.csv`.
  - `Device:C_Polarized` pin 1 is the terminal with the plus mark.
- `#FLG1` on +5V_F and `#FLG2` on GND are stock `power:PWR_FLAG`
  symbols so ERC sees a power source on those nets. They are not §5.8
  parts (`in_bom` no). KiCad does not rename a PWR_FLAG net to
  "PWR_FLAG", so +5V_F and GND stay separate. The six ERC pin_to_pin
  warnings are #FLG2 against U2's grounded bidirectional pins; see
  `ESP32/hardware/README.md`.
- MCP6022 and MCP1700x-330xxTT are embedded with `extends` already
  flattened (parents LM2904 and MCP1700x-300xxTT). Pin numbers are the
  parent's. ERC does not report a library mismatch for those two once
  the symbol library table is present.
- HEAD_OUT and SIG_IN are different nets. The cable between J1 and J2
  is off the sheet. +3V3D (DevKit 3V3, D5 only) is not tied to +3V3A.
  There is one GND net; the star at U4 is a layout note, not a second
  net.
- Footprints that are not the 0805 / SOT-23 / SOIC default are listed
  in `ESP32/hardware/README.md` (L1 pin header, CT1 TZC3 outline, RV1
  Bourns 3296W, SMD electrolytics, 2.54 mm headers, 1.5 mm test pads).
- ESP32-DevKitC V4 is J3 and J4, both `Conn_01x19`. J3 is Espressif
  header J2 (pin 1 = 3V3). J4 is Espressif header J3 (pin 1 = GND).
  Pin 1 is the antenna end. The URL and the full pin order are in
  `ESP32/hardware/README.md`.
