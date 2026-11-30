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
