# Start w 10 minut — poradnik dla początkujących (e-CzasPL 225 kHz)

Ten poradnik pokazuje, jak najszybciej uruchomić własny odbiornik **atomowego czasu urzędowego e-CzasPL (225 kHz, Solec Kujawski)** oraz **Polskiego Radia Program I (Jedynka, 225 kHz AM)**.

- **⭐ Część I (Ścieżka główna, polecana — start w 10 minut):** gotowe kieszonkowe radio **ATS-Mini V4** (`ESP32-S3` + `SI4732` + ekran LCD `320×170` + akumulator) — **1 kliknięcie w przeglądarce** i tylko **1 przewód lutowany**!
- **Część II (Alternatywa DIY / stacjonarna z 1PPS i NMEA):** własne płytki **Rev 2.2 (`HEAD` + `MAIN`)** zamawiane w JLCPCB + moduł **Seeed Studio XIAO ESP32-S3**.

---

# Część I (Główna — polecana): Start w 10 minut na **ATS-Mini V4**

> **Zero projektowania PCB, zero lutowania SMD i zero instalowania programów na komputerze.**
> Kupujesz gotowe radio **ATS-Mini V4**, wgrywasz nasz firmware **1 kliknięciem w przeglądarce** (**Polskie Radio Jedynka 225 kHz AM** działa od razu z głośnika i słuchawek!), a dla dekodera zegara atomowego **e-CzasPL 225 kHz** dolutowujesz tylko **1 przewód do Pin 19 (`IO11`)**.

![Schemat podłączenia modyfikacji e-CzasPL na ATS-Mini V4 (Pin 19 = IO11)](../ESP32/hardware/ats_mini/ats_mini_v4_wiring_render.png)

> 👉 **Szczegółowy przewodnik sprzętowo-programowy ATS-Mini V4:** [`doc/ATS_MINI.md`](ATS_MINI.md) · **Schemat KiCad 10 (`0/0 ERC`):** [`ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf`](../ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf)

### Krok 1 — Co potrzebujesz?
1. **Radio ATS-Mini V4** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + enkoder + bateria).
2. **Kabel USB-C z transmisją danych** (uwaga: kable od powerbanków często mają tylko żyły zasilania!).
3. **Do dekodera zegara atomowego e-CzasPL (1 kabelek do `IO11`):**
   - **Wariant A (najprostszy lut — duże pady gniazda 3,5 mm):** `C1 = 100 nF`, `R1 = 10 kΩ` (do `+3V3`), `R2 = 10 kΩ` (do `GND`), `R3 = 1 kΩ` (do Pin 19 `IO11`), **albo**
   - **Wariant B (minimum części — 1 kabelek + 1 rezystor):** `R4 = 1 kΩ` między **`SI4732-A10` Pin 1 (`LOUT`, przy kropce Pin 1)** a **ESP32-S3 Pin 19 (`IO11`)** *(⚠️ Pin 13 SI4732 to zegar `RCLK 32,768 kHz` — NIE lutuj tam audio!)*.
4. **Prosta antena ferrytowa 225 kHz na wtyku SMA Male** — antena teleskopowa słabo odbiera fale długie; najlepszy odbiór w mieszkaniu daje pręt ferrytowy (`~330–500 µH` + kondensator `1–1,5 nF` albo gotowa cewka LW/DCF77 `1,5 mH` + `330 pF` — przepis w [`doc/ATS_MINI.md`](ATS_MINI.md#4-krok-3--prosta-antena-ferrytowa-225-khz-na-złącze-sma)).

### Krok 2 — Wgraj firmware 1 kliknięciem (ATS-Mini V4 wybrana domyślnie!)

#### Przez przeglądarkę (Chrome / Edge / Opera / Brave)
1. Otwórz: **<https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>**
2. Karta **ATS-Mini V4 (ESP32-S3 + SI4732)** jest już **zaznaczona domyślnie** — od razu pod nią masz podgląd schematu lutowania.
3. Podłącz **ATS-Mini V4** kablem USB-C i włącz zasilanie radia.
4. Kliknij **„Wgraj firmware (1 klik)”**, wybierz port `USB JTAG/serial debug unit` i poczekaj ~20 s.
5. Ekran LCD radia sam rozpozna sterownik (`ST7789` lub `GC9307`) i uruchomi interfejs **e-CzasPL / Jedynka 225 kHz**!

#### Lub 1 komendą z terminala (domyślnie wgrywa ATS-Mini V4)
- **Windows (PowerShell):** `.\tools\flash.ps1`
- **Linux / macOS (Bash):** `./tools/flash.sh`

*(Wymaga tylko `esptool`: `pip install esptool`. Jeśli bootloader nie startuje automatycznie, przytrzymaj `BOOT / GPIO0` podczas włączania radia. Na radiu z firmware `v2.2.0+` najpierw wybierz w `MENU PROJEKTU` **`Tryb wgrywania (BOOT)`** — radio zgłosi się jako `USB JTAG/serial debug unit` i dopiero ten port wybierz do wgrywania.)*

### Krok 3 — Szybka obsługa polskiego ekranu LCD, zakładki `e-CzasPL` i enkodera
- **Obrót pokrętłem na ekranie głównym (`Zegar Atomowy` / `PR Jedynka`):** płynna regulacja głośności (`0..63`); na ekranie **`Strojenie Anteny`** reguluje `BFO ±10 Hz` (lub `LW ±1 kHz`).
- **Krótkie kliknięcie enkodera (`< 650 ms`):** otwiera polskie **`MENU PROJEKTU`** z dedykowaną **`Zakładką e-CzasPL`** na górze — w środku znajdziesz podgląd sygnału `e-CzasPL` oraz graficzne checkboxy `[✓]` / `[ ]` przełączane 1 kliknięciem:
  - `[ ]` **`Serwer HTTP + Wi-Fi`** (domyślnie WYŁ — uruchamia Wi-Fi + panel WWW + `/radio.wav` + serwer czasu NTP Stratum 1, bezpiecznie pauzując/wznawiając `ADC2`),
  - `[ ]` **`Wycinanie szumów (DNR)`** (domyślnie WYŁ — filtr DSP),
  - `•` **`Tryb USB`** — `Monitor` (domyślny, dla Web Monitora), `Czas (NMEA)` (zegar dla `gpsd`/`chrony`/Meinberg NTP), `Radio (Audio)` (mikrofon USB 16 kHz) lub `Radio+Czas` (oba naraz); klik → obrót → klik zapisuje i restartuje USB, szczegóły w [`ATS_MINI.md`, punkt 6b](ATS_MINI.md#6b-tryby-usb-plug--play-tinyusb-linux--windows-bez-sterowników),
  - `[✓]` **`Głośnik wewnętrzny`** (`IO10`),
  - oraz ustawienia radia: `Tryb pracy` (`e-CzasPL 225` / `Jedynka AM` / `Fale Długie`), `Głośność`, `Strojenie BFO`, `Częstotliwość LW`, `Jasność ekranu`.
- **Długie przytrzymanie enkodera (`>= 650 ms`):** przełącza 3 ekrany robocze (**`Zegar Atomowy` → `PR Jedynka 225 kHz` → `Strojenie Anteny`**), a w menu/zakładce natychmiast wraca krok wstecz.
- **Opcjonalny patch SSB dla trybu e-CzasPL (`224 kHz USB`):**
  - **Polskie Radio Jedynka 225 kHz AM** działa od razu bez żadnego patcha!
  - Do trybu SSB (`e-CzasPL 224 kHz USB`) połącz radio w zakładce **[📡 Monitor USB](https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/#monitor)** (`Połącz przez USB`) i w podzakładce **📻 ATS-Mini & Patch SSB** przeciągnij swój własny lokalny, nieskompresowany plik **`patch_init.h`** lub **`patch_full.h`** (albo surowy `.bin`; **nie** `patch_ssb_compressed.h`) na pole „Przeciągnij tutaj…” — przeglądarka zapisze go do pamięci **NVS** (`ssb_patch`), a radio samo przełączy się w Plug & Play **`Czas (NMEA)`** (repozytorium celowo nie zawiera ani nie pobiera żadnych zastrzeżonych plików binarnych patcha SSB; plik znajdziesz np. w lokalnych źródłach [PU2CLR SI4735](https://github.com/pu2clr/SI4735) lub [esp32-si4732/ats-mini](https://github.com/esp32-si4732/ats-mini)).
- **Wskazówka o Wi-Fi na ATS-Mini V4:** opcjonalne Wi-Fi + serwer HTTP/NTP są domyślnie **WYŁĄCZONE (`[ ]`)** przy starcie — włączysz je jednym kliknięciem enkodera w **`Zakładce e-CzasPL`** (lub komendą `WIFI ON`). Ze względu na sprzętowe ograniczenie `ADC2` w ESP32-S3, włączenie Wi-Fi bezpiecznie wstrzymuje próbkowanie `IO11`, a wyłączenie natychmiast je wznawia.

---

# Część II (Alternatywa DIY / stacjonarna): własne płytki Rev 2.2 (`HEAD` + `MAIN`) + Seeed Studio XIAO ESP32-S3

Poniższy poradnik krok po kroku opisuje budowę dedykowanego stacjonarnego **odbiornika atomowego czasu urzędowego e-CzasPL (z wyjściem 1PPS i NMEA) i Polskiego Radia Program I (Jedynka, 225 kHz, Solec Kujawski)** opartego o **Seeed Studio XIAO ESP32-S3** i dwie gotowe płytki **Rev 2.2** (`HEAD` + `MAIN`).

> **Zero lutowania SMD i zero instalowania programów na komputerze.**
> Płytki zamawiasz gotowe (zmontowane fabrycznie w JLCPCB), w domu wykonujesz tylko **4 proste połączenia**, a oprogramowanie wgrywasz **1 kliknięciem** w przeglądarce Chrome lub Edge (wybierając w Web Flasherze kartę **Seeed Studio XIAO ESP32-S3**)!

---

## 1. Co potrzebujesz (minimalna lista zakupów)

### A. Mikrokontroler (1 sztuka)
- **Seeed Studio XIAO ESP32-S3** (wersja podstawowa — nie potrzebujesz wersji Sense z kamerą).
  - Gdzie kupić w Polsce: **Botland**, **Kamami**, **Allegro**, **Seeed Studio** (~35–45 zł).

### B. Gotowe, zmontowane płytki `HEAD` i `MAIN` z JLCPCB (PCBA — 3 kliknięcia, zero lutowania SMD!)

Pobierz dwa gotowe archiwa z zakładki **[GitHub Releases](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest)**:
- **[`eczas-head-jlcpcb-pcba.zip`](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest/download/eczas-head-jlcpcb-pcba.zip)** — płytka antenowa `HEAD` (45 × 28 mm, 9 elementów SMD),
- **[`eczas-main-jlcpcb-pcba.zip`](https://github.com/cino893/TimeReceiver225kHz-ATS-Mini/releases/latest/download/eczas-main-jlcpcb-pcba.zip)** — płytka główna `MAIN` (94 × 56 mm, 50 elementów SMD — w tym szerokopasmowy filtr 15,6 kHz i wyjście audio `J6`).

Rozpakuj oba pliki ZIP. W każdym środku znajdziesz **3 pliki do wgrania na [jlcpcb.com](https://jlcpcb.com/)** (plus schemat PDF do podglądu):

1. **Klik 1 (Gerbery):** Kliknij **Add Gerber file** i wskaż `eczas_head_gerbers.zip` (dla drugiej płytki: `eczas_main_gerbers.zip`). Parametry PCB ustawią się same (2 warstwy, FR-4 1,6 mm).
2. **Klik 2 (Montaż SMD):** Włącz przełącznik **PCB Assembly** → wybierz **Economic** → **Assemble top side** → **Confirm**.
3. **Klik 3 (BOM i CPL):** Wgraj `bom_jlcpcb.csv` (Add BOM File) oraz `cpl_jlcpcb.csv` (Add CPL File) → kliknij **Process BOM & CPL** → sprawdź podgląd 3D i złóż zamówienie.

> **Dlaczego to takie tanie?** Aż **26 z 32 pozycji BOM** to części **JLCPCB Basic** (0 USD opłaty przygotowawczej), a wszystkie elementy SMD leżą wyłącznie po jednej stronie płytki (`Top`). Pełna tabela części i numerów LCSC jest w [`ESP32/hardware/README.md`](../ESP32/hardware/README.md).

### C. Antena / cewka ferrytowa ~1,5 mH — **bez ręcznego nawijania!**

Nie musisz nawijać kilkudziesięciu zwojów licy na pręcie ferrytowym. Najprostsze sposoby na gotową antenę za **2–10 zł**:

1. **Gotowy pręt ferrytowy z modułu DCF77** (Allegro / Botland / demontaż taniego zegarka radiowego DCF77) — bardzo często ma indukcyjność **1,0–2,2 mH**. Wylutuj lub odetnij istniejący kondensator równoległy (strojony fabrycznie na 77,5 kHz) i przylutuj samą cewkę do padów `L1`.
2. **Antena fal długich (LW / AM) ze starego radia tranzystorowego** — uzwojenie fal długich (LW, 150–285 kHz) ma zwykle **1,2–2,2 mH** i jest wręcz stworzone do odbioru 225 kHz!
3. **Gotowy dławik osiowy / ferrytowy 1,5 mH** (TME / Allegro, np. dławik osiowy lub na rdzeniu szpulkowym o wysokiej dobroci Q) — działa w mocniejszym sygnale (szczególnie w promieniu kilkuset km od Solca Kujawskiego), choć klasyczny pręt ferrytowy 6–10 cm daje dużo większy zasięg.

#### Dobór kondensatorów `C1 + C2` dla innej cewki niż 1,5 mH

Fabrycznie płytka `HEAD` Rev 2.1 ma wlutowane `C1 = 270 pF` + `C2 = 47 pF` (`C_tot ≈ 330 pF` z pojemnością montażową), co trafia prosto w **225 kHz dla `L1 ≈ 1,5 mH`** — bez konieczności montażu trymera `CT1` (oznaczony jako **DNP**).

Jeśli Twoja gotowa cewka ma inną indukcyjność (zmierzoną miernikiem LCR lub znaną ze specyfikacji), dobierz kondensatory C0G/NP0 według tabeli:

| Indukcyjność `L1` | Wymagana pojemność `C_tot` (225 kHz) | Zalecane `C1 + C2` (bez `CT1`) |
| --- | --- | --- |
| **1,0 mH** | 500 pF | **470 pF + 15 pF** (~485 pF) |
| **1,2 mH** | 417 pF | **390 pF + 15 pF** (~405 pF) |
| **1,5 mH (domyślna)** | **334 pF** | **270 pF + 47 pF** (fabryczne w Rev 2.1) |
| **1,8 mH** | 278 pF | **220 pF + 47 pF** (~265 pF) |
| **2,2 mH** | 227 pF | **180 pF + 33 pF** (~215 pF) |

> **Wskazówka:** Jeśli nie masz miernika indukcyjności, a sygnał jest słaby, możesz dolutować na pady `CT1` mały trymer 5–30 pF lub równolegle do `C2` przetestować kondensator 47–150 pF C0G/NP0, obserwując pasek **CNR (dB)** w monitorze na żywo.

### D. Drobne akcesoria montażowe (Botland / Allegro / TME)
- **Przewód 3-żyłowy (0,5–2 m)** do połączenia `HEAD ↔ MAIN` — najlepiej cienki kabel mikrofonowy/audio w ekranie (2 żyły + oplot jako masa `GND`), ewentualnie 3 przewody DuPont/goldpin skręcone razem.
- **2× listwa żeńska goldpin 1×7 (raster 2,54 mm)** — pod moduł Seeed Studio XIAO ESP32-S3 (`U5`), żeby można go było łatwo wypiąć.
- **2× listwa goldpin 1×3 (raster 2,54 mm)** dla złączy `J1` i `J2` (albo wlutuj przewód bezpośrednio w płytki).
- *(Opcjonalnie)* **1× listwa goldpin 1×4 (raster 2,54 mm)** dla `J5` (`PPS_NMEA`), jeśli planujesz podłączyć wyjście `1PPS` / `NMEA` np. do Raspberry Pi, serwera NTP lub innego projektu.
- *(Opcjonalnie)* **1× listwa goldpin 1×2 (raster 2,54 mm)** dla `J6` (`AUDIO_OUT`, pin `D2/GPIO3`), jeśli chcesz podłączyć mały wzmacniacz / aktywny głośniczek do słuchania **Polskiego Radia Jedynka AM** bezpośrednio z płytki (możesz też słuchać w przeglądarce przez USB-C w sekcji *Polskie Radio Jedynka AM*!).
- **Kabel USB-C z transmisją danych** (uwaga: kable dołączane do powerbanków lub słuchawek często mają tylko żyły zasilania i komputer nie wykryje płytki!).

---

## 2. Cztery proste połączenia w domu

Po wyjęciu zmontowanych płytek `HEAD` i `MAIN` z paczki JLCPCB robisz wyłącznie te **4 kroki** (zwykła lutownica kolbowa wystarczy):

| Krok | Co łączysz | Szczegóły |
| --- | --- | --- |
| **1** | **Cewka `L1` na płytce `HEAD`** | Przylutuj 2 wyprowadzenia anteny ferrytowej do padów `L1`. Kierunek (biegunowość) cewki **nie ma znaczenia**. Pad `CT1` zostaw pusty. |
| **2** | **Kabelek 3-żyłowy `HEAD ↔ MAIN`** | Połącz złącze `J1` (na `HEAD`) z `J2` (na `MAIN`) dokładnie **1 do 1**:<br>• **Pin 1** (`+5V_HEAD`) ↔ **Pin 1** (`+5V_HEAD`)<br>• **Pin 2** (sygnał) ↔ **Pin 2** (sygnał)<br>• **Pin 3** (`GND` + ekran kabla) ↔ **Pin 3** (`GND`) |
| **3** | **Moduł `XIAO ESP32-S3` na `MAIN`** | Wlutuj dwie listwy żeńskie 1×7 w miejsce `U5` na płytce `MAIN` i wepnij moduł **portem USB-C w stronę górnej krawędzi płytki** (zgodnie z nadrukiem `USB-C` na płytce). |
| **4** | **Kabel USB-C do komputera** | Podłącz USB-C do gniazda w XIAO ESP32-S3 — to jednocześnie zasilanie całego odbiornika i port do programowania oraz podglądu zegara. |

> **Ważne:** Zasilaj układ **wyłącznie** przez gniazdo USB-C na XIAO ESP32-S3. Pin 12 (`3V3_OUT`) na XIAO jest celowo niepodłączony — analogowa część odbiornika ma własny, cichy stabilizator `+3.3VA` (`U4`).

---

## 3. Programowanie ESP32 — 1 kliknięcie w przeglądarce!

Nie musisz instalować Arduino IDE, PlatformIO ani Pythona.

### Metoda zalecana: Web Flasher w przeglądarce (Chrome / Edge / Opera / Brave)

1. Otwórz stronę: **<https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>**
2. Podłącz **Seeed Studio XIAO ESP32-S3** kablem USB-C do komputera.
3. Kliknij duży przycisk **„Wgraj firmware (1 klik)”**.
4. W oknie przeglądarki wybierz port **`USB JTAG/serial debug unit`** (Windows: `COMx`, Linux: `/dev/ttyACMx`, macOS: `/dev/cu.usbmodem...`).
5. Poczekaj ok. 20 sekund na komunikat o zakończeniu — gotowe!

### Alternatywa z terminala (1 komenda — dla Firefox / Safari / bez przeglądarki)

Jeśli wolisz konsolę, repozytorium ma gotowe skrypty, które same pobierają najnowszy scalony obraz z GitHub Releases i wgrywają go pod adres `0x0` (domyślnie dla **ATS-Mini V4**; dodaj `-Board xiao` / `--board xiao` dla płytki **Seeed Studio XIAO ESP32-S3**):

- **Windows (PowerShell):**
  ```powershell
  .\tools\flash.ps1              # ATS-Mini V4 (domyślnie)
  .\tools\flash.ps1 -Board xiao  # Seeed Studio XIAO ESP32-S3 (PCB Rev 2.2)
  ```
- **Linux / macOS (Bash):**
  ```bash
  ./tools/flash.sh               # ATS-Mini V4 (domyślnie)
  ./tools/flash.sh --board xiao  # Seeed Studio XIAO ESP32-S3 (PCB Rev 2.2)
  ```

*(Wymaga tylko `esptool`: `pip install esptool`.)*

---

## 4. Strojenie anteny w mieszkaniu krok po kroku

Nadajnik Polskiego Radia Jedynka (**225 kHz**, sygnał czasu **e-CzasPL / PCSK-225**) nadaje z **Solca Kujawskiego** (koło Bydgoszczy) i pokrywa całą Polskę oraz sąsiednie kraje.

1. Na stronie **[Web Flashera](https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/)** przewiń do sekcji **„Monitor na żywo i zegar e-Czas 225 kHz”** i kliknij **„Połącz z XIAO (115200)”** (wybierz ten sam port USB).
2. **Odsuń płytkę `HEAD`** (dzięki kabelkowi 0,5–2 m) z dala od komputera, monitora, zasilaczy laptopowych, ładowarek USB i lamp LED — to główne źródła zakłóceń na falach długich. Najlepiej postawić ją na parapecie lub na końcu biurka.
3. **Obracaj powoli pręt ferrytowy na płasko.** Antena ferrytowa odbiera najsilniej, gdy **oś pręta jest prostopadła** do kierunku na **Solec Kujawski** (czyli pręt ustawiony „bokiem” do Solca Kujawskiego, a nie końcem w jego stronę).
4. **Obserwuj pasek `CNR (dB)` w monitorze na żywo:**
   - `< 10 dB` — zbyt słaby sygnał lub silne zakłócenia (odsuń `HEAD` od elektroniki / obróć o 90°),
   - `12–18 dB` — odbiór działa (dekoder koherentny potrafi już wyłapać ramki),
   - **`> 20 dB`** — świetny odbiór, stabilna synchronizacja!
5. **Sprawdź poziom ADC i trymer `RV1`:**
   - W monitorze sprawdź kafelek **Poziom ADC (RMS / zakres)**. Zakres `min..max` powinien mieścić się z zapasem między `0` a `4095` (bez ostrzeżenia **PRZESTEROWANIE!**).
   - Jeśli sygnał się przesterowuje (lub jest bardzo słaby mimo dobrego ustawienia anteny), obróć delikatnie małym śrubokrętem potencjometr **`RV1`** na płytce `MAIN`.
6. **Obserwuj 4 diody LED na płytce `MAIN` (i w monitorze na ekranie):**
   - **`D2` biała (`DCD`)** — zapala się, gdy odbiornik wykrył nośną 225 kHz,
   - **`D1` czerwona (`FRM`)** — mruga co 3 sekundy przy każdej poprawnie odebranej ramce czasu,
   - **`D3` zielona (`FIX`)** — zapala się na stałe po zsynchronizowaniu zegara z czasem atomowym GUM (zwykle po 2–3 poprawnych ramkach, czyli w **6–12 sekund**),
   - **`D4` żółta (`1PPS`)** — mruga dokładnie raz na sekundę (impuls 100 ms równo na początku każdej sekundy UTC).

---

## 5. Opcjonalny serwer Wi-Fi, Web Radio (`/radio.wav`) i NTP Stratum 1 (`UDP:123`)

Aby zachować maksymalną ciszę radiową na falach długich 225 kHz, **Wi-Fi jest domyślnie WYŁĄCZONE po każdym uruchomieniu XIAO ESP32-S3**. Gdy chcesz słuchać Polskiego Radia Jedynka na telefonie lub zsynchronizować czas w sieci domowej:

1. W Monitorze na żywo (po połączeniu USB-C) w karcie **„Serwer Wi-Fi, Web Radio i NTP”** wpisz nazwę swojej sieci (SSID) i hasło oraz kliknij **„Zapisz sieć i połącz”** (lub po prostu włącz przełącznik **Wi-Fi ON**, aby uruchomić własny punkt dostępowy `eCzas-225kHz` pod adresem `192.168.4.1`).
2. Wi-Fi uruchamia się na rdzeniu **Core 0** z obniżoną mocą nadajnika **11 dBm** (minimalne zakłócenia EMI; `ADC1_CH0` na `GPIO1` nie ma konfliktu sprzętowego z Wi-Fi). Trzymaj płytkę antenową `HEAD` **1–2 m** od `MAIN`.
3. Po uzyskaniu adresu IP masz dostęp do:
   - **`http://<ip>/`** — lokalny polski panel WWW z czasem atomowym, statusem `FIX` / `CNR` oraz wbudowanym odtwarzaczem `<audio>` Polskiego Radia Jedynka,
   - **`http://<ip>/radio.wav`** — bezpośredni strumień PCM 8 kHz 16-bit mono (działa na telefonie, w przeglądarce i w VLC; pamiętaj o przełączeniu trybu na `MODE RADIO`),
   - **`http://<ip>/api/status`** — status odbiornika w formacie JSON,
   - **`<ip>:123` (UDP)** — **lokalny serwer czasu NTP Stratum 1** (`Reference ID: ECZ`, RFC 5905) do synchronizacji komputerów, routerów i serwerów w sieci LAN (np. `ntpdate -q <ip>` lub `server <ip> iburst` w Chrony).
4. Kliknięcie **Wi-Fi OFF** (lub komenda `WIFI OFF`) całkowicie wyłącza radio Wi-Fi i przywraca pełną ciszę RF.

---

## 6. Zamienniki części w polskich sklepach (TME / Botland / Allegro / LCSC)

Zgodnie z zasadą projektu **„dostępność ważniejsza od egzotycznych parametrów”**, wszystkie kluczowe elementy łatwo kupisz również w Polsce (jeśli lutujesz samodzielnie lub wymieniasz pojedynczy element):

| Element | Oznaczenie | LCSC (JLCPCB) | Gdzie kupić w Polsce / popularny zamiennik |
| --- | --- | --- | --- |
| **Seeed Studio XIAO ESP32-S3** | `U5` | — (THT w domu) | **Botland**, **Kamami**, **Allegro**, Seeed Studio |
| **JFET N-ch `MMBFJ310`** (SOT-23) | `Q1` | `C33416` | **TME / Allegro**: `MMBFJ310LT1G`; zamienniki 1:1: `MMBFJ309`, `MMBF4393` |
| **2× Op-amp `MCP6022-I/SN`** (SOIC-8) | `U1`, `U3` | `C57639` | **TME / Botland / Allegro**: `MCP6022-I/SN`; zamiennik LCSC: `TSV912IDT` (`C1509138`) |
| **Multiplekser `74HC4053D`** (SOIC-16) | `U2` | `C547012` | **TME / Allegro**: `74HC4053D`, `CD74HC4053M96`, `SN74LV4053ADR` |
| **LDO 3,3 V `XC6206P332MR`** (SOT-23) | `U4` | `C5446` (**Basic**) | **Allegro / TME**: `XC6206P332MR`; upgrade niskoszumowy 1:1 (ten sam pinout): `MCP1700-3302E/TT` (**TME / Botland**) |
| **Potencjometr SMD 100 kΩ `TC33X`** | `RV1` | `C719186` | **TME**: `Bourns TC33X-2-104E` |
| **Kondensatory filtra `10 nF C0G`** (0805) | `C13`, `C14` | `C527201` | **TME**: dowolny MLCC 0805 `10 nF 50 V C0G/NP0` *(ważny dielektryk C0G!)* |
| **Kondensatory rezonansowe `270 pF` / `47 pF` C0G** | `C1`, `C2` | `C113828` / `C14857` | **TME / Allegro**: MLCC 0805 `C0G/NP0 50 V` (wartości dobrane do `L1`) |
| **Rezystory 0805 (1%), LED 0805, koralik `FB1`** | różne | wszystkie **Basic** | **TME / Botland / Allegro**: standardowe SMD 0805 (pełna lista w [`ESP32/hardware/README.md`](../ESP32/hardware/README.md)) |
| **Antena ferrytowa ~1,5 mH** | `L1` | — (THT w domu) | **Allegro / Botland**: cewka z modułu DCF77 (po usunięciu kondensatora 77,5 kHz) lub antena LW ze starego radia |

---

## 7. Najczęstsze problemy (FAQ początkującego)

### Komputer nie widzi portu USB / przeglądarka nie pokazuje XIAO ESP32-S3
1. **Sprawdź kabel USB-C** — to przyczyna 80% problemów! Użyj kabla do transmisji danych (np. od telefonu), a nie kabla „tylko do ładowania”.
2. **Wejdź ręcznie w tryb bootloadera:** przytrzymaj malutki przycisk **`B` (BOOT)** na płytce XIAO, wciśnij i puść **`R` (RESET)**, a dopiero potem puść **`B` (BOOT)**. Port `USB JTAG/serial debug unit` pojawi się natychmiast.
3. Upewnij się, że używasz **Chrome, Edge, Opera lub Brave** (Firefox i Safari nie obsługują Web Serial — użyj wtedy `.\tools\flash.ps1` lub `./tools/flash.sh`).

### Brak sygnału w bloku / niski CNR (< 10 dB)
1. **Zakłócenia z biurka:** zasilacze impulsowe, monitory LCD/OLED, listwy LED i ładowarki USB potrafią całkowicie zagłuszyć 225 kHz z odległości 30 cm. Odsuń płytkę `HEAD` na pełną długość kabla (1–2 m), najlepiej w pobliże okna.
2. **Ustawienie anteny:** obracaj pręt powoli o 15–30° co kilka sekund — różnica między maksimum a minimum (tzw. zerem kierunkowym) potrafi przekroczyć 20 dB!
3. **Przerwa konserwacyjna nadajnika:** bardzo rzadko (zwykle wybrane wtorki w godzinach przedpołudniowych) nadajnik w Solcu Kujawskim ma planowaną przerwę konserwacyjną. Wieczorem i w nocy sygnał fal długich bywa jeszcze mocniejszy.
4. **Niestrojona cewka `L1`:** jeśli używasz innej cewki niż ~1,5 mH (np. z radia lub modułu DCF77, w którym został fabryczny kondensator 77,5 kHz!), obwód rezonansowy nie trafia w 225 kHz — sprawdź tabelę `L1` vs `C1 + C2` w sekcji 1C.

### Odwrócony kabel `J1 ↔ J2` lub brak reakcji toru analogowego
- Jeśli pomyliłeś kolejność przewodów w kablu `J1 ↔ J2` (np. zamienione `+5V_HEAD` z `GND`), odłącz USB-C i popraw okablowanie.
- Szybki test multimetrem (z podłączonym USB-C, bez płytki `HEAD`):
  - na wyjściu stabilizatora `U4` (pin 2) powinno być **`+3,30 V`**,
  - w punkcie `/VREF` (np. na `TP1` lub `C23`) powinno być **`+1,65 V`**.

### Jak sprawdzić, czy samo XIAO działa, zanim jeszcze przyjdą płytki PCB?
1. Podłącz **goły moduł Seeed Studio XIAO ESP32-S3** kablem USB-C do komputera.
2. Wgraj firmware na **[stronie Web Flashera](https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/)** przełącz się na zakładkę **📡 Monitor USB** i kliknij **„Połącz przez USB”**.
3. W podzakładce **🛠️ Diagnostyka (LED & Konsola)** po ~2 sekundach zobaczysz poprawne komunikaty startowe (`eczas: LO conf=...`, `ADC1 ch0 GPIO1 40 kHz frame 400`, `EVT,adc fs 40000.x Hz`) oraz cykliczne linie `STS,...` co 1 sekundę.
4. Możesz też kliknąć przycisk **„Tryb Demo”**, żeby zobaczyć, jak wygląda żywy zegar atomowy i wskaźnik strojenia anteny podczas odbioru.

---

## Co dalej?

- **Pełna dokumentacja sprzętu, schematy i BOM:** [`ESP32/hardware/README.md`](../ESP32/hardware/README.md)
- **Opis firmware, pinoutu i logów diagnostycznych:** [`ESP32/firmware/README.md`](../ESP32/firmware/README.md)
- **Indeks dokumentacji i oficjalne specyfikacje PDF (GUM / PCSK-225):** [`doc/README.md`](README.md)
