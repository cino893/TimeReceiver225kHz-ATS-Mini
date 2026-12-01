# Odbiornik czasu atomowego e-CzasPL (225 kHz) — ATS-Mini V4 & XIAO ESP32-S3

[![CI](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/actions/workflows/ci.yml/badge.svg)](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/actions/workflows/ci.yml)
[![Web Flasher](https://img.shields.io/badge/Web%20Flasher-Wgraj%201%20klikiem-2563eb?logo=espressif&logoColor=white)](https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/)
[![Latest Release](https://img.shields.io/github/v/release/cino893/TimeReceiver225kHz-ATS-Mini?label=Wydanie&color=16a34a)](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest)

Otwarty odbiornik i dekoder DSP **czasu atomowego e-CzasPL (PM, PCSK-225)** oraz **Polskiego Radia Program I (Jedynka, AM 225 kHz, Solec Kujawski)** dla mikrokontrolerów **ESP32-S3** — obsługujący **dwie ścieżki sprzętowe**:

1. **⭐ Ścieżka główna (polecana, najprostsza): kieszonkowe radio [ATS-Mini V4](doc/ATS_MINI.md)** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + enkoder + akumulator) — **Polskie Radio Jedynka 225 kHz AM działa od razu po 1 kliknięciu**, a po dolutowaniu **1 przewodu do Pin 19 (`IO11`)** radio staje się kieszonkowym zegarem atomowym e-CzasPL!
2. **Ścieżka DIY / stacjonarna (1PPS + NMEA): własna dwupłytkowa konstrukcja Rev 2.2 ([`HEAD` + `MAIN`](doc/START.md))** na **Seeed Studio XIAO ESP32-S3** (gotowe PCBA JLCPCB, sprzętowy 1PPS 100 ms, NMEA `$GPRMC`, wyjście audio `J6`, jednoczesny odbiór Zegar + Jedynka AM, opcjonalny serwer Wi-Fi / `/radio.wav` / NTP Stratum 1).

---

## ⭐ Główna metoda (polecana): ATS-Mini V4 + 1 kabelek

- **Wgraj firmware 1 kliknięciem (ATS-Mini V4 wybrana domyślnie!):**
  **<https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>** *(Chrome / Edge / Opera / Brave — zero instalacji!)*
- **🖥️ Interaktywny symulator ekranu i enkodera ATS-Mini V4 (piksel w piksel z firmware, bez sprzętu):** <https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/simulator.html>
- **Pełny przewodnik modyfikacji krok po kroku (Wariant A z gniazda 3,5 mm vs Wariant B 1 kabelek z SI4732 Pin 1, antena SMA 225 kHz, obsługa enkodera, lokalny patch SSB):**
  👉 **[`doc/ATS_MINI.md`](doc/ATS_MINI.md)** · **[Schemat KiCad 10 PDF (0/0 ERC)](ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf)**
- **Wgrywanie z terminala (domyślnie ATS-Mini V4):** `.\tools\flash.ps1` (Windows) lub `./tools/flash.sh` (Linux/macOS)

![Schemat podłączenia modyfikacji e-CzasPL na ATS-Mini V4 (Pin 19 = IO11)](ESP32/hardware/ats_mini/ats_mini_v4_wiring_render.png)

### Co dostajesz w firmware `ats_mini_esp32s3`?
- **Pełne sterowanie `SI4732-A10` (I2C):** **Polskie Radio Jedynka 225 kHz AM** i fale długie `LW 153–279 kHz` działają **od razu bez żadnego patcha**, a tryb **e-CzasPL 224 kHz USB SSB** z precyzyjnym `BFO` obsługuje opcjonalny własny patch SSB użytkownika wczytywany z lokalnego pliku `.h`/`.bin` do pamięci NVS przez Web Serial (**zero zastrzeżonych plików binarnych w repozytorium!**).
- **100% polski interfejs LCD `320×170` z pełnymi znakami diakrytycznymi (`ĄĆĘŁŃÓŚŹŻąćęłńóśźż`):** automatyczna detekcja sterowników **`ST7789`**, **`ST7789-HG`** i **`GC9307`** (`RDDID 0x04`), 4 ekrany projektowe (**`Zegar Atomowy`** z polskim dniem tygodnia i datą, **`PR Jedynka 225 kHz`** z S-meterem, **`Strojenie Anteny`** z paskiem `IO11 ADC %` i `CNR`, **`Menu Projektu`**) oraz dedykowana **`Zakładka e-CzasPL`** z podglądem na żywo i graficznymi checkboxami `[✓]`/`[ ]`.
- **Sterowanie enkoderem (`IO1/IO2/IO21`) i przełączniki ON/OFF prosto na ekranie:** krótkie kliknięcie otwiera **`Menu Projektu`** i **`Zakładkę e-CzasPL`**, gdzie jednym kliknięciem włączysz/wyłączysz **`Serwer HTTP + Wi-Fi`** (panel WWW + `/radio.wav` + NTP Stratum 1, domyślnie WYŁ), **`Wycinanie szumów (DNR)`** (domyślnie WYŁ), **`Audio przez USB`** (domyślnie WYŁ) oraz **`Głośnik wewnętrzny`**; długie przytrzymanie przełącza ekrany robocze (`Zegar → PR Jedynka → Strojenie Anteny`).
- **Próbkowanie `40 kS/s` DMA na `Pin 19 = IO11 (ADC2_CH0)`** zasilające ten sam silnik fazowy `eczas_core` (z automatycznym bezpiecznym wstrzymywaniem `ADC2` po włączeniu opcjonalnego `WIFI ON` i wznawianiem po `WIFI OFF`).
- **Automatyczne 3-minutowe okno nasłuchu czasu przed pełną godziną (`xx:57:00 – xx:00:00`):** gdy włączysz **`Serwer HTTP + Wi-Fi`**, ATS-Mini V4 co godzinę o `xx:57:00` sam wstrzymuje Wi-Fi i serwer HTTP/NTP, nasłuchuje na `IO11` świeżej ramki atomowej **e-CzasPL 225 kHz** (na LCD **`NASŁUCH CZASU`** + odliczanie `Wi-Fi za 2:45`) i automatycznie wznawia Wi-Fi zaraz po zdekodowaniu zweryfikowanej ramki (CRC OK) lub najpóźniej o `xx:00:00` — dzięki temu **NTP Stratum 1 pozostaje stale zsynchronizowany**, a Wi-Fi nigdy nie znika na dłużej niż 3 minuty. Szczegóły: [doc/ATS_MINI.md, punkt 4c](doc/ATS_MINI.md).
- **Nazwa urządzenia w sieci `eczas-ats-mini-serwer`:** nazwa hosta DHCP (opcja 12, ustawiana przez `esp_netif_set_hostname()` przed startem DHCP, więc router od razu pokazuje ją na liście klientów) i jednocześnie domyślna nazwa sieci własnego punktu dostępowego (`AP: eczas-ats-mini-serwer  192.168.4.1`); widoczna też w panelu WWW i w `/api/status` (`"hostname"`).

---

## Ścieżka DIY / stacjonarna: własne płytki Rev 2.2 (`HEAD` + `MAIN`) + Seeed Studio XIAO ESP32-S3

Jeśli potrzebujesz sprzętowego wyjścia **1PPS (100 ms)**, portu **NMEA `$GPRMC`**, jednoczesnego odbioru **Zegara 225 kHz + Polskiego Radia Jedynka AM** oraz **serwera Wi-Fi / `/radio.wav` / NTP Stratum 1** działającego równolegle z `ADC1` bez przerywania odbioru:

- **Pobierz gotowe paczki JLCPCB PCBA i oba obrazy firmware `.bin` (GitHub Releases):**
  **<https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest>**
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

Pełny spis dokumentacji znajduje się w **[`doc/README.md`](doc/README.md)**, a wszystkie 4 oficjalne dokumenty PDF (GUM / PCSK-225, wersje PL i EN) w katalogu **[`doc/spec/`](doc/spec/)**.

---

## English summary

Open-source **e-CzasPL 225 kHz** (PCSK-225, Solec Kujawski, Poland) long-wave atomic time & **Polskie Radio Program I (Jedynka) AM** receiver for **ESP32-S3** supporting two hardware paths:

1. **Primary / Recommended: Off-the-shelf [ATS-Mini V4](doc/ATS_MINI.md)** (`ESP32-S3-WROOM-1` + `SI4732-A10` + 320×170 auto-detected `ST7789`/`GC9307` parallel LCD + rotary encoder + battery) — plays **Polskie Radio Jedynka 225 kHz AM** out-of-the-box with zero soldering, and becomes a standalone **e-CzasPL 225 kHz** atomic clock with a verified 1-wire audio mod to **Pin 19 = `IO11` (`ADC2_CH0`)** (KiCad 10 `0/0 ERC` + HD wiring render + optional client-side local SSB patch loader to NVS; zero proprietary binary blobs committed).
2. **Secondary / DIY Stationary: Custom Rev 2.2 Two-Board PCB (`HEAD` + `MAIN`, JLCPCB PCBA)** on **Seeed Studio XIAO ESP32-S3** with hardware **1PPS**, **NMEA `$GPRMC`**, simultaneous clock + AM audio (`J6 AUDIO_OUT`), and opt-in Core 0 Wi-Fi / `/radio.wav` / Stratum-1 NTP server (OFF by default, 11 dBm).

- **1-Click Browser Web Flasher & Live Monitor (ATS-Mini V4 default, PL/EN):** <https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>
- **Prebuilt Firmware & Hardware Packages:** <https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest>
- **ATS-Mini V4 Guide (Polish):** [`doc/ATS_MINI.md`](doc/ATS_MINI.md) · **DIY XIAO Guide (Polish):** [`doc/START.md`](doc/START.md) · **Technical DSP Docs (English):** [`ESP32/README.md`](ESP32/README.md)

