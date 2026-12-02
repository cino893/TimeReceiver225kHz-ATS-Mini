# Firmware — ATS-Mini V4 & Seeed Studio XIAO ESP32-S3 (ESP-IDF 5.5.3)

Firmware w środowisku PlatformIO `framework = espidf` (czysty ESP-IDF 5.5.3, bez Arduino) wspierający **dwa cele sprzętowe** z tej samej bazy kodu DSP (`ESP32/core/` + `ESP32/app/`):

1. **`[env:ats_mini_esp32s3]` (⭐ cel główny, polecany):** kieszonkowe radio **ATS-Mini V4** (`ESP32-S3-WROOM-1`, `SI4732-A10` po I2C, ekran 8-bit i80 `320×170` z auto-detekcją `ST7789`/`GC9307`, enkoder `IO1/IO2/IO21`, bateria `IO4`, `40 kS/s` DMA na `Pin 19 = IO11 / ADC2_CH0`, wymagany do zegara lokalny patch SSB w NVS). Zobacz **[`doc/ATS_MINI.md`](../../doc/ATS_MINI.md)**.
2. **`[env:seeed_xiao_esp32s3]` (cel DIY / stacjonarny):** moduł **Seeed Studio XIAO ESP32-S3** (płytki **Rev 2.2 KiCad 10** `HEAD` + `MAIN`: `ADC1_CH0 / GPIO1`, heterodyna LO LEDC, wyjście audio PWM `D2/GPIO3`, sprzętowy 1PPS GPTimer, dedykowany `UART_NUM_1` NMEA, 4 LED). Zobacz **[`doc/START.md`](../../doc/START.md)**.

> **Chcesz po prostu wgrać firmware bez kompilowania?**
> - **1 klik w przeglądarce (Chrome / Edge — ATS-Mini V4 domyślnie):** <https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/>
> - **1 komenda z terminala (pobiera gotowy obraz z GitHub Releases):**
>   - Windows (PowerShell): `.\tools\flash.ps1` *(ATS-Mini V4)* lub `.\tools\flash.ps1 -Board xiao` *(XIAO)*
>   - Linux / macOS (Bash): `./tools/flash.sh` *(ATS-Mini V4)* lub `./tools/flash.sh --board xiao` *(XIAO)*
> - **Przewodnik główny (ATS-Mini V4):** [`doc/ATS_MINI.md`](../../doc/ATS_MINI.md) · **Poradnik DIY (XIAO):** [`doc/START.md`](../../doc/START.md)

---

## Architektura oprogramowania

Komponenty [`ESP32/core/`](../core/) i [`ESP32/app/`](../app/) są dołączane jako niezależne komponenty ESP-IDF bez żadnych nagłówków FreeRTOS/ESP-IDF. Jedyną warstwą wywołującą API ESP-IDF jest HAL w katalogu [`src/`](src/).

Przypięta wersja platformy: **`espressif32@6.13.0`**, która dostarcza `framework-espidf` 3.50503.0 (**ESP-IDF 5.5.3**) z obsługą `adc_continuous`, LEDC oraz GPTimer (szczegóły w [`ESP32/NOTES.md`](../NOTES.md)).

- **`dsp_task` (rdzeń 1)** uruchamia demodulator 225 kHz. Jego callbacki wyłącznie kopiują zdarzenia DCD, ramek i statystyk do statycznej kolejki.
- **`app_task` (rdzeń 0)** jest jedynym wątkiem wywołującym `eczas_app_*`. Przetwarza kolejkę zdarzeń, gdy do kolejnego zbocza 1PPS, LED lub zmiany stanu FIX pozostaje co najmniej 50 ms (oraz tuż po wysłaniu ramki NMEA), dzięki czemu dekodowanie ramki nie wprowadza jittera impulsu 1PPS ani znaku `$`. W stanie oczekiwania blokuje się na `xQueuePeek` / `vTaskDelay`, dbając o watchdog rdzenia 0 (`CONFIG_FREERTOS_HZ=1000` jest wymuszane podczas kompilacji).
- `hal_pps_schedule` oraz `pps_on_alarm` współdzielą spinlock `s_pps_mux`, co gwarantuje czyste rozbrojenie nieaktualnego alarmu i synchroniczne przełączanie wyjścia 1PPS oraz diody LED4 (`D4`) w pojedynczym zapisie rejestru GPIO banku 0 (`W1TS` / `W1TC`).
- **Opt-in serwer Wi-Fi + HTTP + NTP Stratum 1 na rdzeniu Core 0 (`wifi_server.c` + `net_proto.c`):** Bluetooth jest wyłączony, a **Wi-Fi pozostaje domyślnie WYŁĄCZONE przy starcie** (`CONFIG_ECZAS_WIFI_DEFAULT_ON=n`), aby zapewnić pełną ciszę RF na 225 kHz. Po włączeniu komendą USB-Serial (`WIFI ON` lub `WIFI SET <ssid> <haslo>`) radio uruchamia się z obniżoną mocą TX **11 dBm** (`CONFIG_ECZAS_WIFI_TX_POWER_DBM=11`, `esp_wifi_set_max_tx_power(44)`) i udostępnia na rdzeniu 0:
  - `GET /` — polski panel WWW z czasem UTC/PL, statusem `FIX`/`DCD`/`FRM`/`CNR` i odtwarzaczem `<audio src="/radio.wav">`,
  - `GET /api/status` — JSON z telemetrią odbiornika, statusem sieci, nazwą urządzenia (`"hostname"`) i parametrami okna nasłuchu (`"auto_sync"`, `"sync_window_min":57`, `"sync_window_dur_s":180` na ATS-Mini V4),
  - `GET /radio.wav` — asynchroniczny ciągły strumień 8 kHz 16-bit mono PCM zasilany bezblokadowym buforem kołowym SPSC (`pcm_ringbuf_t`, 4096 próbek) z rdzenia Core 1,
  - `UDP:123` — lokalny **serwer NTP Stratum 1 (RFC 5905)** z identyfikatorem referencyjnym `ECZ` (lub `Stratum 16 / INIT` przed uzyskaniem `FIX`).
  Tablica partycji [`partitions.csv`](partitions.csv) rezerwuje **2 MB** na partycję aplikacyjną `factory` (w 8 MB flash XIAO ESP32-S3) oraz 24 KB `nvs` do zapamiętywania poświadczeń Wi-Fi. Pin `PIN_ADC = GPIO1` należy do **`ADC1_CHANNEL_0`**, dzięki czemu nie występuje żaden konflikt sprzętowy z Wi-Fi na ESP32-S3. Komenda `WIFI OFF` zatrzymuje serwer NTP/HTTP i całkowicie wyłącza radio Wi-Fi.

- **Moduły specyficzne dla ATS-Mini V4 (`BOARD_ATS_MINI_V4=1`):**
  - `si4732_proto.{h,c}`, `ats_mini_font.{h,c}`, `ats_mini_ui.{h,c}` oraz `ats_mini_render.c` — czysty kod C bez zależności od ESP-IDF (w 100% testowany na hoście w `test_ats_mini.c` z ASan/UBSan, Clang `-Werror` i `cppcheck`): kodowanie komend `SI4732-A10`, parser `AM_RSQ_STATUS`, walidator `CRC-32` patcha SSB, wbudowana polska czcionka UTF-8 we Flash `.rodata` (pełne znaki `ĄĆĘŁŃÓŚŹŻąćęłńóśźż`), maszyna stanów enkodera dla 4 ekranów + dedykowanej **`Zakładki e-CzasPL`** z graficznymi checkboxami (`Serwer HTTP + Wi-Fi`, `DNR`, `Audio USB`, `Głośnik`), krzywa LiPo i renderer paskowy RGB565 `320×170`.
  - `ats_mini_si4732.{h,c}` — sterownik I2C dla `SI4732-A10` (`0x11` z fallbackiem `0x63`), strojenie 225 kHz AM / 224 kHz USB SSB z BFO oraz bezpieczny zapis/odczyt wymaganego do zegara lokalnego patcha SSB w NVS (`ssb_patch`, bez żadnych zastrzeżonych binariów w repozytorium).
  - `ats_mini_lcd.{h,c}` — sterownik 8-bit i80 `esp_lcd_panel_io_i80` z automatycznym rozpoznawaniem panelu przez `RDDID (0x04)` (`GC9307`, `ST7789-HG`, `ST7789V`), podświetleniem PWM LEDC (`GPIO38`) i niskim zużyciem RAM dzięki renderowaniu w paskach `320×17` (zero wymagań PSRAM).
  - `ats_mini_board.{h,c}` — inicjalizacja zasilania (`GPIO15`), obsługa enkodera (`IO1/IO2/IO21`), pomiar baterii (`adc_oneshot` na `GPIO4 / ADC1_CH3`), odświeżanie LCD na Core 0 oraz koordynacja `ADC2_CH0` (`GPIO11`) z opcjonalnym Wi-Fi (`WIFI ON` czysto wstrzymuje `ADC2`, a `WIFI OFF` wznawia `40 kS/s` DMA). Czysto-C planista `ats_sync_sched_*` (testowany na hoście i w parytecie C-vs-JS) co godzinę o `xx:57:00` na maks. 180 s wstrzymuje Wi-Fi + HTTP/NTP, wznawia `ADC2 (IO11)` i przywraca Wi-Fi po nowej zweryfikowanej ramce e-CzasPL lub o `xx:00:00`.

### Tryby USB (TinyUSB USB-OTG) — od `v2.2.0`

Konsola USB-Serial/JTAG jest wyłączona (`CONFIG_ESP_CONSOLE_NONE=y`): wewnętrzny PHY USB (`GPIO19/20`) obsługuje **TinyUSB** (`espressif/tinyusb 0.21.0~6` z [`src/idf_component.yml`](src/idf_component.yml), konfiguracja w [`src/tusb/tusb_config.h`](src/tusb/tusb_config.h)). Czysto-C logika (tablica trybów/PID, parser komend, wyzwalacze 1200 baud / esptool, `$GPZDA`, upsampler ×2, notch 988,7 Hz, bufor SPSC) jest w [`src/usb_mode_proto.{h,c}`](src/usb_mode_proto.c) z testem CTest `usb_mode_proto`; deskryptory, CDC, UAC1 i restart do bootloadera w [`src/usb_device.{h,c}`](src/usb_device.c). Tryb jest zapisany w NVS `eczas_usb/usb_mode` (świeży flash: `Monitor`).

| Tryb | PID (`VID 0x303A`, `bcdDevice 0x0220`) | Deskryptor | Strumień |
| --- | --- | --- | --- |
| `MONITOR` (0) | `0x4001` „e-CzasPL 225kHz Monitor” | CDC-ACM (IAD, itf 0+1, EP `0x81`/`0x02`/`0x82`) | CLI + telemetria + `ESP_LOG` + `AUD` |
| `TIME` (1) | `0x4002` „e-CzasPL 225kHz Czas NMEA” | CDC-ACM (IAD, itf 0+1) | tylko `$GPZDA` (ważny FIX) + `$GPRMC` + odpowiedzi na jawne komendy |
| `RADIO` (2) | `0x4003` „e-CzasPL 225kHz Radio” | UAC1 mikrofon (AC itf 0 + AS itf 1, ISO IN `0x83`, 34 B) | 16 kHz / 16 bit / mono |
| `RADIO_TIME` (3) | `0x4004` „e-CzasPL 225kHz Radio+Czas” | IAD{UAC1 0+1} + IAD{CDC 2+3} | audio + NMEA |

- Callback TX audio TinyUSB 0.21 (`tud_audio_tx_done_isr`) działa w **przerwaniu USB-OTG** (ścieżka `xfer_isr` sterownika audio), nie w zadaniu TinyUSB: kopiuje próbki z bufora lock-free (producent: zadanie DSP) do FIFO EP IN, bez sterty i bez blokowania.
- `BOOTLOADER`, 1200 baud (spadek DTR przy 1200), w trybie `MONITOR` także sekwencja esptool (DTR=0/RTS=1 → DTR=1/RTS=0 w < 1 s) i `Tryb wgrywania (BOOT)` w menu ATS-Mini: `tud_disconnect()`, powrót PHY do USB-Serial/JTAG (`RTC_CNTL_USB_CONF_REG`), `RTC_CNTL_FORCE_DOWNLOAD_BOOT`, `esp_restart()` → ROM `303A:1001`.
- Awaryjnie: pokrętło ATS-Mini wciśnięte przy włączaniu lub `BOOT` (`GPIO0`) na XIAO trzymany 3 s w trakcie pracy → `MONITOR`.

### Komendy sterujące przez USB (port CDC-ACM TinyUSB)

#### A. Komendy dedykowane dla ATS-Mini V4 (`[env:ats_mini_esp32s3]`)

| Komenda | Działanie |
| --- | --- |
| `ATS` | Wypisuje pełną linię telemetrii `ATS mode=... freq=... bfo=... rssi=... snr=... vol=... spk=... vbat=... pct=... patch=... panel=... adc=... wifi_pause=... sync_win=0\|1 sync_rem=<s> usb_mode=monitor\|time\|radio\|radio_time` |
| `RADIO AM` | Przełączenie na **Polskie Radio Jedynka 225 kHz AM** (działa od razu bez patcha SSB) |
| `RADIO ECZAS` | Przełączenie na tryb **e-CzasPL 224 kHz USB** + BFO (wymaga własnego lokalnego patcha SSB w NVS) |
| `RADIO LW [kHz]` | Ręczne strojenie fal długich LW (`153..279 kHz`) |
| `BFO <Hz>` | Ustawienie odstrojenia BFO (`-2000..+2000 Hz`, domyślnie `+11 Hz`) |
| `VOL <0..63>` | Ustawienie głośności `SI4732-A10` |
| `SPK ON\|OFF` | Włączenie / wyłączenie wzmacniacza wbudowanego głośnika (`GPIO10`) |
| `BL <10..100>` | Jasność podświetlenia ekranu LCD (`GPIO38`, PWM w procentach) |
| `VIEW [CLOCK\|RADIO\|ANT\|ECZAS\|MENU]` | Przełączenie ekranu LCD (`Zegar Atomowy`, `PR Jedynka`, `Strojenie Anteny`, `Zakładka e-CzasPL`, `Menu Projektu`) |
| `PATCH BEGIN <size> <crc32_hex>` / `PATCH DATA <hex>` / `PATCH END` | Strumieniowe wgranie lokalnego patcha SSB użytkownika do partycji NVS (`ssb_patch`) z walidacją CRC-32 (wykorzystywane przez przycisk w Web Monitorze) |
| `PATCH STATUS` / `PATCH CLEAR` | Sprawdzenie statusu lub usunięcie patcha SSB z NVS |

#### B. Komendy wspólne oraz dla Seeed Studio XIAO ESP32-S3 (`[env:seeed_xiao_esp32s3]`)

| Komenda | Działanie |
| --- | --- |
| `MODE TIME` / `MODE RADIO` | *(XIAO)* Przełączenie między wąskim IF zegara (`LO = 225,989 kHz`) a szerokim IF zegar + Polskie Radio Jedynka AM (`LO = 215,054 kHz`) |
| `AUDIO PIN ON\|OFF` | *(XIAO)* Włączenie / wyłączenie sprzętowego wyjścia PWM audio na `D2/GPIO3` (`J6 AUDIO_OUT`) |
| `AUDIO USB ON\|OFF` | Włączenie / wyłączenie strumienia audio `AUD <base64>` (8 kHz G.711 µ-law) przez USB-C (domyślnie WYŁ) |
| `DNR ON\|OFF` | Włączenie / wyłączenie filtra impulsowego (Noise Blanker) w DSP na kanale AM (domyślnie WYŁ) |
| `WIFI ON` / `WIFI OFF` | Włączenie (STA lub SoftAP: ATS-Mini V4 `eczas-ats-mini-serwer`, XIAO `eCzas-225kHz`; 11 dBm; nazwa hosta DHCP ustawiana przez `esp_netif_set_hostname()`) / całkowite wyłączenie radia Wi-Fi (domyślnie WYŁ; na ATS-Mini V4 automatycznie pauzuje/wznawia `ADC2`, a przy włączonym Wi-Fi co godzinę o `xx:57` otwiera maks. 3-minutowe okno nasłuchu czasu) |
| `WIFI SET <ssid> [haslo]` | Zapisanie sieci Wi-Fi w NVS i natychmiastowe połączenie (nazwy ze spacjami w cudzysłowie `"Moja Siec"`) |
| `USB MODE MONITOR\|TIME\|RADIO\|RADIO_TIME` / `USB STATUS` / `BOOTLOADER` | Zmiana trybu USB Plug & Play (NVS + restart, nowy PID) / bieżący profil USB / restart do bootloadera ROM (`303A:1001`) |
| `WIFI STATUS` / `STATUS` | Wypisanie aktualnego stanu (`CFG ...`, `NET state=... host=eczas-ats-mini-serwer ssid=...`, a na ATS-Mini V4 również `ATS ...`) |

---

## Rozkład wyprowadzeń — ATS-Mini V4 (`[env:ats_mini_esp32s3]` — ⭐ cel główny)

| Sygnał | GPIO ESP32-S3 | Uwagi sprzętowe |
| --- | --- | --- |
| **Audio ADC Mod (`PIN_ADC_IN`)** | **`GPIO11`** (**Pin 19** WROOM-1) | `ADC2_CH0`, 12-bit, 40 kS/s DMA (5. pad od lewej na dolnej krawędzi modułu) |
| **Zasilanie RF/LCD (`PIN_POWER_ON`)** | `GPIO15` | `1` = włącza LDO 3,3 V dla SI4732 i LCD (inicjalizowane jako pierwsze) |
| **SI4732 Reset / I2C SCL / SDA** | `GPIO16` / `GPIO17` / `GPIO18` | Reset aktywny stanem niskim; I2C `0x11` (fallback `0x63`) |
| **Audio Mute / Wzmacniacz (`AMP_EN`)** | `GPIO3` / `GPIO10` | `GPIO3=0` odmutowanie; `GPIO10=1` włącza wbudowany głośnik |
| **LCD i80 8-bit (`RST/CS/DC/WR/RD/BL`)** | `5 / 6 / 7 / 8 / 9 / 38` | `D0..D7 = GPIO 39, 40, 41, 42, 45, 46, 47, 48`; `RDDID (0x04)` auto-detekcja `ST7789`/`GC9307` |
| **Enkoder (`ENC_B / ENC_A / ENC_SW`)** | `GPIO1` / `GPIO2` / `GPIO21` | Kwadratura Gray-code + przycisk z pull-up (aktywny stanem niskim) |
| **Pomiar baterii (`VBAT_MON`)** | `GPIO4` | `ADC1_CH3`, dzielnik 1:2, odczyt co 2 s przez `adc_oneshot` (brak konfliktu z `ADC2`) |
| **USB (diagnostyka, NMEA, audio, wgrywanie)** | `GPIO19` / `GPIO20` | USB-OTG TinyUSB (4 tryby Plug & Play); bootloader ROM przez USB-Serial/JTAG `303A:1001` |

---

## Rozkład wyprowadzeń — Seeed Studio XIAO ESP32-S3 (`[env:seeed_xiao_esp32s3]` — cel DIY)

| Sygnał | Pin XIAO | GPIO | Opis |
| --- | --- | --- | --- |
| **ADC** | `D0` | `GPIO1` | `ADC1_CH0` (`ADC_CHANNEL_0`), 12-bit, tłumienie 12 dB, 40 kHz, ramki DMA TYPE2 po 400 próbek |
| **LO** | `D10` | `GPIO9` | LEDC low-speed (`LEDC_LOW_SPEED_MODE`), 1-bit, zegar APB 80 MHz, żądane 225 989 Hz |
| **1PPS** | `D8` | `GPIO7` | Impuls 100 ms HIGH z alarmu GPTimer (`J5` pin 3 przez rezystor `R26` 100 Ω) |
| **NMEA TX** | `D6` | `GPIO43` | `UART_NUM_1`, 8N1, domyślnie `115200` baud (konfigurowalne przez Kconfig `ECZAS_NMEA_BAUD`, `J5` pin 2) |
| **NMEA RX** | `D7` | `GPIO44` | `UART_NUM_1`, opcjonalne, z wewnętrznym podciągnięciem pull-up (`J5` pin 4) |
| **Diagnostyka** | USB-C | Native USB | USB-OTG TinyUSB: tryb `Monitor` (CDC-ACM) z buforowanym pierścieniem diagnostycznym, `CONFIG_ESP_CONSOLE_NONE=y` |
| **LED1 FRM** | `D1` | `GPIO2` | Stan wysoki — odebrana ramka (`D1` czerwona na płytce `MAIN` Rev 2.1) |
| **LED2 DCD** | `D3` | `GPIO4` | Stan wysoki — wykryta nośna 225 kHz (`D2` biała) |
| **LED3 FIX** | `D4` | `GPIO5` | Stan wysoki — czas zsynchronizowany (`D3` zielona) |
| **LED4 PPS** | `D5` | `GPIO6` | Stan wysoki — impuls 1PPS (`D4` żółta), sterowana wspólnym zapisem GPIO w ISR z `GPIO7` |

---

## Budowanie, scalanie obrazu (`merge_bin.py`) i wgrywanie z PlatformIO

### 1. ATS-Mini V4 (`[env:ats_mini_esp32s3]` — cel główny)
```sh
cd ESP32/firmware
pio run -e ats_mini_esp32s3
python3 scripts/merge_bin.py \
  --build-dir .pio/build/ats_mini_esp32s3 \
  --output .pio/build/ats_mini_esp32s3/eczas-ats-mini-v4-merged.bin
pio run -e ats_mini_esp32s3 -t upload
pio device monitor -e ats_mini_esp32s3
```

### 2. Seeed Studio XIAO ESP32-S3 (`[env:seeed_xiao_esp32s3]` — płytka DIY Rev 2.2)
```sh
cd ESP32/firmware
pio run -e seeed_xiao_esp32s3
python3 scripts/merge_bin.py \
  --build-dir .pio/build/seeed_xiao_esp32s3 \
  --output .pio/build/seeed_xiao_esp32s3/eczas-xiao-esp32s3-merged.bin
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3
```

Skrypt [`scripts/merge_bin.py`](scripts/merge_bin.py) odczytuje dokładne offsety z `flasher_args.json` (bootloader + tablica partycji + aplikacja), łączy je przez `esptool` (kompatybilny z wersją v4 i v5) oraz weryfikuje rozmiar (> 64 KiB) i bajt magiczny ESP32-S3 (`0xE9` pod adresem `0x0`).

### Zmiana prędkości NMEA (`ECZAS_NMEA_BAUD`)

Prędkość portu NMEA (`115200`, `9600` lub `4800`) ustawisz przez `pio run -e seeed_xiao_esp32s3 -t menuconfig` w menu **„e-CzasPL receiver”** (lub makro preprocesora `ECZAS_NMEA_BAUD`). Natywna konsola diagnostyczna USB-Serial/JTAG działa niezależnie od wybranej prędkości NMEA.

---

## Komunikaty startowe i diagnostyka (USB-C)

W trybie USB `Monitor` na porcie CDC-ACM TinyUSB (dowolna prędkość, np. 115200, lub bezpośrednio w [Monitorze na żywo](https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/)) pojawiają się poniższe komunikaty. Uwaga: logi wypisane przed startem TinyUSB (`LO conf`, `NMEA UART1` z `eczas_hal_bringup()`) nie mają już dokąd trafić, a baner bootloadera ESP-IDF idzie wyłącznie na `UART0`:

- Baner ESP-IDF, a po nim `I (...) eczas: LO conf=0x........ div=0x........ ... get_freq=... hw=...`.
- Poprawny start heterodyny LO to dzielnik `0xb100` (177,0 w formacie Q10.8, część ułamkowa 0), `tick=1` (APB) oraz **brak** linii `EVT,LO`. Wartość `get_freq` równa `225989` jest prawidłowa (ESP-IDF 5.5.3 zaokrągla `80 MHz / 354 = 225 988,70 Hz` do `225989`). `EVT,LO` oznacza inny dzielnik w rejestrze `LEDC_LSTIMER0_CONF_REG` lub błąd konfiguracji LEDC.
- `I (...) eczas: NMEA UART1 115200 8N1 TX 43 RX 44`
- `I (...) eczas: ADC1 ch0 GPIO1 40 kHz frame 400`
- `I (...) eczas: tasks started`
- `I (...) eczas: adc raw 0x.... 0x....` po odebraniu pierwszego bufora DMA.
- Po ok. 1 s od startu konwersji pojawiają się co sekundę linie `STS,...`. Pola `adc_min`, `adc_max` i `adc_rms` to surowe 12-bitowe kody ADC (`0..4095`).
- Po ok. 2 s od pierwszej zachowanej ramki wypisywana jest pojedyncza linia `EVT,adc fs <całość>.<dziesiąte> Hz`. Dopisek `drops N` oznacza, że `N` ramek DMA nie zmieściło się w kolejce próbek; kolejne ewentualne dropy raportowane są jako `EVT,adc drops <delta>` (nie częściej niż raz na 10 s).
- `EVT,adc <step> failed (<err>)` oznacza błąd startu sterownika ADC (uchwyt jest zwalniany i próbki nie napływają).
- W normalnej pracy nigdy nie powinny pojawić się linie `EVT,app call off app_task` (wywołanie spoza `app_task`) ani `EVT,evq drops N` (przepełnienie kolejki zdarzeń demodulatora).

Dedykowany port NMEA (`UART_NUM_1`, `GPIO43` / `D6`) wysyła co sekundę `$GPRMC,,V,,,,,,,,,,N*53` do momentu uzyskania synchronizacji `FIX`, a po synchronizacji pełną ważną ramkę `$GPRMC` w czasie UTC (znak `$` jest wysyłany z `app_task` natychmiast po powiadomieniu z ISR 1PPS).

---

## Czego nie da się zweryfikować bez fizycznej płytki

- Rzeczywistej częstotliwości próbkowania ADC względem 40 kHz (`EVT,adc fs`).
- Jittera generatora LO oraz sprzętowego odczytu `ledc_get_freq` i `LEDC_LSTIMER0_CONF_REG`.
- Zgodności fazy impulsu 1PPS względem odbiornika GPS oraz opóźnienia znaku `$` na UART NMEA (< 2 ms od zbocza GPIO).
- Transmisji NMEA na fizycznej linii dla prędkości 9600 i 4800 baud.
- Polaryzacji i jasności diod LED.
- Poziomów `STS` (`adc_min` / `adc_max` / `adc_rms`) dla rzeczywistego sygnału 225 kHz z anteny.
- Braku emisji radiowej Bluetooth oraz poziomu zakłóceń RF po włączeniu opcjonalnego Wi-Fi 11 dBm (domyślnie `CONFIG_ECZAS_WIFI_DEFAULT_ON=n`, wyłączone przy starcie).
- Zapasu stosu `dsp_task` podczas dekodowania i braku zdarzeń `EVT,app call off app_task` / `EVT,evq drops` / `EVT,adc drops` w pracy ciągłej.

---

## Developer note (English)

PlatformIO (`espressif32@6.13.0`, ESP-IDF 5.5.3) dual-target firmware for **ATS-Mini V4** (`[env:ats_mini_esp32s3]`, primary recommended target) and **Seeed Studio XIAO ESP32-S3** (`[env:seeed_xiao_esp32s3]`, DIY Rev 2.2 PCB target). Build with `pio run -e ats_mini_esp32s3` or `pio run -e seeed_xiao_esp32s3`, create single `0x0` merged flash images with `python3 scripts/merge_bin.py`, or flash prebuilt releases via the [Web Flasher](https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/), `.\tools\flash.ps1` (Windows), or `./tools/flash.sh` (Linux/macOS).

