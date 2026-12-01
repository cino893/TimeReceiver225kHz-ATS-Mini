# Firmware

PlatformIO `framework = espidf` (not Arduino) firmware supporting two ESP-IDF targets:

- **`seeed_xiao_esp32s3`** (Rev 2.0 default KiCad 10 PCB — Seeed Studio XIAO ESP32-S3, 8 MB flash, native USB-Serial/JTAG console, `UART_NUM_1` NMEA, `LEDC_LOW_SPEED_MODE`, ADC DMA TYPE2)
- **`esp32dev`** (legacy Rev 1.0 — ESP32-DevKitC / ESP32-WROOM-32, 4 MB flash, UART0 console, `UART_NUM_2` NMEA, `LEDC_HIGH_SPEED_MODE`, ADC DMA TYPE1)

`core/` and `app/` are linked as ESP-IDF components; the HAL in `src/` is the only code that calls ESP-IDF.

Pinned platform: `espressif32@6.13.0`, which pulls `framework-espidf` 3.50503.0 (ESP-IDF 5.5.3). That is the last 6.x platform, and it has `adc_continuous`, LEDC, and GPTimer. See `ESP32/NOTES.md`.

`dsp_task` (core 1) runs the demodulator. Its callbacks only copy each DCD, frame, and stats event into a static queue. `app_task` (core 0) is the only caller of `eczas_app_*`. It applies a queued event when the next 1PPS, LED, or FIX edge is at least 50 ms away, and again just after it writes the NMEA sentence, so a frame decode does not move the pulse or the `$`. When no edge is due, `app_task` blocks on `xQueuePeek` / `vTaskDelay` rather than spinning, keeping Core 0's 10 s task watchdog fed (`CONFIG_FREERTOS_HZ=1000` is enforced at compile time). `hal_pps_schedule` and `pps_on_alarm` share the `s_pps_mux` spinlock so re-arming disarms any stale alarm cleanly and keeps LED4 locked to 1PPS in a single bank-0 GPIO write (`W1TS`/`W1TC`).

## Pinouts

### Seeed Studio XIAO ESP32-S3 (`[env:seeed_xiao_esp32s3]`, Rev 2.0 PCB)

| Signal | XIAO Pin | GPIO | Notes |
| --- | --- | --- | --- |
| ADC | `D0` | `GPIO1` | ADC1 channel 0 (`ADC_CHANNEL_0`), 12-bit, 12 dB, 40 kHz, 400-sample DMA TYPE2 frames |
| LO | `D10` | `GPIO9` | LEDC low-speed (`LEDC_LOW_SPEED_MODE`), 1-bit, APB 80 MHz, requested 225989 Hz |
| 1PPS | `D8` | `GPIO7` | 100 ms high, GPTimer alarm (`J5` pin 3 via `R26`) |
| NMEA TX | `D6` | `GPIO43` | `UART_NUM_1`, 8N1, 115200 unless Kconfig `ECZAS_NMEA_BAUD` overrides (`J5` pin 2) |
| NMEA RX | `D7` | `GPIO44` | `UART_NUM_1`, optional, internally pulled up (`J5` pin 4) |
| Diag | USB-C | Native USB | USB-Serial/JTAG console (`CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y`, flushed via `stdout`) |
| LED1 FRM | `D1` | `GPIO2` | Active high (`D1` orange) |
| LED2 DCD | `D3` | `GPIO4` | Active high (`D2` blue) |
| LED3 FIX | `D4` | `GPIO5` | Active high (`D3` green) |
| LED4 PPS | `D5` | `GPIO6` | Active high (`D4` yellow), driven by the PPS ISR on the same register write as `GPIO7` |

### ESP32-DevKitC / ESP32-WROOM-32 (`[env:esp32dev]`, legacy Rev 1.0)

| Signal | GPIO | Notes |
| --- | --- | --- |
| ADC | `GPIO34` | ADC1 channel 6 (`ADC_CHANNEL_6`), 12-bit, 12 dB, 40 kHz, 400-sample DMA TYPE1 frames |
| LO | `GPIO18` | LEDC high-speed (`LEDC_HIGH_SPEED_MODE`), 1-bit, APB 80 MHz, requested 225989 Hz |
| 1PPS | `GPIO23` | 100 ms high, GPTimer alarm |
| NMEA TX | `GPIO17` | `UART_NUM_2`, 8N1, 115200 unless Kconfig `ECZAS_NMEA_BAUD` overrides |
| NMEA RX | `GPIO16` | `UART_NUM_2`, optional, internally pulled up |
| Diag | `UART0` | `GPIO1` TX / `GPIO3` RX, DevKit USB-UART bridge, 115200 |
| LED1 FRM | `GPIO21` | Active high |
| LED2 DCD | `GPIO22` | Active high |
| LED3 FIX | `GPIO19` | Active high |
| LED4 PPS | `GPIO26` | Active high, driven by the PPS ISR on the same register write as `GPIO23` |

Wi-Fi and Bluetooth are not initialized. Shared `sdkconfig.defaults` turns both off; target-specific flash size and console settings live in `sdkconfig.defaults.esp32s3` and `sdkconfig.defaults.esp32`.

## Build, flash, monitor

### Seeed Studio XIAO ESP32-S3 (Rev 2.0 default PCB)

```sh
cd ESP32/firmware
pio run -e seeed_xiao_esp32s3
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3
```

### ESP32-DevKitC V4 (legacy Rev 1.0)

```sh
cd ESP32/firmware
pio run -e esp32dev
pio run -e esp32dev -t upload
pio device monitor -e esp32dev
```

NMEA baud is the Kconfig choice `ECZAS_NMEA_BAUD` (`115200`, `9600`, `4800`), configured with `pio run -e <env> -t menuconfig` under the "e-CzasPL receiver" menu. A preprocessor definition `ECZAS_NMEA_BAUD` overrides that choice. The diagnostics console (USB-Serial/JTAG on `seeed_xiao_esp32s3`, UART0 115200 on `esp32dev`) is independent of the NMEA baud rate.

## Lines after boot

On the USB console (native USB-Serial/JTAG on `seeed_xiao_esp32s3`, or UART0 on `esp32dev`):

- The IDF banner, then `I (...) eczas: LO conf=0x........ div=0x........ ... get_freq=... hw=...`
- A good boot is divider `0xb100` (177.0 in Q10.8, fraction 0), `tick=1` (APB), and no `EVT,LO` line. The info line may still show `get_freq` 225989: ESP-IDF 5.5.3 rounds 80 MHz / 354 = 225988.70 Hz to 225989, and that number is not a failure. `EVT,LO` is printed when the divider register (`LEDC_LSTIMER0_CONF_REG` on ESP32-S3, `LEDC_HSTIMER0_CONF_REG` on ESP32) is not that value, or when `ledc_timer_config` or `ledc_channel_config` returns an error.
- `I (...) eczas: NMEA UART1 115200 8N1 TX 43 RX 44` (`seeed_xiao_esp32s3`) or `NMEA UART2 115200 8N1 TX 17 RX 16` (`esp32dev`)
- `I (...) eczas: ADC1 ch0 GPIO1 40 kHz frame 400` (`seeed_xiao_esp32s3`) or `ADC1 ch6 GPIO34 40 kHz frame 400` (`esp32dev`)
- `I (...) eczas: tasks started`
- `I (...) eczas: adc raw 0x.... 0x....` once the first DMA buffer arrives
- About one second after conversions start, `STS,...` about once per second. `adc_min`, `adc_max`, and `adc_rms` are the raw 12-bit codes (`0..4095`), not rescaled.
- About two seconds after the first kept frame, one `EVT,adc fs <whole>.<tenth> Hz`. A `drops N` suffix means `N` DMA frames did not fit in the sample queue. After that line, new queue drops print `EVT,adc drops <delta>`, at most once every 10 s. ESP-IDF's own ADC store buffer is not used (frames are read in the DMA callback), so its pool-overflow callback is not registered and does not count.
- `EVT,adc <step> failed (<err>)` means an ADC driver call failed at start-up; the handle is released and no samples arrive.
- `EVT,app call off app_task` and `EVT,evq drops N` must not appear in normal operation. The first means an `eczas_app_*` call did not run on `app_task`. The second means the demod-event queue overflowed; `N` is how many events were not copied onto it.

The dedicated NMEA UART (`UART_NUM_1` on `GPIO43` for `seeed_xiao_esp32s3`, `UART_NUM_2` on `GPIO17` for `esp32dev`) emits `$GPRMC,,V,,,,,,,,,,N*53` once a second until FIX. The `$` is written from `app_task` after the PPS ISR notifies it.

## Not verifiable without a board

- The real ADC rate against 40 kHz, and the `EVT,adc fs` number
- LO jitter, and the silicon value of `ledc_get_freq` and `LEDC_LSTIMER0_CONF_REG` / `LEDC_HSTIMER0_CONF_REG`
- 1PPS against a GPS receiver, and that `$` leaves the NMEA UART within 2 ms of the GPIO edge
- NMEA baud on the wire, including 9600 and 4800
- LED polarity and wiring
- `STS` min/max/rms with a real 225 kHz signal
- That the radios are silent (the sdkconfig only shows they are compiled out)
- `dsp_task` stack headroom while a frame is decoded (the decode itself runs on `app_task`)
- That `EVT,app call off app_task`, `EVT,evq drops`, and `EVT,adc drops` stay absent while both cores run
