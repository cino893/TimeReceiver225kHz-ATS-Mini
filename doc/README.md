# Dokumentacja projektu PCSK-225

Centralny spis poradników, dokumentacji technicznej oraz oficjalnych specyfikacji sygnału czasu urzędowego **PCSK-225 (225 kHz, Solec Kujawski)**, nadawanego przez Główny Urząd Miar w ramach projektu **e-CzasPL** (usługa **e-Czas Radio**).

## Szybkie linki

- **Web Flasher (1 klik) + Monitor na żywo:** <https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/>
- **Gotowe pliki do pobrania (firmware `.bin` + pakiety JLCPCB PCBA):** <https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest>

## Poradniki i dokumentacja projektu

| Dokument | Opis |
| --- | --- |
| [**`doc/ATS_MINI.md`**](ATS_MINI.md) | **⭐ Przewodnik główny (polecany): ATS-Mini V4 + 1 kabelek** — schemat lutowania HD (`Pin 19 = IO11`), KiCad 10 `0/0 ERC`, Wariant A (gniazdo 3,5 mm) vs Wariant B (`SI4732 Pin 1 LOUT`), antena ferrytowa SMA 225 kHz, obsługa LCD/enkodera, komendy CLI i wymagany do zegara lokalny patch SSB w NVS. |
| [**`doc/START.md`**](START.md) | **Poradnik „Start w 10 minut” (ATS-Mini V4 na czele + alternatywa DIY XIAO)** — najszybsze uruchomienie na ATS-Mini V4 (Część I) oraz kompletna instrukcja budowy stacjonarnych płytek Rev 2.2 w JLCPCB z 1PPS/NMEA (Część II). |
| [**`ESP32/hardware/README.md`**](../ESP32/hardware/README.md) | **Dokumentacja sprzętu (ATS-Mini V4 Mod + płytki DIY Rev 2.2 JLCPCB)** — modyfikacja 1-przewodowa ATS-Mini V4 (`ats_mini/`), schematy KiCad 10 (`0/0 ERC`), podglądy 2-warstwowych PCB `HEAD`/`MAIN`, zweryfikowany BOM (LCSC + sklepy PL), pinout i automatyczna weryfikacja `verify_hardware.py`. |
| [**`ESP32/firmware/README.md`**](../ESP32/firmware/README.md) | **Firmware ESP-IDF 5.5.3 (`ats_mini_esp32s3` & `seeed_xiao_esp32s3`)** — oba środowiska PlatformIO, wgrywanie (Web Flasher, `flash.ps1`/`flash.sh`), scalanie obrazu `merge_bin.py`, rozkład pinów GPIO dla obu płytek, komendy CLI (`RADIO`, `BFO`, `VOL`, `SPK`, `PATCH`, `WIFI`) i diagnostyka `ATS`/`STS`/`FRM`/`EVT`/`NET`. |
| [**`ESP32/README.md`**](../ESP32/README.md) | **Dokumentacja techniczna DSP i narzędzi hosta** — architektura `core/` i `app/`, narzędzie CLI `eczas-host` (`synth`, `decode`, `selftest`, `board`), kalibracja opóźnień `1PPS` i testy CI. |
| [**`ESP32/NOTES.md`**](../ESP32/NOTES.md) | **Notatki inżynierskie** — dziennik decyzji projektowych, pomiarów demodulatora oraz uwag implementacyjnych. |

## Struktura repozytorium

| Katalog | Zawartość |
| --- | --- |
| `doc/` | Poradniki użytkownika po polsku (`ATS_MINI.md`, `START.md`, `README.md`) oraz oficjalne specyfikacje PDF (`doc/spec/`). |
| `ESP32/hardware/ats_mini/` | **⭐ Główny projekt sprzętowy:** generator i schemat KiCad 10 modyfikacji **ATS-Mini V4** (`ats_mini_eczas_mod.kicad_sch`, `0/0 ERC`, PDF/SVG) oraz render lutowania HD `2400×1500` (`ats_mini_v4_wiring_render.png`). |
| `ESP32/hardware/head/`, `main/` | Alternatywny projekt DIY (Rev 2.2, KiCad 10 `0/0 ERC`, `0/0 DRC`) i gotowe pakiety JLCPCB PCBA dla **Seeed Studio XIAO ESP32-S3**. |
| `ESP32/firmware/` | Firmware ESP-IDF 5.5.3 dla **`[env:ats_mini_esp32s3]`** (cel główny) oraz **`[env:seeed_xiao_esp32s3]`** (cel DIY). |
| `ESP32/core/`, `ESP32/app/` | Przenośny silnik DSP i dekoder ramki czasu PCSK-225 w czystym C (wspólny dla obu płytek i testów hosta). |
| `site/` | Polski **Web Flasher (1 klik, ATS-Mini V4 domyślnie)** + Monitor na żywo + klient-side uploader lokalnego patcha SSB do NVS (GitHub Pages). |
| `tools/` | Skrypty wgrywania CLI (`flash.ps1`, `flash.sh` — domyślnie `ats-mini`, opcjonalnie `-Board xiao` / `--board xiao`) oraz testy parsera WWW (`test_web_parser.mjs`). |

## Oficjalne specyfikacje referencyjne (`doc/spec/`)

Wszystkie 4 oryginalne dokumenty PDF opisujące protokół PCSK-225 oraz referencyjny moduł odbiorczy zostały uporządkowane w katalogu [`doc/spec/`](spec/):

### Wersja polska
- [**`e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf`**](spec/e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf) — oficjalny opis struktury 12-bajtowej ramki czasu PCSK-225 (225 kHz), kodowania korekcyjnego, scramblingu, pól czasu UTC/CET/CEST i sekund przestępnych.
- [**`e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf`**](spec/e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf) — opis referencyjnego modułu odbiorczego e-Czas Radio (parametry modulacji fazowej na fali 225 kHz, wyjścia 1PPS/NMEA i wymagania odbiornika).

### English version
- [**`PCSK-225 - Distribution of official time on long waves.pdf`**](spec/PCSK-225%20-%20Distribution%20of%20official%20time%20on%20long%20waves.pdf) — angielskojęzyczna specyfikacja struktury ramki czasu, transmisji fazowej na nośnej 225 kHz Programu Pierwszego Polskiego Radia i znaczenia poszczególnych pól danych.
- [**`Simple Time Receiver for PCSK-225.pdf`**](spec/Simple%20Time%20Receiver%20for%20PCSK-225.pdf) — angielskojęzyczna dokumentacja przykładowego prostego odbiornika sygnału czasu PCSK-225.

### Pomiary jakości sygnału (artykuł naukowy)
- [**`Evaluation_of_the_e-Czas_Radio_Time_Dissemination_Service_Quality_Based_on_Real_Measurements.pdf`**](spec/Evaluation_of_the_e-Czas_Radio_Time_Dissemination_Service_Quality_Based_on_Real_Measurements.pdf) — J. Sadowski, P. Rajchowski, P. Skokowski, J. Stefański, *„Evaluation of the ‘e-Czas Radio’ Time Dissemination Service Quality Based on Real Measurements”*, IEEE Access, vol. 14, pp. 101429–101444, 2026, doi: [10.1109/ACCESS.2026.3710428](https://doi.org/10.1109/ACCESS.2026.3710428). Licencja [CC BY-NC-ND 4.0](https://creativecommons.org/licenses/by-nc-nd/4.0/) — plik dołączony bez zmian. Pomiary trzema odbiornikami (28, 152 i 262 km od Solca Kujawskiego, VI 2025 – III 2026), w skrócie:
  - po korekcie dryfu nadajnika 90% pomiarów momentu odbioru ramki mieści się w ±100 µs (deklaracja GUM: ±10 ms);
  - **dryf nadajnika:** ramki wychodziły ok. 3,8 ms za wcześnie (VII 2025), a ok. 8,1 ms za późno (III 2026) — ok. 1 ms na 21,5 dnia; odbiornik bez zewnętrznego wzorca (GPS 1PPS) nie może tego skorygować;
  - ramki czasu nadawane są nieregularnie, **co najmniej jedna na minutę** (pozostałe sloty 3 s służą też innym transmisjom);
  - straty ramek: ≤ 0,1% średnio, do 5% podczas burzy; w nocy powyżej ~250 km rozrzut rośnie przez falę przestrzenną.
