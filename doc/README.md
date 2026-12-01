# Dokumentacja projektu e-CzasPL 225 kHz

Centralny spis poradników, dokumentacji technicznej oraz oficjalnych specyfikacji systemu nadawania czasu urzędowego **e-CzasPL (PCSK-225, 225 kHz, Solec Kujawski)**.

## Szybkie linki

- **Web Flasher (1 klik) + Monitor na żywo:** <https://cino893.github.io/TimeReceiver225kHz-ESP32-source/>
- **Gotowe pliki do pobrania (firmware `.bin` + pakiety JLCPCB PCBA):** <https://github.com/cino893/TimeReceiver225kHz-ESP32-source/releases/latest>

## Poradniki i dokumentacja projektu

| Dokument | Opis |
| --- | --- |
| [**`doc/ATS_MINI.md`**](ATS_MINI.md) | **⭐ Przewodnik główny (polecany): ATS-Mini V4 + 1 kabelek** — schemat lutowania HD (`Pin 19 = IO11`), KiCad 10 `0/0 ERC`, Wariant A (gniazdo 3,5 mm) vs Wariant B (`SI4732 Pin 1 LOUT`), antena ferrytowa SMA 225 kHz, obsługa LCD/enkodera i opcjonalny lokalny patch SSB. |
| [**`doc/START.md`**](START.md) | **Poradnik DIY „Start w 10 minut” (płytki Rev 2.2 + XIAO ESP32-S3)** — lista zakupów, zamawianie gotowych płytek w JLCPCB (3 kliknięcia), antena bez nawijania, 4 połączenia w domu, wgrywanie 1 kliknięciem, strojenie i FAQ. |
| [**`ESP32/hardware/README.md`**](../ESP32/hardware/README.md) | **Sprzęt Rev 2.2 (KiCad 10 + JLCPCB PCBA)** — schematy, podglądy 2-warstwowych PCB `HEAD` i `MAIN`, zweryfikowany BOM (LCSC + sklepy PL), pinout XIAO ESP32-S3, strojenie `L1`/`RV1` i automatyczna weryfikacja `verify_hardware.py`. |
| [**`ESP32/firmware/README.md`**](../ESP32/firmware/README.md) | **Firmware ESP-IDF 5.5.3 (ATS-Mini V4 & Seeed Studio XIAO ESP32-S3)** — oba środowiska PlatformIO, wgrywanie (Web Flasher, `flash.ps1`/`flash.sh`), scalanie obrazu `merge_bin.py`, rozkład pinów GPIO, komendy CLI i diagnostyka `STS`/`FRM`/`EVT`/`ATS`/`NET`. |
| [**`ESP32/README.md`**](../ESP32/README.md) | **Dokumentacja techniczna DSP i narzędzi hosta** — architektura `core/` i `app/`, narzędzie CLI `eczas-host` (`synth`, `decode`, `selftest`, `board`), kalibracja opóźnień `1PPS` i testy CI. |
| [**`ESP32/NOTES.md`**](../ESP32/NOTES.md) | **Notatki inżynierskie** — dziennik decyzji projektowych, pomiarów demodulatora oraz uwag implementacyjnych. |

## Oficjalne specyfikacje referencyjne (`doc/spec/`)

Wszystkie 4 oryginalne dokumenty PDF opisujące protokół PCSK-225 oraz referencyjny moduł odbiorczy zostały uporządkowane w katalogu [`doc/spec/`](spec/):

### Wersja polska
- [**`e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf`**](spec/e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf) — oficjalny opis struktury 12-bajtowej ramki czasu e-CzasPL (PCSK-225), kodowania korekcyjnego, scramblingu, pól czasu UTC/CET/CEST i sekund przestępnych.
- [**`e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf`**](spec/e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf) — opis referencyjnego modułu odbiorczego e-Czas Radio (parametry modulacji fazowej na fali 225 kHz, wyjścia 1PPS/NMEA i wymagania odbiornika).

### English version
- [**`PCSK-225 - Distribution of official time on long waves.pdf`**](spec/PCSK-225%20-%20Distribution%20of%20official%20time%20on%20long%20waves.pdf) — angielskojęzyczna specyfikacja struktury ramki czasu, transmisji fazowej na nośnej 225 kHz Programu Pierwszego Polskiego Radia i znaczenia poszczególnych pól danych.
- [**`Simple Time Receiver for PCSK-225.pdf`**](spec/Simple%20Time%20Receiver%20for%20PCSK-225.pdf) — angielskojęzyczna dokumentacja przykładowego prostego odbiornika sygnału czasu PCSK-225.
