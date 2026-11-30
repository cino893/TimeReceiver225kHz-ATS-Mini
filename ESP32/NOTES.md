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
