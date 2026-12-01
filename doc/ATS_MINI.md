# ATS-Mini V4 — Przewodnik główny (1 kabelek + zegar atomowy e-CzasPL 225 kHz + Jedynka AM)

> **To jest główna, najprostsza i zalecana ścieżka uruchomienia projektu e-CzasPL 225 kHz!**
> Nie musisz zamawiać własnych płytek PCB ani lutować 59 elementów SMD. Wystarczy gotowe kieszonkowe radio **ATS-Mini V4** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + enkoder obrotowy + akumulator), **1 kliknięcie w przeglądarce** oraz **1 prosty przewód** do wolnego pinu `IO11` (`Pin 19`).

---

## Schemat podłączenia modyfikacji (HD 2400×1500)

![Schemat podłączenia modyfikacji e-CzasPL na ATS-Mini V4 (Pin 19 = IO11)](../ESP32/hardware/ats_mini/ats_mini_v4_wiring_render.png)

- **Pełny schemat KiCad 10 (0 błędów, 0 ostrzeżeń ERC):** [`ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf`](../ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf) · [`ats_mini_eczas_mod.svg`](../ESP32/hardware/ats_mini/ats_mini_eczas_mod.svg)
- **Web Flasher 1 kliknięciem (ATS-Mini V4 wybrana domyślnie):** **<https://cino893.github.io/TimeReceiver225kHz-ESP32-source/>**

---

## 1. Co działa od razu, a do czego służy modyfikacja 1-przewodowa?

| Funkcja na ATS-Mini V4 | Bez lutowania (samo wgranie firmware) | Po dodaniu modyfikacji `IO11` (Pin 19) |
| --- | :---: | :---: |
| **Polskie Radio Jedynka 225 kHz AM** (głośnik + słuchawki) | **Działa od razu!** | **Działa od razu!** |
| **Fale długie LW (153–279 kHz)** + miernik RSSI/SNR na LCD | **Działa od razu!** | **Działa od razu!** |
| **Auto-detekcja LCD** (`ST7789` / `ST7789-HG` / `GC9307`) + bateria | **Działa od razu!** | **Działa od razu!** |
| **Dekoder czasu atomowego e-CzasPL 225 kHz** (DSP w ESP32-S3) | Wymaga sygnału audio na `IO11` | **Pełny zegar atomowy na LCD + USB!** *(wymaga też własnego patcha SSB w NVS — patrz sekcja 5)* |

---

## 2. Krok 1 — Wgraj firmware na ATS-Mini V4 (1 kliknięcie)

Możesz wgrać firmware jeszcze zanim otworzysz obudowę radia!

### Metoda zalecana (przeglądarka Chrome / Edge / Opera / Brave)
1. Otwórz: **<https://cino893.github.io/TimeReceiver225kHz-ESP32-source/>**
2. Upewnij się, że w kroku 1 wybrana jest karta **ATS-Mini V4 (ESP32-S3 + SI4732)** *(jest zaznaczona domyślnie!)*.
3. Podłącz **ATS-Mini V4** kablem USB-C (z transmisją danych) i włącz zasilanie radia.
4. Kliknij **„Wgraj firmware (1 klik)”** i wybierz port `USB JTAG/serial debug unit`.
5. Po ~20 sekundach na ekranie LCD radia uruchomi się interfejs **e-CzasPL / Jedynka 225 kHz**!

### Metoda z terminala (Windows / Linux / macOS — domyślnie wgrywa ATS-Mini V4)
- **Windows (PowerShell):**
  ```powershell
  .\tools\flash.ps1
  ```
- **Linux / macOS (Bash):**
  ```bash
  ./tools/flash.sh
  ```

> **Wskazówka (tryb bootloadera):** gdyby port USB nie chciał rozpocząć wgrywania, przytrzymaj wciśnięte pokrętło enkodera (lub przycisk `BOOT` / `GPIO0`) podczas włączania zasilania lub podłączania kabla USB-C.

---

## 3. Krok 2 — Modyfikacja audio → ADC (`Pin 19 = IO11 / ADC2_CH0`)

> ⚠️ **Zasada bezpieczeństwa przed otwarciem obudowy:**
> 1. **Odłącz kabel USB-C** i **przełącz wyłącznik zasilania w pozycję OFF** (a najlepiej wypnij złącze akumulatora LiPo).
> 2. Na module **ESP32-S3-WROOM-1** (widok z góry, antena PCB u góry) odnajdź **Pin 19 = `IO11` (`ADC2_CH0`)** — to jest **5. pad kasztelowy od lewej na dolnej krawędzi modułu** (licząc: `15=IO3`, `16=IO46`, `17=IO9`, `18=IO10`, **`19=IO11`**, `20=IO12`).
> 3. Po przylutowaniu sprawdź lupą lub multimetrem, czy nie ma zwarcia między **Pin 19 (`IO11`)** a sąsiednimi padami **Pin 18 (`IO10` — wzmacniacz głośnika)** i **Pin 20 (`IO12`)**.

Wybierz **jeden** z dwóch wariantów (oba są w pełni wspierane przez ten sam firmware):

### Wariant A — Najprostszy lut (z gniazda słuchawkowego 3,5 mm, duże pady)
Idealny, jeśli nie chcesz lutować blisko małych nóżek układu `SI4732-A10`:

| Element | Wartość | Połączenie |
| --- | --- | --- |
| `C1` | `100 nF` (ceramiczny, dowolny) | Lewy kanał (`L`) gniazda 3,5 mm → węzeł polaryzacji |
| `R1` | `10 kΩ` | Węzeł polaryzacji → `+3V3` (np. Pin 2 ESP32-S3) |
| `R2` | `10 kΩ` | Węzeł polaryzacji → `GND` (np. masa gniazda 3,5 mm) |
| `R3` | `1 kΩ` (ochrona szeregowa) | Węzeł polaryzacji → **ESP32-S3 Pin 19 (`IO11`)** |

*Dlaczego `C1 + R1 + R2`?* Za kondensatorem sprzęgającym gniazda słuchawkowego sygnał audio ma średnią `0 V` (wchodzi w napięcia ujemne). Dzielnik `R1/R2` podnosi go do połowy zakresu przetwornika (`+1,65 V`), a `R3 = 1 kΩ` chroni wejście ADC.

### Wariant B — Minimum części (1 kabelek + 1 rezystor `1 kΩ` z SI4732)
Dla osób z cienkim grotem lutownicy — zaledwie **jeden rezystor i jeden przewód**:

- Połącz **`SI4732-A10` Pin 1 (`LOUT / DFS`, tuż przy kropce oznaczającej Pin 1 — przed kondensatorem sprzęgającym)** przez szeregowy rezystor **`R4 = 1 kΩ`** prosto do **ESP32-S3 Pin 19 (`IO11`)**.
- Wyjście `LOUT` ma już wewnętrzną polaryzację stałoprądową ~`1,2–1,6 V DC`, więc nie potrzebuje dodatkowego dzielnika! Dodatkowo dźwięk trafia do ADC nawet wtedy, gdy wyciszysz wbudowany głośnik (`SPK OFF`, `IO10 = 0`).

> ⚠️ **WAŻNE OSTRZEŻENIE DOTYCZĄCE PINU SI4732-A10 (SOIC-16):**
> Wyjście audio `LOUT` znajduje się na **Pinie 1** (`ROUT` na **Pinie 2**).
> **Pin 13** układu `SI4732-A10` to wejście zegara referencyjnego **`RCLK` (32,768 kHz)** — **NIE lutuj tam przewodu audio!**

---

## 4. Krok 3 — Prosta antena ferrytowa 225 kHz na złącze SMA

Dołączona do radia teleskopowa antena VHF/FM ma słabą skuteczność na falach długich 225 kHz (długość fali to aż 1333 m!). Najlepszy odbiór w mieszkaniu daje prosta **antena ferrytowa 225 kHz na wtyku SMA Male**:

- **Rdzeń:** pręt ferrytowy do fal długich/średnich (np. `Ø 10 × 140 mm` lub gotowa cewka ferrytowa LW ze starego radia / modułu DCF77).
- **Uzwojenie:** ok. **100 zwojów** drutu nawojowego `0,2–0,3 mm` (indukcyjność `L_ANT ≈ 330–500 µH`) — lub gotowa cewka `~470 µH` / `1,5 mH`.
- **Kondensator rezonansowy `C_TUNE` (równolegle z cewką, dielektryk C0G/NP0 lub foliowy MKP):**
  - dla `L ≈ 330 µH` → `C_TUNE ≈ 1,5 nF` (+ trymer `50–100 pF`),
  - dla `L ≈ 470 µH` → `C_TUNE ≈ 1,0 nF` (+ trymer `50–100 pF`),
  - dla `L ≈ 1,5 mH` (np. cewka DCF77 bez fabrycznego kondensatora 77,5 kHz) → `C_TUNE ≈ 330 pF`.
- Podłącz końcówki obwodu równoległego do wtyku **SMA Male** i wkręć w gniazdo antenowe ATS-Mini V4.
- **Ustawienie:** połóż pręt ferrytowy **prostopadle** (bokiem) do kierunku na **Solec Kujawski** i z dala od zasilaczy impulsowych / monitora.

---

## 5. Obsługa ekranu LCD i enkodera obrotowego

### Krótkie kliknięcie enkodera (zmiana aktywnego parametru na dolnym pasku)
Kolejne krótkie kliknięcia przełączają podświetlony parametr, a **obrót pokrętłem** zmienia jego wartość:

| Parametr na pasku | Zakres / działanie |
| --- | --- |
| **`BFO`** | Dokładne strojenie częstotliwości pośredniej w trybie `e-CzasPL` (`±10 Hz` na krok; cel: nośna 225 kHz w okolicach `988,70 Hz` IF przy nastrojeniu na `224 kHz USB`, czyli zwykle `BFO ≈ +11 Hz`) |
| **`VOL`** | Głośność toru audio `SI4732` (`0..63`) — ustaw na ok. `35–50`, aby wskaźnik `IO11 ADC` pokazywał `15–65%` bez przesterowania |
| **`TRYB`** | Przełączanie trybu radia: **`e-CzasPL`** (`224 kHz USB`), **`Jedynka AM`** (`225 kHz AM`), **`LW`** (`153–279 kHz` ręcznie) |
| **`SPK`** | Włączenie/wyłączenie wbudowanego głośnika (`IO10`) — w Wariancie B możesz wyciszyć głośnik w nocy, a dekoder zegara nadal będzie działał! |
| **`BL`** | Jasność podświetlenia ekranu LCD (`10–100%`, PWM na `GPIO38`) |

### Długie przytrzymanie enkodera (`> 800 ms`)
Przełącza widok ekranu między dwoma trybami:
1. **Widok główny (Zegar Atomowy / Radio):** duży zegar `HH:MM:SS`, data `YYYY-MM-DD (CET/CEST)`, pasek postępu 60 s, status `FIX` / `SYNC` / `WAIT`, bateria `% / V`, paski `CNR` i `SI4732 RSSI / SNR`.
2. **Widok diagnostyczny (Strojenie Anteny + Test Modyfikacji):** duży miernik **SI4732 RSSI (dBµV)**, **SI4732 SNR (dB)**, **e-CzasPL CNR (dB)**, **poziom audio `IO11 ADC %`** (natychmiastowe potwierdzenie, czy Twój lut działa!), typ wykrytego panelu (`ST7789` / `GC9307`) oraz status patcha SSB w NVS.

---

## 6. Opcjonalny patch SSB SI4732 (dla trybu e-CzasPL 224 kHz USB)

> **Ważna uwaga prawna (czyste repozytorium Open Source):**
> Układ `SI4732-A10` odbiera **Polskie Radio Jedynka 225 kHz AM** natywnie (bez żadnego patcha). Natomiast tryb **SSB (`224 kHz USB`)** wymagany do przeniesienia modulacji fazowej e-CzasPL na częstotliwość pośrednią `988,7 Hz` wymaga wgrania binarnego patcha SSB firmy Silicon Labs / Skyworks.
> **To repozytorium celowo NIE zawiera żadnych zastrzeżonych plików binarnych patcha SSB.**

Jeśli posiadasz własny lokalny plik patcha SSB (np. `patch_init.h` lub `.bin` ze swojego zestawu deweloperskiego `PU2CLR SI4735` / `ats-mini`), możesz go wgrać bezpośrednio do nieulotnej pamięci **NVS** swojego ATS-Mini V4 **w 100% lokalnie po stronie przeglądarki**:

1. Podłącz **ATS-Mini V4** kablem USB-C i otwórz **[Web Monitor](https://cino893.github.io/TimeReceiver225kHz-ESP32-source/)**.
2. Kliknij **„Połącz przez USB (115200)”**.
3. W karcie **„Sterowanie ATS-Mini V4, bateria i opcjonalny patch SSB (NVS)”** kliknij **„Wgraj lokalny patch SSB (.h / .bin)”** i wskaż swój plik na dysku.
4. Przeglądarka sprawdzi integralność (wielokrotność 8 bajtów, komendy `0x15`/`0x16`, suma `CRC-32`) i prześle go bezpośrednio przez USB-Serial (`PATCH BEGIN / DATA / END`) do partycji `nvs` (`ssb_patch`) w ESP32-S3.
5. Po zapisaniu przełącz tryb na **`e-CzasPL`** (`RADIO ECZAS`) — radio automatycznie załaduje Twój patch z NVS przy każdym uruchomieniu! Usunięcie patcha: przycisk **„Usuń patch z NVS”** lub komenda `PATCH CLEAR`.

---

## 7. Komendy USB-Serial (115200 baud)

Poza standardowymi komendami `STATUS` i `WIFI ON/OFF/SET`, firmware ATS-Mini V4 obsługuje:

| Komenda | Działanie |
| --- | --- |
| `ATS` | Wypisuje linię telemetrii `ATS mode=... freq=... bfo=... rssi=... snr=... vol=... spk=... vbat=... pct=... patch=... panel=... adc=... wifi_pause=...` |
| `RADIO AM` | Tryb Polskie Radio Jedynka `225 kHz AM` (działa bez patcha SSB) |
| `RADIO ECZAS` | Tryb zegara atomowego e-CzasPL `224 kHz USB` (wymaga patcha SSB w NVS) |
| `RADIO LW [kHz]` | Ręczne strojenie fal długich (`153..279 kHz`) |
| `BFO <Hz>` | Ustawienie odstrojenia BFO (`-2000..+2000 Hz`, domyślnie `+11 Hz`) |
| `VOL <0..63>` | Ustawienie głośności SI4732 |
| `SPK ON\|OFF` | Włączenie / wyłączenie wbudowanego głośnika (`IO10`) |
| `BL <10..100>` | Jasność podświetlenia LCD w procentach |
| `VIEW` | Przełączenie widoku ekranu (`Zegar ↔ Diagnostyka`) |
| `PATCH STATUS` / `PATCH CLEAR` | Sprawdzenie stanu lub usunięcie patcha SSB z NVS |

---

## 8. Rozwiązywanie problemów (checklista)

- **Wskaźnik `IO11 ADC` pokazuje `0%` w widoku diagnostycznym:**
  1. Zwiększ głośność `VOL` w radiu (np. na `45`).
  2. Sprawdź ciągłość połączenia od punktu poboru audio (gniazdo 3,5 mm `L` lub SI4732 Pin 1) przez rezystor `1 kΩ` do **Pin 19 (`IO11`)**.
  3. Jeśli używasz **Wariantu A** (gniazdo 3,5 mm), upewnij się, że masz podłączone wszystkie 3 elementy pasywne (`C1 100 nF`, `R1 10 kΩ` do `+3V3`, `R2 10 kΩ` do `GND`) i że `SPK` lub tor słuchawkowy nie jest wyciszony.
- **Ekran jest odwrócony lub ma dziwne kolory:** firmware automatycznie odczytuje identyfikator sterownika (`RDDID 0x04`) przy starcie i dobiera tablicę inicjalizacyjną dla **GC9307 (`0x009307`)**, **ST7789-HG (`0x858552`)** lub standardowego **ST7789V**. Typ wykrytego panelu widać na ekranie diagnostycznym oraz w linii `ATS ... panel=...`.
- **Dlaczego po włączeniu `WIFI ON` zatrzymuje się dekoder e-CzasPL?**
  W układzie **ESP32-S3** przetwornik **`ADC2`** (`IO11 / ADC2_CH0`) nie może sprzętowo pracować równocześnie z radiem Wi-Fi (wszystkie piny `ADC1` na ATS-Mini V4 są już zajęte przez enkoder, LCD i baterię). Dlatego po wydaniu `WIFI ON` firmware bezpiecznie wstrzymuje `ADC2` (na LCD widać `Wi-Fi ON (ADC2 wstrz.)`), a po `WIFI OFF` automatycznie wznawia próbkowanie `40 kS/s` na `IO11`.
- **Słaby odbiór 225 kHz (RSSI < 20 dBµV):** antena teleskopowa słabo odbiera fale długie — podłącz prostą antenę ferrytową na SMA (sekcja 4) i odsuń radio od zasilacza laptopa/monitora.

---

## Rozkład wyprowadzeń ATS-Mini V4 (zweryfikowany sprzętowo)

| Funkcja | GPIO ESP32-S3 | Uwagi |
| --- | --- | --- |
| **Audio ADC Mod (e-CzasPL)** | **`GPIO11`** (**Pin 19**, `ADC2_CH0`) | Wolny pad (5. od lewej na dolnej krawędzi WROOM-1) |
| **Zasilanie sekcji RF/LCD (`PIN_POWER_ON`)** | `GPIO15` | Stan `1` włącza LDO 3,3 V dla SI4732 i LCD |
| **SI4732 Reset / I2C SCL / SDA** | `GPIO16` / `GPIO17` / `GPIO18` | Adres I2C `0x11` (fallback `0x63`) |
| **Audio Mute / Wzmacniacz głośnika (`AMP_EN`)** | `GPIO3` / `GPIO10` | `GPIO3=0` odmutowanie, `GPIO10=1` włącza głośnik |
| **LCD i80 8-bit (`RST/CS/DC/WR/RD/BL`)** | `5 / 6 / 7 / 8 / 9 / 38` | `D0..D7 = GPIO 39, 40, 41, 42, 45, 46, 47, 48` |
| **Enkoder (`ENC_B / ENC_A / ENC_SW`)** | `GPIO1` / `GPIO2` / `GPIO21` | Kwadratura + przycisk aktywny stanem niskim |
| **Pomiar baterii (`VBAT_MON`)** | `GPIO4` (`ADC1_CH3`) | Bez konfliktu z `ADC2` |
| **USB-Serial / JTAG** | `GPIO19` / `GPIO20` | Natywne złącze USB-C |
