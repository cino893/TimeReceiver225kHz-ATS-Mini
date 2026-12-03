# Odbiornik czasu atomowego PCSK-225 (225 kHz) — ATS-Mini V4 & XIAO ESP32-S3

[![CI](https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/actions/workflows/ci.yml/badge.svg)](https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/actions/workflows/ci.yml)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-Wgraj%201%20klikiem-2563eb?logo=espressif&logoColor=white)](https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/)
[![Latest Release](https://img.shields.io/github/v/release/cino893/odbiornik-czasu-polskiego-225khz-ats-mini?label=Wydanie&color=16a34a)](https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest)

> [!CAUTION]
> **Projekt jeszcze nietestowany na fizycznym sprzęcie ATS-Mini V4!** Firmware, schematy i symulator przeszły wszystkie testy automatyczne (CI), ale czekam jeszcze na paczuszkę z Chin (**planowana dostawa: 15 grudnia (ETA)**). Do czasu pierwszych testów na żywym radiu traktuj konfigurację ATS-Mini V4 jako wersję przedtestową!

Otwarty odbiornik i dekoder DSP **czasu atomowego PCSK-225 (PM)** oraz **Polskiego Radia Program I (Jedynka, AM 225 kHz, Solec Kujawski)** dla mikrokontrolerów **ESP32-S3** — obsługujący **dwie ścieżki sprzętowe**:

1. **⭐ Ścieżka główna (polecana, najprostsza): kieszonkowe radio [ATS-Mini V4](doc/ATS_MINI.md)** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + enkoder + akumulator) — **Polskie Radio Jedynka 225 kHz AM działa od razu po 1 kliknięciu**, a po dolutowaniu **1 przewodu do Pin 19 (`IO11`)** radio staje się kieszonkowym zegarem atomowym PCSK-225!
2. **Ścieżka DIY / stacjonarna (1PPS + NMEA): własna dwupłytkowa konstrukcja Rev 2.2 ([`HEAD` + `MAIN`](doc/START.md))** na **Seeed Studio XIAO ESP32-S3** (gotowe PCBA JLCPCB, sprzętowy 1PPS 100 ms, NMEA `$GPRMC`, wyjście audio `J6`, jednoczesny odbiór Zegar + Jedynka AM, opcjonalny serwer Wi-Fi / `/radio.wav` / NTP Stratum 1).

> [!NOTE]
> **PCSK-225** to oznaczenie sygnału czasu urzędowego (fazowa modulacja nośnej 225 kHz Programu I Polskiego Radia z Solca Kujawskiego), którego używa Główny Urząd Miar w dokumentacji technicznej. **e-CzasPL** to nazwa całego projektu GUM, a **e-Czas Radio** — usługi radiowej w jego ramach.

---

## ⭐ Główna metoda (polecana): ATS-Mini V4 + 1 kabelek

- **Wgraj firmware 1 kliknięciem (ATS-Mini V4 wybrana domyślnie!):**
  **<https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/>** *(Chrome / Edge / Opera / Brave — zero instalacji!)*
- **🖥️ Interaktywny symulator ekranu i enkodera ATS-Mini V4 (piksel w piksel z firmware, bez sprzętu):** <https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/simulator.html>
- **Pełny przewodnik modyfikacji krok po kroku (Wariant A z gniazda 3,5 mm vs Wariant B 1 kabelek z SI4732 Pin 1, antena SMA 225 kHz, obsługa enkodera, lokalny patch SSB):**
  👉 **[`doc/ATS_MINI.md`](doc/ATS_MINI.md)** · **[Schemat KiCad 10 PDF (0/0 ERC)](ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf)**
- **Wgrywanie z terminala (domyślnie ATS-Mini V4):** `.\tools\flash.ps1` (Windows) lub `./tools/flash.sh` (Linux/macOS)

![Schemat podłączenia modyfikacji PCSK-225 na ATS-Mini V4 (Pin 19 = IO11)](ESP32/hardware/ats_mini/ats_mini_v4_wiring_render.png)

### Co dostajesz w firmware `ats_mini_esp32s3`?
- **Pełne sterowanie `SI4732-A10` (I2C):** **Polskie Radio Jedynka 225 kHz AM** i fale długie `LW 153–279 kHz` działają **od razu bez patcha**, natomiast **funkcja zegara atomowego PCSK-225 (`224 kHz USB SSB`) wymaga wgrania patcha SSB SI4732** z lokalnego pliku `patch_full.h` do pamięci NVS w zakładce **⚡ Wgrywanie** (**zero zastrzeżonych plików binarnych w repozytorium!**).
- **100% polski interfejs LCD `320×170` z pełnymi znakami diakrytycznymi (`ĄĆĘŁŃÓŚŹŻąćęłńóśźż`):** automatyczna detekcja sterowników **`ST7789`**, **`ST7789-HG`** i **`GC9307`** (`RDDID 0x04`), 4 ekrany projektowe (**`Zegar Atomowy`** z polskim dniem tygodnia i datą, **`PR Jedynka 225 kHz`** z S-meterem, **`Strojenie Anteny`** z paskiem `IO11 ADC %` i `CNR`, **`Menu Projektu`**) oraz dedykowana **`Zakładka PCSK-225`** z podglądem na żywo i graficznymi checkboxami `[✓]`/`[ ]`.
- **Sterowanie enkoderem (`IO1/IO2/IO21`) i przełączniki ON/OFF prosto na ekranie:** krótkie kliknięcie otwiera **`Menu Projektu`** i **`Zakładkę PCSK-225`**, gdzie jednym kliknięciem włączysz/wyłączysz **`Serwer HTTP + Wi-Fi`** (panel WWW + `/radio.wav` + NTP Stratum 1, domyślnie WYŁ), **`Wycinanie szumów (DNR)`** (domyślnie WYŁ) oraz **`Głośnik wewnętrzny`**, a selektorem **`Tryb USB`** wybierzesz jeden z 4 trybów Plug & Play (niżej); **`Tryb wgrywania (BOOT)`** w `Menu Projektu` przełącza radio prosto w bootloader ROM; długie przytrzymanie przełącza ekrany robocze (`Zegar → PR Jedynka → Strojenie Anteny`).
- **Próbkowanie `40 kS/s` DMA na `Pin 19 = IO11 (ADC2_CH0)`** zasilające ten sam silnik fazowy `eczas_core` (z automatycznym bezpiecznym wstrzymywaniem `ADC2` po włączeniu opcjonalnego `WIFI ON` i wznawianiem po `WIFI OFF`).
- **Automatyczne 3-minutowe okno nasłuchu czasu przed pełną godziną (`xx:57:00 – xx:00:00`):** gdy włączysz **`Serwer HTTP + Wi-Fi`**, ATS-Mini V4 co godzinę o `xx:57:00` sam wstrzymuje Wi-Fi i serwer HTTP/NTP, nasłuchuje na `IO11` świeżej ramki atomowej **PCSK-225** (na LCD **`NASŁUCH CZASU`** + odliczanie `Wi-Fi za 2:45`) i automatycznie wznawia Wi-Fi zaraz po zdekodowaniu zweryfikowanej ramki (CRC OK) lub najpóźniej o `xx:00:00` — dzięki temu **NTP Stratum 1 pozostaje stale zsynchronizowany**, a Wi-Fi nigdy nie znika na dłużej niż 3 minuty. Szczegóły: [doc/ATS_MINI.md, punkt 4c](doc/ATS_MINI.md).
- **4 tryby USB Plug & Play (TinyUSB, bez sterowników na Linux i Windows 10/11):** `Monitor` (domyślny), `Czas (NMEA)`, `Radio (Audio UAC1)` i `Radio + Czas (Composite)` — szczegóły w sekcji [🔌 Tryby USB Plug & Play](#-tryby-usb-plug--play-linux--windows) poniżej.
- **Patch SSB SI4732 (wymagany do zegara — bezpośrednio w zakładce ⚡ Wgrywanie):** bez tego patcha funkcja zegara PCSK-225 nie działa. Pobierz plik [`patch_full.h`](https://raw.githubusercontent.com/pu2clr/SI4735/700ca41a033bb93f5f9c4cca68d2746d627c8e8a/src/patch_full.h) (`Ctrl+S`), kliknij **„Połącz przez USB”** w sekcji **Patch SSB SI4732** i upuść plik. Po zapisie w NVS radio **samo przełącza się z `Monitor` w Plug & Play `Czas (NMEA)`** — Web Serial nie jest już potrzebny.
- **Nazwa urządzenia w sieci `eczas-ats-mini-serwer`:** nazwa hosta DHCP (opcja 12, ustawiana przez `esp_netif_set_hostname()` przed startem DHCP, więc router od razu pokazuje ją na liście klientów) i jednocześnie domyślna nazwa sieci własnego punktu dostępowego (`AP: eczas-ats-mini-serwer  192.168.4.1`); widoczna też w panelu WWW i w `/api/status` (`"hostname"`).

---

## 🔌 Tryby USB Plug & Play (Linux + Windows)

Od `v2.2.0` oba firmware (ATS-Mini V4 **i** XIAO ESP32-S3) korzystają z **USB-OTG (TinyUSB)** zamiast konsoli USB-Serial/JTAG. Tryb zapisuje się w NVS (`eczas_usb/usb_mode`), a każda zmiana kończy się krótkim restartem, po którym komputer wykrywa **nowe urządzenie z innym PID** (Windows zapamiętuje sterownik osobno dla każdej pary VID:PID, więc układ interfejsów nigdy się nie „gryzie”).

| Tryb (`USB MODE …`) | VID:PID | Klasa USB | Linux | Windows 10/11 |
| --- | --- | --- | --- | --- |
| **Monitor** (`MONITOR`, **domyślny po wgraniu**) | `303A:4001` | CDC-ACM — CLI + telemetria `FRM`/`STS`/`ATS`/`NET`/`AUD`, patch SSB | `cdc_acm` → `/dev/ttyACM0` | `usbser.sys` → `COMx` (Web Monitor) |
| **Czas (NMEA)** (`TIME`) | `303A:4002` | CDC-ACM — **wyłącznie** `$GPZDA` + `$GPRMC` co 1 s (zero logów) | `cdc_acm` → `gpsd` / `chrony` / `ntpd` | `usbser.sys` → Meinberg NTP, NMEATime2, BktTimeSync |
| **Radio (Audio)** (`RADIO`) | `303A:4003` | **UAC1** mikrofon 16 kHz / 16 bit / mono | `snd-usb-audio` (PipeWire / PulseAudio / ALSA) | `usbaudio.sys` (WASAPI), też macOS / Android |
| **Radio + Czas** (`RADIO_TIME`) | `303A:4004` | **Composite z IAD**: UAC1 (interfejsy 0+1) + CDC NMEA (2+3) | `snd-usb-audio` + `cdc_acm` | `usbccgp` → `usbaudio.sys` + `usbser.sys` |

- **Audio UAC1:** wewnętrzne 8 kS/s → czysty upsampler ×2 (interpolacja liniowa) → 16 kS/s, bezalokacyjny bufor lock-free między DSP a przerwaniem ISO IN TinyUSB. ATS-Mini V4 w `Jedynka AM` / `LW` podaje AM z `IO11`; w `PCSK-225` (224 kHz USB) audio przechodzi przez filtr **notch 988,7 Hz** (usuwa gwizd nośnej), a demodulator fazy zawsze dostaje surowe próbki. XIAO w trybach z audio uruchamia szerokie IF (Jedynka AM). Opcjonalny DNR działa w obu przypadkach.
- **Zmiana trybu:** menu LCD ATS-Mini (**`Tryb USB`** w `MENU PROJEKTU` lub w `Zakładce PCSK-225`: klik → obrót → klik), zakładka **🔌 Tryb USB** w [Web Monitorze](https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/#monitor) albo komenda `USB MODE MONITOR|TIME|RADIO|RADIO_TIME` (`USB STATUS` pokazuje bieżący profil). W trybach `Czas` i `Radio + Czas` port NMEA nadal przyjmuje komendy — odpowiada tylko na nie, bez zaśmiecania strumienia NMEA.
- **Szybki start — Linux (`gpsd` + `chrony`):**
  ```sh
  # Czas (NMEA) lub Radio+Czas: port /dev/ttyACM0; ModemManager nie powinien go sondować
  echo 'ATTRS{idVendor}=="303a", ATTRS{idProduct}=="4001|4002|4004", ENV{ID_MM_DEVICE_IGNORE}="1"' | sudo tee /etc/udev/rules.d/99-eczas.rules
  sudo udevadm control --reload
  sudo gpsd -n /dev/ttyACM0 -F /var/run/gpsd.sock
  echo 'refclock SHM 0 refid ECZ offset 0.0 delay 0.2 poll 4' | sudo tee -a /etc/chrony/chrony.conf
  sudo systemctl restart chrony && chronyc sources -v
  ```
- **Szybki start — Windows:** w Menedżerze urządzeń sprawdź numer `COMx` urządzenia *PCSK-225 Czas NMEA*, a następnie w **Meinberg NTP** dodaj `server 127.127.20.x mode 0 minpoll 4 prefer` (NMEA refclock, `x` = numer COM) lub w **NMEATime2** wybierz ten port (prędkość dowolna — port jest wirtualny). Audio (`Radio` / `Radio + Czas`): *Ustawienia dźwięku → Wejście → PCSK-225 Radio → Właściwości → Nasłuchuj → „Nasłuchuj tego urządzenia”*.
- **Powrót do wgrywania (zawsze możliwy):** komenda `BOOTLOADER` lub przycisk **⚙️ Tryb BOOT** w Web Monitorze, **„dotknięcie” 1200 baud** (otwórz i zamknij port z prędkością 1200 — jak w Arduino), w ATS-Mini pozycja **`Tryb wgrywania (BOOT)`** w `MENU PROJEKTU` (niezbędna w trybie `Radio`, który nie ma portu COM), a w ostateczności przycisk `BOOT` (`GPIO0`) przy włączaniu zasilania. Radio wchodzi wtedy w bootloader ROM widoczny jako **„USB JTAG/serial debug unit” (`303A:1001`)** — w Web Flasherze wybierz właśnie ten port. Przytrzymany enkoder ATS-Mini przy włączaniu zasilania (lub `BOOT` na XIAO przez 3 s w trakcie pracy) przywraca tryb `Monitor`.
- **Uczciwie:** Monitor i oba tryby NMEA to zwykłe CDC-ACM, a UAC1 to klasa obsługiwana natywnie od Windows XP i Linux 2.6 — wszystko bez instalacji sterowników. PID-y `0x4001–0x4004` pochodzą z puli przykładowych PID-ów TinyUSB Espressif (VID `0x303A`), dlatego firmware ustawia odrębny `bcdDevice = 0x0220`. **Enumeracja UAC1/Composite nie była jeszcze sprawdzona na prawdziwym sprzęcie** (patrz baner na górze).

---

## Ścieżka DIY / stacjonarna: własne płytki Rev 2.2 (`HEAD` + `MAIN`) + Seeed Studio XIAO ESP32-S3

Jeśli potrzebujesz sprzętowego wyjścia **1PPS (100 ms)**, portu **NMEA `$GPRMC`**, jednoczesnego odbioru **Zegara 225 kHz + Polskiego Radia Jedynka AM** oraz **serwera Wi-Fi / `/radio.wav` / NTP Stratum 1** działającego równolegle z `ADC1` bez przerywania odbioru:

- **Pobierz gotowe paczki JLCPCB PCBA i oba obrazy firmware `.bin` (GitHub Releases):**
  **<https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest>**
- **Poradnik DIY „Start w 10 minut” (zakupy, JLCPCB, antena bez nawijania, strojenie, FAQ):**
  👉 **[`doc/START.md`](doc/START.md)**
- **Wgrywanie z terminala dla XIAO:** `.\tools\flash.ps1 -Board xiao` (Windows) lub `./tools/flash.sh --board xiao` (Linux/macOS)

| Płytka antenowa `HEAD` (`45 × 28 mm`) | Płytka główna `MAIN` (`94 × 56 mm`) |
| --- | --- |
| ![Płytka HEAD top](ESP32/hardware/head/eczas_head_top.png) | ![Płytka MAIN top](ESP32/hardware/main/eczas_main_top.png) |
| Antena ferrytowa `L1` (~1,5 mH) + obwód LC 225 kHz + wtórnik JFET `MMBFJ310` (**9 SMD JLCPCB**, strefa `NO GND` pod cewką) | Wzmacniacz RF `MCP6022` + mieszacz `74HC4053D` + szerokopasmowy filtr IF 15,6 kHz MFB + wyjście audio `J6` (`D2/GPIO3`) + LDO `+3.3VA` + 4 diody LED + **Seeed Studio XIAO ESP32-S3** (**50 SMD JLCPCB**) |

### Najważniejsze cechy architektury
- **Wspólny przenośny silnik DSP C11 (`core/` + `app/` + `am_radio_dsp` + `net_proto` + `si4732_proto` + `ats_mini_ui`):** dekoder koherentny i różnicowy, CRC-8, Reed-Solomon RS(15,9), 2-godzinny holdover, obsługa sekund przestępnych oraz 29 testów automatycznych CTest (w tym testy na prawdziwych nagraniach radiowych 225 kHz).
- **Jednoczesny odbiór Zegara 225 kHz + Polskiego Radia Jedynka AM na płytce XIAO Rev 2.2:** przełączany w locie (`MODE TIME` / `MODE RADIO`), z wyjściem analogowym `J6 AUDIO_OUT (D2/GPIO3)` i opcjonalnym strumieniem `AUD <base64>` (G.711 µ-law, domyślnie WYŁ) do Web Audio (DSP DNR i AI mowy domyślnie WYŁ).
- **Opcjonalny serwer Wi-Fi, Web Radio (`/radio.wav`) i NTP Stratum 1 (`UDP:123`) na rdzeniu Core 0:** **domyślnie WYŁĄCZONY przy każdym starcie** (moc **11 dBm**, Bluetooth wyłączony) dla maksymalnej ciszy RF na 225 kHz.
- **KiCad 10 z wynikiem `0/0 ERC` i `0/0 DRC`** na schemacie modyfikacji **ATS-Mini V4** oraz obu płytkach Rev 2.2 (`HEAD` + `MAIN`), weryfikowany automatycznie w CI skryptem [`ESP32/hardware/verify_hardware.py`](ESP32/hardware/verify_hardware.py).

---

## Struktura repozytorium

| Ścieżka | Zawartość |
| --- | --- |
| [`doc/`](doc/) | **Główny przewodnik [ATS-Mini V4](doc/ATS_MINI.md)**, poradnik DIY ([`doc/START.md`](doc/START.md)), spis dokumentacji ([`doc/README.md`](doc/README.md)) oraz 4 oficjalne specyfikacje PDF w [`doc/spec/`](doc/spec/). |
| [`site/`](site/) | Statyczna strona **GitHub Pages**: Web Flasher 1 kliknięciem (domyślnie **ATS-Mini V4** + przełącznik **XIAO ESP32-S3**) + Monitor na żywo (Web Serial), zegar atomowy PL/UTC, sterowanie ATS-Mini V4 + lokalny uploader patcha SSB oraz filtry Web Audio. |
| [`tools/`](tools/) | Skrypty 1-komendowego wgrywania firmware z terminala ([`flash.ps1`](tools/flash.ps1), [`flash.sh`](tools/flash.sh) — domyślnie `ats-mini`, z opcją `xiao`) oraz testy parsera webowego ([`test_web_parser.mjs`](tools/test_web_parser.mjs)). |
| [`ESP32/core/`](ESP32/core/) | Przenośna biblioteka DSP C11 (CRC-8, RS(15,9), scrambling, demodulator strumieniowy) — bez zależności od ESP-IDF/FreeRTOS. |
| [`ESP32/app/`](ESP32/app/) | Maszyna stanów FIX, zegar z 2 h holdoverem, sekundy przestępne, harmonogram 1PPS, NMEA `$GPRMC`, logi `STS`/`FRM`/`EVT` i sterowanie LED. |
| [`ESP32/host/`](ESP32/host/) | Syntezator sygnału 225 kHz, obsługa WAV, symulowany HAL i narzędzie CLI `eczas-host` (`synth`, `decode`, `selftest`, `board`). |
| [`ESP32/firmware/`](ESP32/firmware/) | Firmware ESP-IDF 5.5.3 dla **ATS-Mini V4 (`ats_mini_esp32s3`)** i **Seeed Studio XIAO ESP32-S3 (`seeed_xiao_esp32s3`)** ([`ESP32/firmware/README.md`](ESP32/firmware/README.md)) oraz skrypt scalający obraz pod adres `0x0` ([`merge_bin.py`](ESP32/firmware/scripts/merge_bin.py)). |
| [`ESP32/hardware/`](ESP32/hardware/) | Projekt modyfikacji **[ATS-Mini V4](ESP32/hardware/ats_mini/)** (KiCad 10 `0/0 ERC` + schemat HD PNG/SVG) oraz kompletny projekt DIY KiCad 10 **Rev 2.2** ([`ESP32/hardware/README.md`](ESP32/hardware/README.md): `head/`, `main/`, pakiety `jlcpcb/`, `verify_hardware.py`). |
| [`ESP32/tests/`](ESP32/tests/) | 29 testów CTest (kodek, RS, CRC, demodulator, aplikacja, `am_radio_dsp`, `net_proto`, `ats_mini` / `si4732_proto`, matematyka HAL i testy integracyjne PTY). |
| [`ESP32/tools/`](ESP32/tools/) | Skrypt pełnych testów hosta (`ci_host.sh`) oraz pobieranie referencyjnych nagrań radiowych 225 kHz (`fetch_samples.sh`). |

---

## Dla programistów (budowanie i testy lokalne)

### 1. Testy hosta C11 (Clang, GCC, ASan/UBSan, 29 CTests + selftest)
```sh
./ESP32/tools/fetch_samples.sh   # opcjonalnie: włącza testy na realnych nagraniach 225 kHz (demod_real_wav, S15)
./ESP32/tools/ci_host.sh         # pełna weryfikacja: Clang -Werror, GCC Release + ASan/UBSan, selftest --quick
```

### 2. Kompilacja firmware (PlatformIO / ESP-IDF 5.5.3) dla obu płytek
```sh
cd ESP32/firmware
# Główna płytka: ATS-Mini V4
pio run -e ats_mini_esp32s3
python3 scripts/merge_bin.py \
  --build-dir .pio/build/ats_mini_esp32s3 \
  --output .pio/build/ats_mini_esp32s3/eczas-ats-mini-v4-merged.bin

# Własna płytka DIY: Seeed Studio XIAO ESP32-S3 (Rev 2.2)
pio run -e seeed_xiao_esp32s3
python3 scripts/merge_bin.py \
  --build-dir .pio/build/seeed_xiao_esp32s3 \
  --output .pio/build/seeed_xiao_esp32s3/eczas-xiao-esp32s3-merged.bin
```

### 3. Weryfikacja sprzętu i parsera Web Monitora
```sh
python3 ESP32/hardware/verify_hardware.py   # ATS-Mini V4 mod + KiCad 10 HEAD/MAIN, JLCPCB i zgodność pinów
node --test tools/test_web_parser.mjs       # testy jednostkowe parsera STS/FRM/EVT/CFG/NET/AUD/ATS i manifestów
```

---

## CI/CD i automatyzacja (GitHub Actions)

| Workflow | Zadanie |
| --- | --- |
| [**`ci.yml`**](.github/workflows/ci.yml) | Równoległe zadania przy każdym push/PR: `host-ci` (`shellcheck`, `cppcheck`, JS + `test_web_parser.mjs`, Clang `-Werror`, GCC Release + ASan/UBSan, 29 CTests, `selftest --quick`), pełny build **obu** środowisk ESP32-S3 (`ats_mini_esp32s3` oraz `seeed_xiao_esp32s3` + `merge_bin.py`) oraz `hardware-check` (`verify_hardware.py`). |
| [**`pages.yml`**](.github/workflows/pages.yml) | Buduje oba obrazy firmware (`ats_mini_esp32s3` + `seeed_xiao_esp32s3`), generuje `manifest-ats-mini.json` i `manifest.json` oraz publikuje Web Flasher + Monitor na żywo na **GitHub Pages**. |
| [**`release.yml`**](.github/workflows/release.yml) | Na każdy tag `v*` weryfikuje sprzęt, buduje oba firmware (`eczas-ats-mini-v4-merged.bin` + `eczas-xiao-esp32s3-merged.bin`), dołącza schematy ATS-Mini V4 (`ats_mini_eczas_mod.pdf`, `ats_mini_v4_wiring_render.png`), pakiety JLCPCB PCBA (`HEAD`/`MAIN`) i `SHA256SUMS.txt` w **GitHub Releases**. |

---

## Dokumentacja i oficjalne specyfikacje

Pełny spis dokumentacji znajduje się w **[`doc/README.md`](doc/README.md)**, a wszystkie 4 oficjalne dokumenty PDF (GUM / PCSK-225, wersje PL i EN) oraz artykuł z pomiarami jakości sygnału (IEEE Access 2026) w katalogu **[`doc/spec/`](doc/spec/)**.

---

## Licencja

Kod, firmware, strona WWW i projekty sprzętowe są udostępnione na licencji **MIT** — © 2024 e-CzasPL (oryginalny projekt referencyjny GUM), © 2026 cino893 (ten projekt). Pełny tekst: [`LICENSE`](LICENSE). Dokumenty w [`doc/spec/`](doc/spec/) zachowują prawa i licencje swoich autorów (specyfikacje GUM; artykuł IEEE Access — CC BY-NC-ND 4.0, dołączony bez zmian). Patch SSB `patch_full.h` (pu2clr/SI4735) nie jest częścią repozytorium — pobierasz go sam.

---

## English summary

Open-source **PCSK-225** (225 kHz, Solec Kujawski, Poland) long-wave atomic time & **Polskie Radio Program I (Jedynka) AM** receiver for **ESP32-S3** (PCSK-225 is the GUM designation of the official time signal; e-CzasPL is the GUM project and e-Czas Radio its radio service), supporting two hardware paths:

1. **Primary / Recommended: Off-the-shelf [ATS-Mini V4](doc/ATS_MINI.md)** (`ESP32-S3-WROOM-1` + `SI4732-A10` + 320×170 auto-detected `ST7789`/`GC9307` parallel LCD + rotary encoder + battery) — plays **Polskie Radio Jedynka 225 kHz AM** out-of-the-box with zero soldering, and becomes a standalone **PCSK-225** atomic clock with a verified 1-wire audio mod to **Pin 19 = `IO11` (`ADC2_CH0`)** and the required client-side local SI4732 SSB patch (`patch_full.h` uploaded to NVS in the **⚡ Flash** tab; KiCad 10 `0/0 ERC` + HD wiring render; zero proprietary binary blobs committed).
2. **Secondary / DIY Stationary: Custom Rev 2.2 Two-Board PCB (`HEAD` + `MAIN`, JLCPCB PCBA)** on **Seeed Studio XIAO ESP32-S3** with hardware **1PPS**, **NMEA `$GPRMC`**, simultaneous clock + AM audio (`J6 AUDIO_OUT`), and opt-in Core 0 Wi-Fi / `/radio.wav` / Stratum-1 NTP server (OFF by default, 11 dBm).

- **1-Click Browser Web Flasher & Live Monitor (ATS-Mini V4 default, PL/EN):** <https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/>
- **Prebuilt Firmware & Hardware Packages:** <https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest>
- **4 driverless TinyUSB Plug & Play USB modes (v2.2.0, both boards):** `Monitor` CDC-ACM `303A:4001` (default), `Time (NMEA)` CDC-ACM `303A:4002` (pure `$GPZDA` + `$GPRMC`, gpsd/chrony/Meinberg NTP), `Radio` UAC1 16 kHz mono microphone `303A:4003`, and `Radio + Time` IAD composite `303A:4004`. Switch with the ATS-Mini LCD menu, the Web Monitor or `USB MODE ...`; return to flashing with `BOOTLOADER`, a 1200-baud touch, the ATS-Mini `Tryb wgrywania (BOOT)` menu item or the BOOT button. After a verified SSB patch upload (your own local uncompressed `patch_init.h` / `patch_full.h`, never `patch_ssb_compressed.h`) Monitor switches itself to `Time (NMEA)`. **Not yet tested on real ATS-Mini V4 hardware (unit arriving 15 December).**
- **ATS-Mini V4 Guide (Polish):** [`doc/ATS_MINI.md`](doc/ATS_MINI.md) · **DIY XIAO Guide (Polish):** [`doc/START.md`](doc/START.md) · **Technical DSP Docs (English):** [`ESP32/README.md`](ESP32/README.md)
- **License:** MIT — © 2024 e-CzasPL, © 2026 cino893 ([`LICENSE`](LICENSE)). Documents in [`doc/spec/`](doc/spec/) keep their authors' rights (GUM specifications; the IEEE Access paper is CC BY-NC-ND 4.0, included unmodified).

