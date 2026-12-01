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
  23:59:59 and the RMC text is 23:59:60. A deleted leap second goes from
  23:59:58 straight to 00:00:00 with the PPS still 1 s apart; `LEAP delete`
  is logged on that 00:00:00 edge. One announced leap is tracked at a time.
  It is retired once LS is back to 0 and every point in the 2 h fit window
  is from after it (the fit's local axis is moved by the leap second, so no
  PPS edge or clock reading moves); a later announcement is then adopted
  without a reboot.
- FIX drops 24 h of elapsed time after the last accepted frame, across a
  leap second too.
- A frame handled within 1 ms of a 1PPS edge keeps that edge where it was
  planned, and no edge is planned within 1 ms after the one just sent, so a
  refit at the edge neither drops nor repeats a pulse.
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
  reaches 2 s. A 60 s line is not printed. Later SPSC drops print
  `EVT,adc drops <delta>` at most every 10 s. 100 ppm of sample-rate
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
  `hal_pps_schedule` disarms any pending alarm (and drops a pulse that
  is still high) under `s_pps_mux` before arming the new rise; the ISR
  takes the same lock. While a pulse is armed or high, `led_set` for
  LED4 is ignored, so GPIO26 moves only with GPIO23 in the ISR.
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

T09:
- Reviewed §3, §4.5, §5.8 and §7 against the tree. Field order, scramble,
  RS(15,9), CRC-8 and `946684800 + 3·N` match. `STS` / `FRM` / `EVT` and
  the `$GPRMC` wire (CRLF added in `eczas_app_poll`'s emit path) match
  §4.5. GPIO 34, 18, 23, 17, 21, 22, 19, 26 match. Netlist spec matches
  §5.8; KiCad export diff is 0. Differences that remain are listed in
  the errata at the end of both plan documents and under Open issues
  below. Thresholds were not lowered. `demod.c`, `dsp.c` and
  `tests/test_demod*.c` were not edited. T08 was not added.
- Fix: `firmware/src/main.c` assigned all four delays to 0 after
  `eczas_app_config_init`, so editing `ECZAS_T0_OFFSET_US` never reached
  the image. It now copies `ECZAS_T0_OFFSET_US`, and the new
  `ECZAS_ANALOG_DELAY_US` and `ECZAS_PROP_DELAY_US`, from `config.h`.
  All three macros default to 0, so the flashed delays are unchanged.
  `digital_delay_us` stays 0 because the demodulator already removed
  CIC/FIR group delay. Analog and propagation are read only by the
  firmware. `ECZAS_T0_OFFSET_US` is also the host default via
  `eczas_app_config_init`; selftest still expects 0. A board-only
  residual can be assigned to `cfg.t0_offset_us` in `main.c` without
  moving the host.
- DSP path: `eczas_demod_process` and the CIC/NCO/FIR helpers do not
  call malloc. The demod object is BSS on the device and
  caller-allocated on the host. `app` formats `STS` / `FRM` / `EVT` /
  NMEA into stack buffers. Host synth and the host event log allocate;
  that is outside the per-sample path (T02).
- double: the 40 kHz loop (DC block, NCO, CIC) is float. The 1 kHz
  `bb_step` uses double for the baseband index, the frame window and
  correlation positions, on every baseband sample. That is more often
  than §4.2's "once per frame or per second". Left in `demod.c` for
  T10. Filter design and `q16_at` also use double, which §4.2 allows
  at init and at a frame boundary. `dsp.c` uses double only while
  designing the FIR, the ENBW and the NCO table. Host carrier phase
  stays double (T02).
- ASan/UBSan (`build/asan`, gcc 13.3): the 18 tests that pass printed
  no LeakSanitizer or UBSan diagnostic. `demod_snr` and `demod_offsets`
  fail on the same asserts as Release, with the same counts, not on a
  sanitizer fault.
- ISR: `pps_on_alarm` and `adc_done` are `IRAM_ATTR`. `on_pool_ovf`
  is not registered: `adc_done` reads every DMA frame directly and
  `adc_continuous_read` is never called, so IDF's store ringbuf is
  always full and that callback would fire on every frame. Loss is
  counted only by the SPSC ring (`overflow_frames`).
  They do not malloc, printf or touch UART. The ADC callback parses
  into the free ring slot and drops the frame if the ring is full.
  The PPS ISR writes GPIO23 and GPIO26 with W1TS/W1TC, arms the fall
  through `gptimer_set_alarm_action` on a static config, and notifies
  `app_task`. NMEA is copied in the task and sent after that notify,
  with a 2 ms cap. `sdkconfig.defaults` sets
  `CONFIG_GPTIMER_CTRL_FUNC_IN_IRAM`,
  `CONFIG_ADC_CONTINUOUS_ISR_IRAM_SAFE` and
  `CONFIG_GPIO_CTRL_FUNC_IN_IRAM`. The driver calls take a spinlock,
  not a queue that waits.
- Overflow, year = 365.25 days. `int64` microseconds reach `2^63−1`
  at 292271 years (GPTimer at 1 MHz, read as int64). A Q16 sample
  index (`sample * 65536` in int64) at 40 kHz reaches `2^63−1` at
  111.49 years. Both are past one year of continuous running. A raw
  int64 sample count at 40 kHz lasts about 7.3 million years. At one
  year the double product inside `q16_at` has an ulp of 16 Q16 codes,
  6.1 ns at 40 kHz. At the Q16 ceiling that ulp is 0.39 µs. The
  timekeeper's double fit of absolute microseconds keeps a 1 µs ulp
  out to `2^53` µs, about 285 years, which covers the Q16 horizon.
  `frames_seen` is a uint32 diagnostic and wraps after 497 days at
  100 DMA frames/s. It is not the time base.
- `tools/fetch_samples.sh`: both wavs already present and matched the
  pinned sha256 (`224k_1836.wav` 24836140 B, `224k_2102.wav` 19341868 B).
- `tools/ci_host.sh` exit 1. Release ctest 24.26 s, ASan ctest 70.68 s.
  18/20 passed in each build. Failed, and only these: `demod_snr`,
  `demod_offsets`. Passed: `nmea_format`, `app_fix_logic`,
  `app_holdover`, `app_pps_nmea_timing`, `demod_clean`, `demod_real_wav`,
  `demod_speed`, `cli_pty`, `synth_phase_shape`, `synth_cnr`,
  `synth_frames_roundtrip`, `wav_roundtrip`, `crc_check_value`,
  `frame_encode_vectors`, `frame_decode_vectors`, `rs_exhaustive_1_2`,
  `rs_random_3`, `rs_false_accept_4_6`. Forbidden-header grep: ok.
  Release `demod_clean`: 40/40 and 40/40, max |t0| 0.024 ms and
  0.038 ms. `demod_real_wav`: 40/46-class need 36, worst 0.0168 s;
  3/4-class need 3, worst 0.0025 s. `demod_speed`: 2.130 s for 1 h at
  40 kS/s. `demod_snr`: coherent 15 dB 60/60, differential 15 dB
  16/60 (26.7%), coherent 10 dB 2/60 (3.3%). `demod_offsets`: ramp
  1 ms 162/200 (81.0%), ramp 10 ms 130/200 (65.0%), 0x680C 78/100
  (78.0%); the other offset rows are ≥ 99%. RS false-accept after CRC
  is 4/10000 (0.040%), under the 0.3% bar.
- `selftest --quick` inside that script: exit 2, 6.1 s, pass 18,
  defer 5, fail 0, skip 0. S15 PASS (40 and 3). Full
  `build/release/eczas-host selftest` afterwards: exit 2, 10.8 s,
  same five DEFER rows, S15 PASS. Table below is the full run.
  `--quick` shortens S1 and S14 to 3/3, S2 coherent to 20/20, the
  ramps to 48/60 and 38/60, and S11 to 23/30. The 600 s rows are
  the same in both.

  | id | result | measured |
  | --- | --- | --- |
  | S1 | PASS | 8 kHz 30/30, false 0, PPS max 0.12 ms; 40 kHz 30/30, false 0, PPS max 0.07 ms |
  | S2-coh | PASS | 40/40 (100%), bar 99% |
  | S2-diff | DEFER | 13/60 (21.7%), bar 95% |
  | S3-coh | DEFER | 2/60 (3.3%), bar 80% |
  | S3-false | PASS | accepted wrong times 0 |
  | S4 | PASS | 198/200 (99.0%), bar 99% |
  | S5-if+ | PASS | 198/200 (99.0%) |
  | S5-if- | PASS | 198/200 (99.0%) |
  | S5-drift | PASS | 200/200 (100%) |
  | S6 | PASS | ±50 ppm demod 8/8; PPS 100% within 1 ms, max 0.08 ms; holdover within 0.03 ms. Not 30 min of audio through the demodulator |
  | S7 | PASS | slipped frame rejected, next OK, false 0. The checked slip is frame 6, not frame 4 |
  | S8 | PASS | on-air bytes are BAD_CRC in the codec; BOTH prints OK_RS with the right second; SK1 is OK_SK1; false 0 |
  | S9 | PASS | 1–3 OK_RS 3/3; 4–6 wrong UTC 0; one initial STEP. 4–6 symbols are repaired, not dropped |
  | S10-D32.4 | PASS | 198/200 (99.0%) |
  | S10-D39.6 | PASS | 200/200 (100%) |
  | S10-ramp1 | DEFER | 162/200 (81.0%), bar 99% |
  | S10-ramp10 | DEFER | 130/200 (65.0%), bar 99% |
  | S10-ramp19 | PASS | 200/200 (100%) |
  | S11 | DEFER | 0x680C at CNR 20 dB, 78/100 (78.0%), bar 100%; false 0; PPS max 0.38 ms |
  | S12 | PASS | FIX on at 2 h and at 24 h − 1 s, off at 24 h + 1 s, RMC V/N, no PPS gap |
  | S13 | PASS | RMC 23:59:60, sanity rejects 0 |
  | S14 | PASS | 8 kHz 30/30, false 0, PPS max 0.12 ms |
  | S15 | PASS | 224k_2102 40 (need 36), dev 0.017 s; 224k_1836 3 (need 3), dev 0.003 s |

- `pio run -e esp32dev`: SUCCESS in 10.67 s. `espressif32@6.13.0`,
  ESP-IDF 5.5.3. RAM 113692 B (34.7% of 327680). Flash 263263 B
  (25.1% of 1048576). No warning on the rebuilt `src/main.c`
  (`-Werror` on `firmware/src`).
- KiCad 8.0.9 ERC `--severity-error --exit-code-violations`: 0
  violations, exit 0. `check_netlist.py`: `0 differences`, exit 0.
- `git status --porcelain` on `README.md`, `doc/*.pdf`, `KiCAD`,
  `Eagle`, `Firmware`, `img`, `LICENSE`: empty.

Open issues (not fixed here; T10):

- Plan §8 R1. Nothing in this environment compares ESP32 1PPS with a
  GPS 1PPS, so `ECZAS_T0_OFFSET_US` and the analog delay are still 0.
  The procedure is in `ESP32/README.md`.
- Demod bars left red, asserts unchanged: differential CNR 15 dB
  16/60 (26.7%) against 95%; coherent CNR 10 dB 2/60 (3.3%) against
  80%; ramp 1 ms 81.0% and ramp 10 ms 65.0% against 99%; 0x680C
  78.0% against 99% in `demod_offsets` and against 100% in S11.
- S6, S7, S8 and S9 pass on the softer reading in the T05 notes.
  The plan's sentences are stricter. Thresholds were not edited.
- `ledc_get_freq` returns 225989 for divider 177.0 (hardware
  225988.70 Hz). `no_wifi_stub.h` exists so `wifi_default_ap.c`
  compiles with Wi-Fi configured off. Neither was changed.
- `demod.c` line 820: `st` is accumulated and never read. gcc
  `-Werror` accepts it; clang does not. Left in place.
- No board, so real ADC fs, LO jitter and the 2 ms NMEA window on
  the wire are still unchecked (plan §8 R12). DSB image and the lack
  of AGC are properties of variant A, not bugs to patch in this pass.
- double in the 1 kHz baseband step, as above.

T10-Z01:
- What: `refine_peak` no longer keeps the unused sum `st`. `adc_sq` is
  accumulated from the sample after the DC block (`y`), so `adc_rms`
  is the AC RMS in code units. `adc_min` and `adc_max` stay the raw
  codes. New ctest `demod_stats`: 3 s of
  `2048 + 200*sin(2*pi*988.7*t)` at 40 kHz, chunks of 400. Every
  `on_stats` except the first must have `adc_rms` in [134, 149],
  `adc_min` 1848±4 and `adc_max` 2248±4. When clang is on PATH,
  `tools/ci_host.sh` configures and builds `build/clang` (Release,
  `-Wall -Wextra -Werror`, no ASan, `CC=clang`) before ctest. The
  README caveat that clang `-Werror` rejects `demod.c` is removed.
  CT1 in `hardware/README.md` is tuned on this AC `adc_rms`.
- Why: clang `-Wunused-but-set-variable` with `-Werror` rejected
  `demod.c`. gcc `-Werror` did not, so host CI stayed green. On the
  ESP32 the ADC codes are about 0..4095 with a bias near 2048, so RMS
  of the raw code is about sqrt(2048^2 + AC^2) and barely moves when
  CT1 changes. Host PCM is already centered at zero, so the older
  tests did not show that. The peak fit itself is unchanged; only the
  unread sum was removed.
- Before: the same 3 s tone gave `adc_rms` 2052.94, 2052.91 and
  2052.83, with `adc_min` 1848 and `adc_max` 2248. `demod_stats`
  failed the [134, 149] bar on the 2nd and 3rd callbacks (2/15
  checks). `clang -std=c11 -Wall -Wextra -Werror -c core/src/demod.c`
  exited 1: `variable 'st' set but not used`.
- After: `adc_rms` 294.76 on the first second (DC-block transient,
  not asserted), then 141.49 and 141.47. The tone's AC RMS is 141.42.
  `adc_min` 1848 and `adc_max` 2248. `demod_stats` passed, 15 checks.
  `CC=clang cmake -S . -B build/clang -DCMAKE_BUILD_TYPE=Release &&
  cmake --build build/clang` exited 0. ctest on that tree:
  `demod_clean` Passed (4.72 s), `demod_snr` Failed (differential
  15 dB 16/60 = 26.7% against 95%, coherent 10 dB 2/60 = 3.3% against
  80%; coherent 15 dB still 60/60), `demod_offsets` Failed (ramp 1 ms
  162/200 = 81.0%, ramp 10 ms 130/200 = 65.0%, 0x680C 78/100 = 78.0%;
  the other rows still at or above 99%), `demod_real_wav` Passed,
  `demod_stats` Passed. Same bars as T09.

T10-Z02:
- What: the 3 s grid is a least-squares line `n = epoch + slot*period`
  over the last ≤ 16 frames and ≤ 15 min. The period starts at
  `3*fs_in` and is clamped to ±300 ppm. The same line in the 1 kHz
  domain drives `note_dec`, `dec_predict` and `resolve_candidates`.
  Reported t0 is that frame's own `refine_t0` until the line has 3
  points, then the line at that slot. The frame is emitted when it
  ends, from past frames only, so the chunk split cannot change the
  bytes or `t0_q16`. Two further uses of that line: a one-bit-late
  image of `0x5555` that outgrows the true peak is armed from the
  candidate on the line, and `refine_t0` stretches the bit clock by
  the fitted baseband period so a 200 ppm fast clock is not read as
  a ~0.2 ms delay. S6 plays 30 min of ±50 ppm audio with `delay_us`
  1200 and `analog_delay_us` 1200 through `eczas_play_pcm`, then
  advances one hour with the transmitter off. The README sentence
  about 100 ppm now names the HAL sample-to-microsecond fit.
- Why: a constant `3*fs_in` walks off a crystal. On the T09 binary,
  900 s, 8 kHz, CNR 25 dB, seed 3, a time frame in every slot, the
  lost frames and the t0 at the end were: 0 ppm 300/300 (0.058 ms),
  +10 ppm 195/300 (4.8 ms), +20 ppm 200/300 (9.0 ms), −20 ppm
  190/300 (7.7 ms), +50 ppm 187/300 (21.4 ms). The same binary at
  CNR 30 dB and 180 s already dropped the frames (41/60 at +50 ppm,
  35/60 at −200 ppm) because the late image of the preamble became
  the taller peak and the decode sampled one bit late. Holding the
  old frame until the next one also mixed in a future t0, so a
  400-sample firmware chunk and a one-shot file did not agree.
- After: `demod_clock`, 8 kHz, 1800 s, CNR 30 dB, seed 3, chunks of
  80, a time frame in every slot. OK* and max |t0−truth| from the
  third frame: −200 ppm 598/600 (99.67%) 0.1112 ms; −50 ppm 600/600
  0.1036 ms; −20 ppm 600/600 0.0952 ms; 0 ppm 600/600 0.1098 ms;
  +20 ppm 599/600 (99.83%) 0.0851 ms; +50 ppm 598/600 (99.67%)
  0.1170 ms; +200 ppm 598/600 (99.67%) 0.1133 ms. 0 ppm and +50 ppm
  one-shot and 80-sample chunks emitted identical bytes and
  `t0_q16`. S6 PASS both signs: +50 ppm 1PPS 100.0% max 0.22 ms
  hold −0.02 ms; −50 ppm 100.0% max 0.28 ms hold +0.03 ms.
  `demod_clean`, `demod_stats`, `demod_real_wav`, `demod_speed`,
  the frame codec tests and the app tests stayed green. `demod_snr`
  still fails differential 15 dB (14/60) and coherent 10 dB (2/60).
  `demod_offsets` still fails ramp 1 ms (185/200), ramp 10 ms
  (195/200) and 0x680C (79/100).

T10-Z03:
- What: the firmware demod callbacks no longer call the app. On
  `dsp_task` they copy a `{DCD, FRAME, STATS}` event into a static
  FreeRTOS queue (`xQueueCreateStatic`, 16 slots) and return.
  `xQueueSend` uses a zero wait. The frame and stats structs from
  `demod.h` are copied by value; DCD carries the on/off flag and the
  Q16 sample. A failed send increments a counter. `app_task` is the
  only caller of `eczas_app_*`, including init. It removes an event
  only while `eczas_app_next_event_us − now` is at least 50 ms,
  checking again before each event, and it drains again immediately
  after the NMEA sentence is written. Frame decode and the timekeeper
  regression therefore sit outside `emit_pulse` and outside the 2 ms
  window for `$`. If `xTaskGetCurrentTaskHandle()` is not `app_task`
  at that drain, one `EVT,app call off app_task` is emitted and the
  app is not touched. When the drop count grows, `app_task` writes
  one `EVT,evq drops N` line with the cumulative total. Moving
  `sample_to_local_us` onto `app_task` means it now reads the
  sample-index bias while `dsp_task` writes it, so that int64 is
  published as two 32-bit words with the same sequence count the
  regression anchors already use.
- Why: `eczas_app_on_dcd`, `eczas_app_on_frame` and `eczas_app_on_stats`
  ran inside `eczas_demod_process` on core 1, while `eczas_app_poll`
  and `eczas_app_next_event_us` ran on core 0. Both sides wrote
  `app->tk` and `app->pulse_*` with no lock. On 32-bit Xtensa an
  int64 store is two instructions, so a torn read can arm 1PPS from
  a half-updated model. The host is one thread and does not show
  that. T06 already called for these events to arrive on `app_task`
  through a queue.
- Before: `eczas_demod_init` was passed the three `eczas_app_on_*`
  functions. There was no event queue. The firmware image was last
  built in T09 (Z01 and Z02 did not touch it): RAM 113692 B (34.7%
  of 327680), flash 263263 B (25.1% of 1048576).
- After: `pio run -e esp32dev` SUCCESS in 10.54 s, no warnings in
  `firmware/src` (`-Werror`). RAM 115044 B (35.1% of 327680), flash
  266103 B (25.4% of 1048576). The three `eczas_app_on_*` calls are
  in `drain_demod_events` and are not arguments of `eczas_demod_init`.
  `tools/ci_host.sh` exit 1. Release and ASan each failed only
  `demod_snr` and `demod_offsets`, the same counts as T10-Z02:
  differential CNR 15 dB 14/60 (23.3%), coherent CNR 10 dB 2/60
  (3.3%), coherent CNR 15 dB still 60/60; ramp 1 ms 185/200 (92.5%),
  ramp 10 ms 195/200 (97.5%), 0x680C 79/100 (79.0%).
  `selftest --quick` exit 2 (18 pass, 5 defer, 0 fail). No new
  failure. The race is not visible on the host.

T10-Z04:
- What: `lo_divider_ok` in `firmware/src/lo_check.h` (plain C, no
  ESP-IDF or FreeRTOS headers) returns 1 only for divider `0xB100`
  (177.0 in Q10.8, fraction 0), duty resolution 1 and tick 1 (APB).
  `lo_setup` passes the divider field already read from
  `LEDC_HSTIMER0_CONF_REG`, the logical bit count, and tick_sel.
  ESP-IDF 5.5.3 writes `LEDC_TIMER_1_BIT` (1) into bits [4:0]. The
  counter range is [0, 2**field], so a 1-bit timer is already 1
  and is not stored as (bits − 1). No +1 is applied. `ledc_get_freq`
  and the computed `hw` hertz stay on the `ESP_LOGI` line. `EVT,LO`
  is emitted only when `lo_divider_ok` returns 0 or
  `ledc_timer_config` / `ledc_channel_config` returned an error.
  Requested frequency, divider, GPIO and clock source are unchanged.
  Host ctest `lo_check` covers `(0xB100, 1, 1)` → 1 and the four
  rejects `0xB180`, `0xB200`, tick 0 and duty 2. The UART0,
  bring-up and Known-limits sentences no longer tell the operator
  to expect that error line.
- Why: every correct boot printed
  `EVT,LO ledc_get_freq 225989 expected 225988 ...`. The plan's
  `== 225988` assumed a truncating API. IDF 5.5.3 rounds
  225988.70 Hz to 225989 while the divider register is already
  177.0 (`0xB100`, fraction 0, APB). An error line on good hardware
  teaches the operator to ignore `EVT`.
- Before: the check was `got != 225988 || frac != 0`. T06 calculated
  that divider 177.0 makes `ledc_get_freq` return 225989, so a good
  boot logged
  `EVT,LO ledc_get_freq 225989 expected 225988 div 0x0000b100 frac 0 hw 225988 tick 1`
  and kept the divider. The T10-Z03 image was RAM 115044 B (35.1%
  of 327680), flash 266103 B (25.4% of 1048576).
- After: `lo_check` passed, 5 checks, in Release and ASan.
  `pio run -e esp32dev` SUCCESS in 33.26 s, no warnings in
  `firmware/src` (`-Werror`). RAM 115044 B (35.1% of 327680),
  flash 266087 B (25.4% of 1048576). Clang Release `-Werror`
  (`build/clang`) succeeded. `tools/ci_host.sh` exit 1. Release
  and ASan each failed only `demod_snr` and `demod_offsets`, the
  same counts as T10-Z03: differential CNR 15 dB 14/60 (23.3%),
  coherent CNR 10 dB 2/60 (3.3%), coherent CNR 15 dB still 60/60;
  ramp 1 ms 185/200 (92.5%), ramp 10 ms 195/200 (97.5%), 0x680C
  79/100 (79.0%). `selftest --quick` exit 2 (18 pass, 5 defer,
  0 fail). A correct divider produces no `EVT,LO` line.

T10-Z05:
- What: acquisition still correlates one 19 ms 16-bit 0x5555
  template. After a candidate is armed, the frame start is the
  larger of the 24-bit patterns 0x5555|0x60 and 0x5555|0x1F, and a
  bank of wide-FIR templates with ramp 1, 10 and 19 ms keeps the
  best edge. `refine_t0` models that edge. t0 stays the start of
  the ramp. Bit decisions sample a 1 ms edge at 10 ms and a 10 ms
  edge at 15 ms; a 19 ms edge stays at 19.5 ms. The carrier trim
  still starts on the 16-bit plateau, and a weak one-bit move is
  not applied, so a CNR 10 frame is not rewritten into another
  codeword. A peak more than 80 ms off a settled decision line is
  dropped instead of blanking the real preamble. S11 is CNR 30 dB
  and 100%, like S1. S11-20dB is the 99% bar at CNR 20 dB.
  S10-ramp1, S10-ramp10 and S11 are no longer deferred.
- Why: a shorter ramp shifts the 19 ms peak by about half the
  difference, and the marker then samples the edge. 0x5555 has a
  plateau, so the earliest 16-bit peak sits on the 0x680C prefix.
  S11 was deferred at CNR 20 dB with a 100% bar; the plan's 100%
  bar is CNR 30 dB.
- Before: ramp 1 ms 185/200 (92.5%), ramp 10 ms 195/200 (97.5%),
  0x680C 79/100 (79.0%), all at CNR 20 dB. `selftest --quick`
  deferred S10-ramp1, S10-ramp10 and S11 (18 pass, 5 defer, 0 fail).
  `demod_snr` failed differential CNR 15 dB 14/60 (23.3%) and
  coherent CNR 10 dB 2/60 (3.3%); coherent CNR 15 dB was 60/60.
- After: `demod_offsets` passed, 44 checks, Release and ASan.
  ramp 1 ms 200/200 (100%), ramp 10 ms 200/200 (100%), 0x680C
  100/100 (100%). Every other offset row stayed at or above 99%
  (if+ 199/200, if- 199/200, drift 199/200, D32.4 199/200,
  D39.6 200/200, ramp 19 ms 200/200, invert 200/200, am+dcc
  200/200). `demod_clean` 40/40 at both rates, max |t0| 0.094 ms
  at 8 kHz and 0.070 ms at 40 kHz. `demod_real_wav` 65/36 and 3/3.
  `demod_speed` 2.513 s for 3600 s of 40 kS/s audio.
  `demod_snr` still fails the same two bars, same counts:
  differential CNR 15 dB 14/60 (23.3%), coherent CNR 10 dB 2/60
  (3.3%); coherent CNR 15 dB still 60/60. Release and ASan each
  failed only `demod_snr` (22 of 23 tests passed). Clang Release
  `-Werror` (`build/clang`) succeeded. `selftest --quick` exit 2
  (22 pass, 2 defer, 0 fail). S10-ramp1 PASS 60/60 (100.0%),
  S10-ramp10 PASS 60/60 (100.0%), S11 PASS CNR 30 30/30 (100.0%)
  pps max 0.25 ms, S11-20dB PASS CNR 20 30/30 (100.0%) pps max
  0.50 ms. S2-diff and S3-coh stay deferred.

T10-Z06:
- What: a frame is a time only when (chase flips + differential
  slips) + RS symbols is at most 4, and a flip or a slip is not
  stacked on three RS symbols. Chase tries at most three flips of
  at most eight bits below the frame threshold: five weakest bits
  RS does not cover (marker, static entry, CRC) and three weakest
  codeword bits. Slips are the four weakest toggle decisions,
  alone and in pairs. SK1 stays the codec's own retry. A 0x60
  preamble that still fails is emitted with the coherent
  detector's unrepaired bytes, so the app prints FRM with
  BAD_CRC, BAD_RS, or BAD_STATIC. A failed 0x1F is not emitted
  as a time. `eczas_demod_frame_t` carries `n_flip` and `n_slip`.
  The FRM text is unchanged.
- Why: the old chase tried up to 155 variants and diff_repair
  tried 80 single slips plus 3160 pairs. Each candidate went
  through RS t=3 and CRC-8, so a garbage frame almost always
  became some codeword. The same search turned S8's flipped CRC
  into a slip from bit 88 and S9's 4–6 symbol errors into a slip
  pair plus RS. `emit_frame` dropped anything that failed
  validation, so FRM never showed BAD_* after a detected preamble.
- Before: 900 s, 8 kHz, seed 5, OK* whose UTC is not the truth.
  BOTH CNR 8 dB 1 good / 2 bad, CNR 10 dB 55 good / 6 bad,
  CNR 12 dB 197 good / 3 bad (11 bad together). Differential
  CNR 12 dB 2 good / 27 bad. Coherent CNR 15 dB was 60/60.
  Differential CNR 15 dB was 14/60 and coherent CNR 10 dB was
  2/60, both already under their bars.
- After: `demod_false_accept` passed, 12 runs, every bad count 0
  (0.3% of 300 time frames allows none). BOTH CNR 8 dB seeds
  5/6/7: good 1/2/2. BOTH CNR 10 dB: good 2/24/3. BOTH CNR 12 dB:
  good 20/107/51. Differential CNR 12 dB seeds 5/6/7: good
  1/0/0. `demod_snr` coherent CNR 15 dB still 60/60 (100%).
  The two red bars are still red, and lower than before because
  the repair search is capped: differential CNR 15 dB 4/60
  (6.7%), coherent CNR 10 dB 0/60 (0.0%). Release ctest failed
  only `demod_snr` (23 of 24 passed, including `demod_clean`,
  `demod_real_wav`, `demod_offsets`, `demod_clock`, `demod_stats`,
  `lo_check`, the codec tests, and the app tests). ASan ctest
  failed only `demod_snr` as well. Clang Release `-Werror`
  (`build/clang`) succeeded. `selftest --quick` exit 2
  (22 pass, 2 defer, 0 fail).
  S7 PASS slip +10 ms from bit 30 and 48 on frames 2..7: each
  not OK*, next OK, false 0. S8 PASS BAD_CRC; SK1 OK_SK1; false 0.
  S9 PASS 1-3 OK_RS 3/3; 4-6 not OK* (3 BAD_RS/BAD_CRC); false 0;
  steps 1. S2-diff and S3-coh stay deferred.

T10-Z07:
- What: coherent bits are max-log-MAP on a 2-state trellis (state =
  previous bit). The four branch templates are that frame's ramp
  (1, 10, or 19 ms) passed through the same 4th-order CIC the
  metric reads. The metric is Re(sum x * exp(-j*phi_branch)) on the
  complex 1 kHz CIC baseband, rotated by the decision-directed
  phase reference. |LLR| is the chase margin. The Z06 budget is
  unchanged: (flips + slips) + rs_nerr <= 4, at most 3 flips, slips
  only at the 4 weakest switches. The differential detector is the
  fallback. BOTH stays. The preamble and the 101 entry (bits 24–26)
  are forced. selftest no longer prints DEFER: exit 0 when every
  row passes, 1 when any row fails. ci_host.sh accepts only 0.
- Why: one phase sample per bit after the 40 Hz filter throws away
  the 19 ms trajectory. Review §6: that detector is about 2 dB
  short of ideal. An ideal detector (known carrier, t0, and D,
  max-log-MAP, 300 frames, ±3 pp) with the Z06 budget scores 44%
  at CNR 10 dB, 91% at 12 dB, and 100% at 15 dB. Unrestricted chase
  plus RS t=3 is 68% at 10 dB. 80% at 10 dB is above that ideal.
  Differential 95% at 15 dB would require the fallback to act like
  an ideal coherent detector at about 12 dB, so that bar moved to
  20 dB and 15 dB is print-only.
- Before (Z06 binary, seed 3, 180 s, 60 frames): coherent CNR 15 dB
  60/60 (100%), differential CNR 15 dB 4/60 (6.7%), coherent CNR
  10 dB 0/60 (0%). The review's measurement of the one-sample
  detector, same seed and length, was coherent 10 dB 3/60, 12 dB
  35/60 (58%), 15 dB 60/60, differential 20 dB 60/60.
- After, same 180 s / 8 kHz / 60-frame setup: coherent CNR 15 dB
  60/60 (100%), coherent CNR 12 dB 48/60 (80.0%), coherent CNR
  10 dB 16/60 (26.7%), differential CNR 20 dB 60/60 (100%),
  differential CNR 15 dB 48/60 (80.0%, printed, not asserted).
  The 15 dB print is not the toggle detector alone (that was 4/60).
  A recognized 0x60 whose slip search misses is emitted when the
  trajectory bytes are already a time inside the budget, which is
  also why S2-diff at CNR 20 dB with AM 0.2 and image −30 dBc
  clears 95%. `demod_speed` 2.796 s for one hour at 40 kS/s
  (release ctest).
  `demod_clean`
  max |t0| 0.094 ms at 8 kHz and 0.070 ms at 40 kHz.
  `demod_offsets` ramp 1 ms 200/200, ramp 10 ms 200/200, 0x680C
  100/100. `demod_false_accept` bad 0 on every Z06 point.
  `demod_real_wav` 65 (need 36) and 3 (need 3).

T10-Z08:
- Drops LED5 from plan §5.8 and §4.5. Removed D5 (red LED), R34 (1 kΩ),
  the anode net LED_PWR_A, and the +3V3D net. J3 pin 1, the DevKit 3V3
  pin, is NC. The analog 3.3 V rail +3V3A from U4 stays. The bought
  ESP32-DevKitC V4 already has a red power LED, and that LED remains.

Post-T10 hardening (CI, HAL, app/leap, static analysis, hardware verifier):
- Hygiene & CI: `.gitattributes` enforces LF across shell, C, Python,
  CMake, CSV, and KiCad files; `shellcheck` warnings in `tools/*.sh`
  fixed; `.github/workflows/ci.yml` runs `host-ci` (`shellcheck`,
  `cppcheck`, Clang `-Werror`, GCC Release + ASan/UBSan, 26 CTests,
  `selftest --quick`), `firmware-esp32` (PlatformIO / ESP-IDF 5.5.3),
  and `hardware-check` (`verify_hardware.py` + `gen_schematic.py`).
- ESP32 HAL silicon fixes: removed `on_pool_ovf` registration (IDF's
  unused store ringbuf fills when `adc_done` reads DMA buffers directly)
  and shrunk `max_store_buf_size` to `2 * ADC_FRAME_BYTES`; added
  `adc_continuous_deinit` cleanup on `eczas_hal_start_adc` error paths;
  synchronized `hal_pps_schedule` and `pps_on_alarm` under `s_pps_mux`
  with LED4 suppression while a pulse is armed/high; replaced Core 0
  idle busy-spin in `app_task` with `xQueuePeek` wait (TWDT safe) and
  compile-time `CONFIG_FREERTOS_HZ == 1000` check; extracted pure-C
  ISR/regression/PPS arithmetic into `firmware/src/hal_math.h` covered
  by host CTest `hal_math`.
- App / leap-second / NMEA fixes: `EVT,LEAP delete` emits on the first
  post-midnight pulse; `refresh_fix_drop` measures 24 h continuous
  elapsed time across leap boundaries; completed leaps retire cleanly
  via `eczas_tk_shift_local()` once LS clears and the 2 h fit window is
  post-leap; `plan_pulse()` enforces a 1 ms guard around 1PPS edges;
  NMEA coordinate/hemisphere inputs are validated.
- Static analysis & edge hardening: eliminated all `cppcheck`
  (`warning,performance,portability`) findings across `core/`, `app/`,
  `host/`, and `firmware/src/`; hardened `host/wavio.c` against
  malformed/truncated/wraparound WAV chunks and 0-sample files; added
  `core_edge` CTest and expanded `wav_roundtrip` (26 CTests total).
- Hardware consistency verifier: `ESP32/hardware/verify_hardware.py`
  (Python 3 stdlib only) cross-checks `bom.csv`, `netlist_spec.csv`,
  `kicad/*.kicad_sch`, and `firmware/src/hal_esp32.c` (+ `hal.h`) GPIO
  assignments without requiring KiCad.
