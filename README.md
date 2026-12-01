# Odbiornik czasu atomowego e-CzasPL (225 kHz) na Seeed Studio XIAO ESP32-S3

[![CI](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml/badge.svg)](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/actions/workflows/ci.yml)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-Wgraj%201%20klikiem-2563eb?logo=espressif&logoColor=white)](https://cino893.github.io/TimeReceiver225kHz-ESP32-source/)
[![Latest Release](https://img.shields.io/github/v/release/cino893/TimeReceiver225kHz-ESP32-source?label=Wydanie&color=16a34a)](https://github.com/cino893/TimeReceiver225kHz-ESP32-source/releases/latest)

Otwarty odbiornik, dekoder DSP i kompletny dwupłytkowy projekt sprzętu **Rev 2.2 (KiCad 10 + gotowe PCBA JLCPCB)** do **jednoczesnego odbioru zegara atomowego e-CzasPL (PM, PCSK-225) oraz Polskiego Radia Program I (Jedynka, AM na 225 kHz, Solec Kujawski)** na pojedynczym mikrokontrolerze **Seeed Studio XIAO ESP32-S3**. Generuje impuls **1PPS** (100 ms HIGH), ramki **NMEA `$GPRMC`** (UTC), **sprzętowe wyjście audio AM na pinie `D2/GPIO3` (`J6 AUDIO_OUT`)**, opcjonalny **strumień audio 8 kHz przez USB-C** do Web Audio, opcjonalny **serwer Wi-Fi na rdzeniu Core 0 (domyślnie WYŁ, moc 11 dBm)** z panelem WWW (`/`), strumieniem **`/radio.wav`** na telefon/przeglądarkę oraz lokalnym **serwerem NTP Stratum 1 (`UDP:123`)**, a także diagnostykę na żywo (`STS` / `FRM` / `EVT` / `CFG` / `NET`).

---

## Szybki start dla początkujących

- **Wgraj firmware 1 kliknięciem (Web Flasher + Monitor zegara na żywo):**
  **<https://cino893.github.io/TimeReceiver225kHz-ESP32-source/>** *(Chrome / Edge / Opera / Brave — zero instalacji!)*
- **Pobierz gotowe paczki JLCPCB PCBA i firmware `.bin` (GitHub Releases):**
  **<https://github.com/cino893/TimeReceiver225kHz-ESP32-source/releases/latest>**
- **Poradnik „Start w 10 minut” krok po kroku (zakupy, JLCPCB, antena bez nawijania, strojenie, FAQ):**
  👉 **[`doc/START.md`](doc/START.md)**

---

## Podgląd sprzętu Rev 2.2 (`HEAD` + `MAIN`)

| Płytka antenowa `HEAD` (`45 × 28 mm`) | Płytka główna `MAIN` (`94 × 56 mm`) |
| --- | --- |
| ![Płytka HEAD top](ESP32/hardware/head/eczas_head_top.png) | ![Płytka MAIN top](ESP32/hardware/main/eczas_main_top.png) |
| Antena ferrytowa `L1` (~1,5 mH) + obwód LC 225 kHz + wtórnik JFET `MMBFJ310` (**9 SMD JLCPCB**, strefa `NO GND` pod cewką) | Wzmacniacz RF `MCP6022` + mieszacz `74HC4053D` + szerokopasmowy filtr IF 15,6 kHz MFB + wyjście audio `J6` (`D2/GPIO3`) + LDO `+3.3VA` + 4 diody LED + **Seeed Studio XIAO ESP32-S3** (**50 SMD JLCPCB**) |

### Najważniejsze cechy architektury
- **Jednoczesny odbiór Zegara 225 kHz + Polskiego Radia Jedynka AM (Rev 2.2):** dwa tryby przełączane w locie przez USB-Serial (`MODE TIME` / `MODE RADIO`):
  - **Tryb `TIME`** (domyślny po starcie, maksymalna czułość): `LO = 225,989 kHz`, `IF = 988,7 Hz`, próbki trafiają prosto do `eczas_core`.
  - **Tryb `RADIO` (szerokopasmowy):** `LO = 215,054 kHz` (dokładny całkowity dzielnik LEDC `186.0`, `IF = 9,95 kHz ± 4,5 kHz` wolne od aliasingu przy `fs = 40 kS/s`); moduł `am_radio_dsp` równolegle wykonuje DDC zegara (`9,95 kHz → 988,7 Hz`) oraz synchroniczną detekcję obwiedni AM (`8 kS/s`, ortogonalną do modulacji fazy `±1 rad` e-CzasPL) na sprzętowe wyjście `J6 AUDIO_OUT (D2/GPIO3)` (PWM 312,5 kHz + filtr RC) i opcjonalny strumień `AUD <base64>` (G.711 µ-law, domyślnie WYŁ) prosto do toru Web Audio z odszumianiem DSP DNR i AI mowy (oba domyślnie WYŁ).
- **Opcjonalny serwer Wi-Fi, Web Radio (`/radio.wav`) i NTP Stratum 1 (`UDP:123`) na rdzeniu Core 0:** **domyślnie WYŁĄCZONY przy starcie** dla maksymalnej ciszy RF na 225 kHz (Bluetooth wyłączony w konfiguracji). Po włączeniu komendą `WIFI ON` / `WIFI SET <ssid> <haslo>` lub przełącznikiem w Web Monitorze pracuje z obniżoną mocą nadajnika **11 dBm** (bez konfliktu sprzętowego z `ADC1_CH0 / GPIO1`) i udostępnia: polski panel WWW (`http://<ip>/`), JSON API (`/api/status`), ciągły strumień audio **Polskiego Radia Jedynka (`/radio.wav`, 8 kHz 16-bit mono PCM)** dla telefonu/przeglądarki/VLC oraz **lokalny serwer czasu NTP Stratum 1 (RFC 5905, `UDP:123`)** zasilany wprost z zegara atomowego 225 kHz! Jeśli brak zapisanej sieci Wi-Fi, uruchamia się punkt dostępowy `eCzas-225kHz`.
- **Seeed Studio XIAO ESP32-S3** (`seeed_xiao_esp32s3`, ESP-IDF 5.5.3 / PlatformIO `espressif32@6.13.0`, 8 MB flash z partycją aplikacyjną 2 MB) — ADC DMA 40 kS/s (`D0`/`GPIO1`), heterodyna LEDC (`D10`/`GPIO9`), wyjście audio PWM (`D2`/`GPIO3`), sprzętowy 1PPS GPTimer (`D8`/`GPIO7`), dedykowany UART NMEA (`D6`/`GPIO43`), diagnostyka i sterowanie przez natywny USB-Serial/JTAG.
- **KiCad 10 Rev 2.2 z wynikiem `0/0 ERC` i `0/0 DRC`** na obu płytkach, automatycznie sprawdzany w CI skryptem [`ESP32/hardware/verify_hardware.py`](ESP32/hardware/verify_hardware.py).
- **26 z 32 pozycji BOM to części JLCPCB Basic** (jednostronny montaż SMD `Top` — **zero lutowania SMD w domu**, tylko 4 proste połączenia THT!).
- **Czysty, przenośny kod C11 (`core/` + `app/` + `am_radio_dsp` + `net_proto`)** — dekoder koherentny i różnicowy, CRC-8, Reed-Solomon RS(15,9), 2-godzinny holdover, obsługa sekund przestępnych, protokoły NTP/WAV/JSON/SPSC oraz 28 testów automatycznych (w tym testy na prawdziwych nagraniach radiowych 225 kHz).

---

## Struktura repozytorium

| Ścieżka | Zawartość |
| --- | --- |
| [`doc/`](doc/) | Poradnik dla początkujących ([`doc/START.md`](doc/START.md)), spis dokumentacji ([`doc/README.md`](doc/README.md)) oraz 4 oficjalne specyfikacje PDF w [`doc/spec/`](doc/spec/). |
| [`site/`](site/) | Statyczna strona **GitHub Pages**: Web Flasher 1 kliknięciem (ESP Web Tools) + Monitor na żywo (Web Serial), zegar atomowy PL/UTC, wskaźnik strojenia anteny `CNR (dB)` i eksperymentalny filtr Web Audio. |
| [`tools/`](tools/) | Skrypty 1-komendowego wgrywania firmware z terminala ([`flash.ps1`](tools/flash.ps1) dla Windows, [`flash.sh`](tools/flash.sh) dla Linux/macOS) oraz testy parsera webowego ([`test_web_parser.mjs`](tools/test_web_parser.mjs)). |
| [`ESP32/core/`](ESP32/core/) | Przenośna biblioteka DSP C11 (CRC-8, RS(15,9), scrambling, demodulator strumieniowy) — bez zależności od ESP-IDF/FreeRTOS. |
| [`ESP32/app/`](ESP32/app/) | Maszyna stanów FIX, zegar z 2 h holdoverem, sekundy przestępne, harmonogram 1PPS, NMEA `$GPRMC`, logi `STS`/`FRM`/`EVT` i sterowanie LED. |
| [`ESP32/host/`](ESP32/host/) | Syntezator sygnału 225 kHz, obsługa WAV, symulowany HAL i narzędzie CLI `eczas-host` (`synth`, `decode`, `selftest`, `board`). |
| [`ESP32/firmware/`](ESP32/firmware/) | Firmware ESP-IDF 5.5.3 dla **Seeed Studio XIAO ESP32-S3** ([`ESP32/firmware/README.md`](ESP32/firmware/README.md)) oraz skrypt scalający obraz pod adres `0x0` ([`merge_bin.py`](ESP32/firmware/scripts/merge_bin.py)). |
| [`ESP32/hardware/`](ESP32/hardware/) | Kompletny projekt KiCad 10 **Rev 2.1** ([`ESP32/hardware/README.md`](ESP32/hardware/README.md)): `head/` i `main/`, gotowe pakiety `jlcpcb/`, Gerbery, BOM, CPL, PDF, podglądy PNG oraz weryfikator [`verify_hardware.py`](ESP32/hardware/verify_hardware.py). |
| [`ESP32/tests/`](ESP32/tests/) | 26 testów CTest (kodek, RS, CRC, demodulator, aplikacja, matematyka HAL i testy integracyjne PTY). |
| [`ESP32/tools/`](ESP32/tools/) | Skrypt pełnych testów hosta (`ci_host.sh`) oraz pobieranie referencyjnych nagrań radiowych 225 kHz (`fetch_samples.sh`). |

---

## Dla programistów (budowanie i testy lokalne)

### 1. Testy hosta C11 (Clang, GCC, ASan/UBSan, 26 CTests + selftest)
```sh
./ESP32/tools/fetch_samples.sh   # opcjonalnie: włącza testy na realnych nagraniach 225 kHz (demod_real_wav, S15)
./ESP32/tools/ci_host.sh         # pełna weryfikacja: Clang -Werror, GCC Release + ASan/UBSan, selftest --quick
```

### 2. Kompilacja firmware (PlatformIO / ESP-IDF 5.5.3) i scalenie pliku `.bin`
```sh
cd ESP32/firmware
pio run -e seeed_xiao_esp32s3
python3 scripts/merge_bin.py     # tworzy pojedynczy plik eczas-xiao-esp32s3-merged.bin (offset 0x0)
pio run -e seeed_xiao_esp32s3 -t upload
pio device monitor -e seeed_xiao_esp32s3
```

### 3. Weryfikacja sprzętu i parsera Web Monitora
```sh
python3 ESP32/hardware/verify_hardware.py   # KiCad 10 HEAD+MAIN, pakiety JLCPCB i zgodność pinów z hal_esp32.c
node --test tools/test_web_parser.mjs       # testy jednostkowe parsera linii STS/FRM/EVT w site/parser.js
```

---

## CI/CD i automatyzacja (GitHub Actions)

| Workflow | Zadanie |
| --- | --- |
| [**`ci.yml`**](.github/workflows/ci.yml) | Trzy równoległe zadania przy każdym push/PR: `host-ci` (`shellcheck`, `cppcheck`, JS + `test_web_parser.mjs`, Clang `-Werror`, GCC Release + ASan/UBSan, 26 CTests, `selftest --quick`), `firmware-esp32` (pełny build PlatformIO + `merge_bin.py`) oraz `hardware-check` (`verify_hardware.py`). |
| [**`pages.yml`**](.github/workflows/pages.yml) | Buduje firmware XIAO ESP32-S3, generuje `manifest.json` i publikuje Web Flasher + Monitor na żywo na **GitHub Pages**. |
| [**`release.yml`**](.github/workflows/release.yml) | Na każdy tag `v*` weryfikuje sprzęt, buduje firmware, pakuje gotowe archiwa JLCPCB PCBA (`eczas-head-jlcpcb-pcba.zip`, `eczas-main-jlcpcb-pcba.zip`), Gerbery, `eczas-xiao-esp32s3-merged.bin` i `SHA256SUMS.txt` w **GitHub Releases**. |

---

## Dokumentacja i oficjalne specyfikacje

Pełny spis dokumentacji znajduje się w **[`doc/README.md`](doc/README.md)**, a wszystkie 4 oficjalne dokumenty PDF (GUM / PCSK-225, wersje PL i EN) w katalogu **[`doc/spec/`](doc/spec/)**.

---

## English summary

Open-source **e-CzasPL 225 kHz** (PCSK-225, Solec Kujawski, Poland) long-wave atomic time & **simultaneous Polskie Radio Program I (Jedynka) AM audio** receiver for **Seeed Studio XIAO ESP32-S3** with a **Rev 2.2 KiCad 10** two-board hardware design (`HEAD` 45×28 mm ferrite front-end + `MAIN` 94×56 mm 15.6 kHz wideband RF/IF & MCU board with `J6 AUDIO_OUT` on `D2/GPIO3`, `0/0 ERC` & `0/0 DRC`, 26/32 JLCPCB Basic parts for turnkey single-sided PCBA). Outputs **1PPS** (100 ms high), **NMEA `$GPRMC`** (UTC), hardware PWM audio, opt-in 8 kHz G.711 µ-law USB audio (`AUD <base64>`), an **opt-in Core 0 Wi-Fi server (OFF by default, 11 dBm low-EMI mode)** serving a Polish HTTP dashboard (`/`), `/api/status`, continuous `/radio.wav` audio stream, and a **local Stratum-1 NTP server (`UDP:123`, RFC 5905)**, plus live `STS`/`FRM`/`EVT`/`CFG`/`NET` diagnostics over native USB-Serial/JTAG.

- **1-Click Browser Web Flasher & Live Monitor (PL/EN):** <https://cino893.github.io/TimeReceiver225kHz-ESP32-source/>
- **Prebuilt Firmware & Turnkey JLCPCB PCBA Bundles:** <https://github.com/cino893/TimeReceiver225kHz-ESP32-source/releases/latest>
- **Technical DSP / Host Docs (English):** [`ESP32/README.md`](ESP32/README.md) · **Beginner Quickstart (Polish):** [`doc/START.md`](doc/START.md) · **Reference Protocol PDFs:** [`doc/spec/`](doc/spec/)

