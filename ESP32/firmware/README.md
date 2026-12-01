# Firmware

ESP32-DevKitC / ESP32-WROOM-32 image. PlatformIO `framework = espidf` (not Arduino). `core/` and `app/` are linked as ESP-IDF components; the HAL in `src/` is the only code that calls ESP-IDF.

Pinned platform: `espressif32@6.13.0`, which pulls `framework-espidf` 3.50503.0 (ESP-IDF 5.5.3). That is the last 6.x platform, and it has `adc_continuous`, LEDC and GPTimer. See `ESP32/NOTES.md`.

`dsp_task` (core 1) runs the demodulator. Its callbacks only copy each DCD, frame and stats event into a static queue. `app_task` (core 0) is the only caller of `eczas_app_*`. It applies a queued event when the next 1PPS, LED or FIX edge is at least 50 ms away, and again just after it writes the NMEA sentence, so a frame decode does not move the pulse or the `$`. When no edge is due, `app_task` blocks on `xQueuePeek` / `vTaskDelay` rather than spinning, keeping Core 0's 10 s task watchdog fed (`CONFIG_FREERTOS_HZ=1000` is enforced at compile time). `hal_pps_schedule` and `pps_on_alarm` share the `s_pps_mux` spinlock so re-arming disarms any stale alarm cleanly and keeps GPIO26 (LED4) locked to GPIO23 (1PPS).

## Pinout

| Signal | GPIO | Notes |
| --- | --- | --- |
| ADC | 34 | ADC1 channel 6, 12-bit, 12 dB, 40 kHz, 400-sample DMA frames |
| LO | 18 | LEDC high-speed, 1-bit, APB, requested 225989 Hz |
| 1PPS | 23 | 100 ms high, GPTimer alarm |
| NMEA TX | 17 | UART2, 8N1, 115200 unless the Kconfig choice says otherwise |
| NMEA RX | 16 | optional, pulled up |
| Diag | UART0 | GPIO1 TX / GPIO3 RX, DevKit USB, 115200 |
| LED1 FRM | 21 | active high |
| LED2 DCD | 22 | active high |
| LED3 FIX | 19 | active high |
| LED4 | 26 | active high, driven by the PPS ISR on the same register write as 1PPS |

Wi-Fi and Bluetooth are not initialized. `sdkconfig.defaults` turns both off.

## Build, flash, monitor

```
cd ESP32/firmware
pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor
```

NMEA baud is the Kconfig choice `ECZAS_NMEA_BAUD` (115200, 9600, 4800). `pio run -t menuconfig` under the "e-CzasPL receiver" menu. A preprocessor definition `ECZAS_NMEA_BAUD` overrides that choice. UART0 stays 115200.

## Lines after boot

On the USB console (UART0):

- The IDF banner, then `I (...) eczas: LO conf=0x........ div=0x........ ... get_freq=... hw=...`
- A good boot is divider `0xb100` (177.0 in Q10.8, fraction 0), tick 1 (APB), and no `EVT,LO` line. The info line may still show `get_freq` 225989: ESP-IDF 5.5.3 rounds 80 MHz / 354 = 225988.70 Hz to 225989, and that number is not a failure. `EVT,LO` is printed when the divider register is not that value, or when `ledc_timer_config` or `ledc_channel_config` returns an error.
- `I (...) eczas: ADC1 ch6 GPIO34 40 kHz frame 400`
- `I (...) eczas: tasks started`
- `I (...) eczas: adc raw 0x.... 0x....` once the first DMA buffer arrives
- About one second after conversions start, `STS,...` about once per second. `adc_min`, `adc_max` and `adc_rms` are the raw 12-bit codes (0..4095), not rescaled.
- About two seconds after the first kept frame, one `EVT,adc fs <whole>.<tenth> Hz`. A `drops N` suffix means N DMA frames did not fit in the sample queue. After that line, new queue drops print `EVT,adc drops <delta>`, at most once every 10 s. ESP-IDF's own ADC store buffer is not used (frames are read in the DMA callback), so its pool-overflow callback is not registered and does not count.
- `EVT,adc <step> failed (<err>)` means an ADC driver call failed at start-up; the handle is released and no samples arrive.
- `EVT,app call off app_task` and `EVT,evq drops N` must not appear in normal operation. The first means an `eczas_app_*` call did not run on `app_task`. The second means the demod-event queue overflowed; N is how many events were not copied onto it.

UART2 (GPIO17), not the USB console, emits `$GPRMC,,V,,,,,,,,,,N*53` once a second until FIX. The `$` is written from `app_task` after the PPS ISR notifies it.

## Not verifiable without a board

- The real ADC rate against 40 kHz, and the `EVT,adc fs` number
- LO jitter, and the silicon value of `ledc_get_freq` and `LEDC_HSTIMER0_CONF_REG`
- 1PPS against a GPS receiver, and that `$` leaves the UART within 2 ms of the GPIO edge
- NMEA baud on the wire, including 9600 and 4800
- LED polarity and wiring
- `STS` min/max/rms with a real 225 kHz signal
- That the radios are silent (the sdkconfig only shows they are compiled out)
- dsp-task stack headroom while a frame is decoded (the decode itself runs on `app_task`)
- That `EVT,app call off app_task`, `EVT,evq drops` and `EVT,adc drops` stay absent while both cores run
