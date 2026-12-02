# ATS-Mini V4 — Przewodnik główny (1 kabelek + zegar atomowy e-CzasPL 225 kHz + Jedynka AM)

> **To jest główna, najprostsza i zalecana ścieżka uruchomienia projektu e-CzasPL 225 kHz!**
> Nie musisz zamawiać własnych płytek PCB ani lutować 59 elementów SMD. Wystarczy gotowe kieszonkowe radio **ATS-Mini V4** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + enkoder obrotowy + akumulator), **1 kliknięcie w przeglądarce** oraz **1 prosty przewód** do wolnego pinu `IO11` (`Pin 19`).

---

## Schemat podłączenia modyfikacji (HD 2400×1500)

![Schemat podłączenia modyfikacji e-CzasPL na ATS-Mini V4 (Pin 19 = IO11)](../ESP32/hardware/ats_mini/ats_mini_v4_wiring_render.png)

- **Pełny schemat KiCad 10 (0 błędów, 0 ostrzeżeń ERC):** [`ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf`](../ESP32/hardware/ats_mini/ats_mini_eczas_mod.pdf) · [`ats_mini_eczas_mod.svg`](../ESP32/hardware/ats_mini/ats_mini_eczas_mod.svg)
- **Web Flasher 1 kliknięciem (ATS-Mini V4 wybrana domyślnie):** **<https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>**
- **🖥️ Symulator ekranu LCD + enkodera (wypróbuj menu i zakładkę e-CzasPL w przeglądarce):** <https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/simulator.html>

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
1. Otwórz: **<https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/>**
2. Upewnij się, że w kroku 1 wybrana jest karta **ATS-Mini V4 (ESP32-S3 + SI4732)** *(jest zaznaczona domyślnie!)*.
3. Podłącz **ATS-Mini V4** kablem USB-C (z transmisją danych) i włącz zasilanie radia.
4. Kliknij **„Wgraj firmware (1 klik)”** i wybierz port `USB JTAG/serial debug unit`.
5. Po ~20 sekundach na ekranie LCD radia uruchomi się interfejs **e-CzasPL / Jedynka 225 kHz**, a komputer wykryje nowe urządzenie **„e-CzasPL 225kHz Monitor”** (`303A:4001`, tryb USB `Monitor` — domyślny po świeżym wgraniu).

> **Ponowne wgrywanie (firmware `v2.2.0+` już na radiu):** aplikacja korzysta z USB-OTG (TinyUSB), więc przed kolejnym wgraniem wejdź w bootloader ROM: w `MENU PROJEKTU` wybierz **`Tryb wgrywania (BOOT)`**, albo w Web Monitorze kliknij **⚙️ Tryb BOOT** (komenda `BOOTLOADER`), albo „dotknij” port prędkością **1200 baud**. Radio pokaże `TRYB BOOTLOADER...` i zgłosi się jako `USB JTAG/serial debug unit` (`303A:1001`) — wybierz ten port w Web Flasherze. W trybie `Monitor` Web Flasher sam wyzwala bootloader sekwencją DTR/RTS, ale port zmienia się po drodze, więc kliknij „Wgraj” drugi raz i wybierz nowy port.

### Metoda z terminala (Windows / Linux / macOS — domyślnie wgrywa ATS-Mini V4)
- **Windows (PowerShell):**
  ```powershell
  .\tools\flash.ps1
  ```
- **Linux / macOS (Bash):**
  ```bash
  ./tools/flash.sh
  ```

> **Wskazówka (tryb bootloadera):** gdyby port USB nie chciał rozpocząć wgrywania, przytrzymaj wciśnięty przycisk `BOOT` / `GPIO0` podczas włączania zasilania lub podłączania kabla USB-C. Wciśnięte pokrętło enkodera przy włączaniu przywraca tryb USB `Monitor` (gdy np. został wybrany `Radio (Audio)` bez portu COM).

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
- **Przed lutowaniem Wariantu B zmierz multimetrem napięcie DC na Pin 1 (`LOUT`) względem masy** przy włączonym radiu — powinno wynosić ~`1,2–1,6 V DC`. Jeśli w danej rewizji płytki na wybranym padzie napięcie DC wynosi `0 V` (punkt jest już za kondensatorem sprzęgającym), zastosuj **Wariant A** z dzielnikiem `R1/R2`.

> ⚠️ **KRYTYCZNE OSTRZEŻENIE DOTYCZĄCE PINÓW SI4732-A10 (SOIC-16):**
> - **Pin 1** = **`LOUT`** (lewy kanał audio — prawidłowy punkt dla Wariantu B).
> - **Pin 16** = **`ROUT`** (prawy kanał audio, po przeciwnej stronie kropki Pin 1).
> - **Pin 2** = **`GPO3 / DCLK` (wyprowadzenie rezonatora kwarcowego 32,768 kHz!)** — **NIE WOLNO łączyć ani przypadkowo zewrzeć Pin 1 (`LOUT`) z Pin 2 (`GPO3/DCLK`), ponieważ zatrzyma to generator kwarcowy 32,768 kHz i całkowicie unieruchomi układ SI4732!**
> - **Pin 13** = wejście zegara referencyjnego **`RCLK` (32,768 kHz)** — **NIE lutuj tam przewodu audio!**

---

## 4. Krok 3 — Prosta antena ferrytowa 225 kHz na złącze SMA

Dołączona do radia teleskopowa antena VHF/FM ma słabą skuteczność na falach długich 225 kHz (długość fali to aż 1333 m!). Najlepszy odbiór w mieszkaniu daje prosta **antena ferrytowa 225 kHz na wtyku SMA Male**:

- **Rdzeń:** pręt ferrytowy do fal długich/średnich (np. `Ø 10 × 140 mm` lub gotowa cewka ferrytowa LW ze starego radia / modułu DCF77).
- **Uzwojenie:** ok. **100 zwojów** drutu nawojowego `0,2–0,3 mm` (indukcyjność `L_ANT ≈ 330–500 µH`) — lub gotowa cewka `~470 µH` / `1,5 mH`.
- **Kondensator rezonansowy `C_TUNE` (równolegle z cewką, dielektryk C0G/NP0 lub foliowy MKP):**
  - dla `L ≈ 330 µH` → `C_TUNE ≈ 1,3–1,5 nF`,
  - dla `L ≈ 470 µH` → `C_TUNE ≈ 820 pF – 1,0 nF`,
  - dla `L ≈ 1,5 mH` (np. cewka DCF77 bez fabrycznego kondensatora 77,5 kHz) → `C_TUNE ≈ 270–330 pF`.
  - *Wskazówka strojenia z `ANTCAP`:* nastrój własny rezonans samego obwodu LC **nieco powyżej 225 kHz (ok. 235–250 kHz)**, aby wbudowany w `SI4732` automatyczny kondensator dostrojczy **`ANTCAP`** (dodający pojemność równoległą) mógł czysto dociągnąć rezonans dokładnie do `225,0 kHz`!
- Podłącz końcówki obwodu równoległego do wtyku **SMA Male** i wkręć w gniazdo antenowe ATS-Mini V4.
- **Ustawienie:** połóż pręt ferrytowy **prostopadle** (bokiem) do kierunku na **Solec Kujawski** i z dala od zasilaczy impulsowych / monitora.

---

## 4b. Ograniczenia sprzętowe ATS-Mini V4 (uczciwe podsumowanie)

Aby uniknąć niespodzianek podczas pracy z fizycznym radiem ATS-Mini V4:

1. **Współdzielenie `ADC2 (IO11)` z radiem Wi-Fi:** w `ESP32-S3` wszystkie piny `ADC1` na płytce ATS-Mini V4 są już zajęte (enkoder, LCD, pomiar baterii `IO4`), więc modyfikacja audio korzysta z `IO11 (ADC2_CH0)` próbkowanego sprzętowym timerem **RTC oneshot ISR @ 8 kS/s** (co omija brak obsługi DMA dla ADC2 w ESP-IDF 5.5 oraz erratę `ADC-183`). Po włączeniu **Wi-Fi** dekoder `ADC2` jest automatycznie wstrzymywany (a po `WIFI OFF` wznawiany z pełnym resetem bazy czasu i demodulatora). Podczas pracy Wi-Fi serwer **NTP** działa na podtrzymaniu kwarcowym z uczciwą dyspersją RFC 5905 (`5 ms + 20 ppm × wiek`), a po 1 godzinie bez świeżej ramki przechodzi w `Stratum 16 / LI=3` — dlatego firmware **co godzinę automatycznie otwiera 3-minutowe okno nasłuchu czasu `xx:57:00 – xx:00:00`** (patrz punkt **4c** poniżej), dzięki któremu NTP Stratum 1 pozostaje stale zsynchronizowany. Strumień `/radio.wav` zwraca na ATS-Mini V4 uczciwy status **HTTP 503** (słuchaj radia przez głośnik/słuchawki SI4732 albo przez USB Audio przy wyłączonym Wi-Fi).
2. **Brak wyprowadzeń 1PPS / NMEA UART1:** kieszonkowa obudowa ATS-Mini V4 nie ma wolnych pinów na sprzętowe wyjście `1PPS` i `UART1 NMEA` (te funkcje są dostępne na autorskiej płytce **XIAO ESP32-S3**).
3. **Wyciszony głośnik i stały poziom `RX_VOLUME` w trybie e-CzasPL:** w trybie **`e-CzasPL 225` (SSB)** firmware automatycznie utrzymuje stały, skalibrowany poziom wyjściowy SI4732 **`RX_VOLUME = 58/63`** (dzięki czemu ściszanie radia nie głodzi wejścia `IO11` ADC!) oraz domyślnie **wyłącza wbudowany głośnik (`AMP_EN = IO10 = 0`)**, aby uniknąć zakłóceń zasilania i RF podczas dekodowania fazy. W każdej chwili możesz ponownie włączyć głośnik w menu (`Głośnik wewnętrzny`) lub komendą `SPK ON`.
4. **Ciche podświetlenie LCD (`31,25 kHz`):** częstotliwość PWM podświetlenia LCD została ustawiona na **`31,25 kHz`** (najbliższe harmoniczne to `218,75 kHz` i `250,00 kHz` — ponad `6 kHz` od nośnej `225,000 kHz`), eliminując zakłócenia współkanałowe od przetwornicy/PWM.
5. **Filtr szumów `DNR` działa w torze cyfrowym (USB/PCM):** włączenie opcji **`Filtr szumów USB` / `Odszumianie (USB/PCM)`** filtruje impulsowe trzaski w strumieniu cyfrowym `USB Audio (AUD)` (nie zmienia analogowego toru głośnika wewnętrznego SI4732).

## 4c. Automatyczne 3-minutowe okno nasłuchu czasu przed pełną godziną (`xx:57:00 – xx:00:00`)

Gdy na ATS-Mini V4 zaznaczysz **`[✓] Serwer HTTP + Wi-Fi`**, możesz zostawić Wi-Fi, panel WWW i serwer NTP włączone na stałe — odbiornik sam dba o świeży czas atomowy:

1. **Co godzinę o `xx:57:00`** (3 minuty przed pełną godziną) firmware automatycznie **wstrzymuje Wi-Fi oraz serwer HTTP/NTP** i wznawia próbkowanie **`ADC2 (IO11)`**, aby nasłuchiwać świeżej ramki **e-CzasPL 225 kHz** (to ten sam bezpieczny mechanizm pauzy/wznowienia z resetem bazy czasu i demodulatora co przy ręcznym `WIFI OFF`).
2. Na ekranie LCD widać wtedy pigułkę **`NASŁUCH`** (błękitna z bursztynową ramką) i odliczanie do powrotu Wi-Fi:
   - `ZEGAR ATOMOWY`: linia sieci **`NASŁUCH CZASU 225 kHz (Wi-Fi za 2:45)`**, a w górnym pasku **`za 2:45`**,
   - `PR JEDYNKA 225 kHz`: kafelek **`NASŁUCH CZASU`** / **`Wi-Fi za 2:45`**,
   - `STROJENIE ANTENY`: wejście `IO11` jest aktywne — status **`NASŁUCH CZASU 55%`** (zamiast `WSTRZ. (Wi-Fi)`),
   - `ZAKŁADKA e-CzasPL`: **`NASŁUCH CZASU (Wi-Fi za 2:45)`**, a checkbox **`[✓] Serwer HTTP + Wi-Fi`** pozostaje zaznaczony (stan `NASŁUCH`).
3. **Wi-Fi + HTTP/NTP wracają automatycznie**, gdy tylko zostanie zdekodowana **nowa zweryfikowana ramka (CRC OK)** — np. już o `14:58:20` (w tej samej godzinie okno nie otworzy się ponownie) — albo najpóźniej o **`xx:00:00`**. Wi-Fi nigdy nie jest wyłączone dłużej niż **3 minuty**, nawet bez sygnału radiowego.
4. Gdy Wi-Fi pracuje normalnie, linia sieci na ekranach `ZEGAR ATOMOWY` i `ZAKŁADKA e-CzasPL` pokazuje przypomnienie **`Synchr. :57`** (wyświetlane tylko wtedy, gdy mieści się bez nachodzenia na adres IP).
5. Jeśli włączysz Wi-Fi w trakcie slotu (np. o `14:58:10`), a ostatnia ramka jest świeża (`< 180 s`), Wi-Fi zostaje włączone od razu, a nasłuch nastąpi o `15:57:00`. Bez świeżej ramki okno startuje natychmiast i trwa do `15:00:00`.
6. **Bez znanego czasu** (jeszcze żadnej ramki) 3-minutowe okno otwiera się po każdych **57 minutach** ciągłej pracy Wi-Fi, więc odbiornik nigdy nie zostaje trwale niezsynchronizowany.
7. Ręczne wyłączenie Wi-Fi (`[ ]` lub `WIFI OFF`) w trakcie okna anuluje je — Wi-Fi zostaje wyłączone, a `ADC2` pracuje dalej. `WIFI ON` / `WIFI SET` w trakcie okna kończą je i od razu uruchamiają Wi-Fi.
8. Stan okna widać też w linii telemetrii (`ATS ... sync_win=1 sync_rem=165`), w logu USB (`INF SYNC window start/end`) oraz w `/api/status` (`"auto_sync":true,"sync_window_min":57,"sync_window_dur_s":180`).

Wi-Fi nadal jest **domyślnie WYŁĄCZONE przy każdym starcie** — okno nasłuchu działa wyłącznie wtedy, gdy sam włączysz serwer.

## 4d. Nazwa urządzenia w sieci (`eczas-ats-mini-serwer`)

- ATS-Mini V4 przedstawia się w sieci jako **`eczas-ats-mini-serwer`**: firmware wywołuje `esp_netif_set_hostname()` na interfejsie STA/AP zaraz po jego utworzeniu (przed startem klienta DHCP), więc router widzi tę nazwę w opcji DHCP 12 (lista klientów, często też `eczas-ats-mini-serwer.lan`).
- Bez zapisanej sieci (`WIFI SET`) radio uruchamia własny punkt dostępowy o tej samej nazwie: **`AP: eczas-ats-mini-serwer  192.168.4.1`** (widoczne na LCD).
- Nazwa jest widoczna w tytule i nagłówku panelu WWW (`/`), w `/api/status` (`"hostname":"eczas-ats-mini-serwer"`) oraz w linii `NET ... host=eczas-ats-mini-serwer ssid=...`.
- Zaawansowani mogą zmienić nazwę w `menuconfig` (`CONFIG_ECZAS_HOSTNAME`, `CONFIG_ECZAS_WIFI_AP_SSID`); płytka XIAO domyślnie używa `eczas-225khz-serwer` (SoftAP `eCzas-225kHz`).

---

## 5. Polski interfejs ekranu LCD (4 ekrany + zakładka `e-CzasPL` z checkboxami) i enkoder obrotowy

Firmware ma wbudowany **100% polski interfejs z pełnymi polskimi znakami diakrytycznymi** (`ĄĆĘŁŃÓŚŹŻąćęłńóśźż`) zapisanymi we Flash (`.rodata`), zaprojektowany specjalnie dla **Zegara Atomowego e-CzasPL 225 kHz** i **Polskiego Radia Jedynka**:

### Cztery główne ekrany + zakładka `e-CzasPL`
1. **Ekran 1 — `ZEGAR ATOMOWY` (domyślny ekran główny):**
   - Pasek górny: tryb (`e-CzasPL 225` / `Jedynka AM` / `Fale Długie`), pigułka synchronizacji (`SYNCHR.` / `ODBIÓR` / `SZUKAM` / `Wi-Fi WŁ` / `NASŁUCH`), znacznik `Wi-Fi` (w oknie nasłuchu odliczanie `za 2:45`) i graficzna ikona baterii z procentami.
   - Centrum: wielki zegar `HH:MM:SS`, polski dzień tygodnia i data (`Poniedziałek 01.12.2026 CET/CEST`) oraz płynny pasek 60 sekund.
   - Pasek sygnału i sieci: na żywo `CNR (dB)` + `SI4732 RSSI / SNR` oraz linia sieci (`Serwer HTTP/Wi-Fi: WYŁ (Menu → włącz)` albo po włączeniu `HTTP/NTP: 192.168.x.x` + `Synchr. :57` / `AP: eczas-ats-mini-serwer  192.168.4.1`, a w oknie nasłuchu `NASŁUCH CZASU 225 kHz (Wi-Fi za 2:45)`).
   - Stopka: szybki podgląd `Głośn.` i `BFO` oraz podpowiedź `Klik: Menu | Długi: Ekran`.
2. **Ekran 2 — `PR JEDYNKA 225 kHz` (Polskie Radio Jedynka AM i streaming):**
   - Duży odczyt stacji (`PR JEDYNKA  225 kHz AM` lub bieżąca częstotliwość LW), szeroki graficzny S-meter (`RSSI dBµV` + `SNR dB`) oraz 4 kafelki stanu (`Głośnik` + `Głośność`, `Odszumianie DNR`, `Tryb USB` — np. `Radio (Audio)`, `Serwer WWW/Radio` z adresem `http://<ip>/radio.wav`).
3. **Ekran 3 — `STROJENIE ANTENY` (ustawianie pręta ferrytowego i test lutu `IO11`):**
   - Szerokie kolorowe paski `Jakość e-CzasPL (CNR)`, `Wejście ADC (IO11)` z natychmiastowym statusem (`SYGNAŁ OK` / `SŁABY` / `BRAK IO11` / `WSTRZ. (Wi-Fi)` / `NASŁUCH CZASU` w oknie `xx:57`), `SI4732 RSSI / SNR`, `BFO` oraz status patcha SSB (`WGRANY` / `BRAK`).
4. **Ekran 4 — `MENU PROJEKTU` + dedykowana `ZAKŁADKA e-CzasPL` (przełączniki checkbox `[✓]` / `[ ]`):**
   - Pozycja nr 1 w menu to **`Zakładka e-CzasPL →`** — otwiera dedykowany panel projektu łączący:
     - **Kompaktowy podgląd na żywo e-CzasPL** (czas/synchronizacja, `CNR dB`, poziom `IO11 ADC %` oraz adres `HTTP / AP`),
     - **Graficzne checkboxy `[✓]` / `[ ]` przełączane 1 kliknięciem enkodera** (wszystkie opcje sieciowe i DSP są **domyślnie WYŁĄCZONE `[ ]`** przy starcie!):
       - `[ ]` **`Serwer HTTP + Wi-Fi`** — jednym kliknięciem włącza/wyłącza Wi-Fi + panel WWW (`/`) + serwer czasu NTP (`UDP:123`), bezpiecznie wstrzymując i wznawiając `ADC2`; przy włączonym serwerze co godzinę o `xx:57` automatycznie nasłuchuje czasu (do 3 min, stan `NASŁUCH`)!
       - `[ ]` **`Odszumianie (USB/PCM)`** — włącza/wyłącza filtr redukcji szumów impulsowych w strumieniu cyfrowym USB/PCM,
       - `•` **`Tryb USB`** — klik rozpoczyna wybór (pomarańczowa ramka), obrót wybiera `Monitor` / `Czas (NMEA)` / `Radio (Audio)` / `Radio+Czas`, drugi klik zapisuje tryb w NVS i restartuje USB (ekran `ZMIANA TRYBU USB` z nowym PID); długie przytrzymanie anuluje,
       - `[✓]` **`Głośnik wewnętrzny`** — włącza/wyłącza wzmacniacz `AMP_EN (IO10)` *(w trybie `e-CzasPL` domyślnie WYŁ dla najniższych zakłóceń RF)*,
     - Szybkie skróty: **`Widok Zegara Atomowego`**, **`Strojenie Anteny 225 kHz`** i **`← Powrót do Menu`**.
   - Pozostałe pozycje w **`MENU PROJEKTU`**: `Tryb pracy` (`e-CzasPL 225` / `Jedynka AM` / `Fale Długie`), te same checkboxy (`Serwer HTTP + Wi-Fi`, `Filtr szumów USB`, `Głośnik wewnętrzny`), selektor **`Tryb USB`** (jak wyżej), parametry liczbowe (`Głośność 0..63`, `Strojenie BFO -200..+200 Hz` krok `5 Hz`, `Częstotliwość LW 153..279 kHz`, `Jasność ekranu 10..100%`), **`Obrót ekranu`** (`0°` / `180°`), **`Enkoder`** (`Pełny` / `Półkrok` dla różnych rewizji enkoderów ATS-Mini), **`Tryb wgrywania (BOOT)`** (jedno kliknięcie → ekran `TRYB BOOTLOADER...` i bootloader ROM USB `303A:1001`; wyjście: wyłącz i włącz zasilanie) oraz `Powrót`.
   - **Automatyczny zapis ustawień w NVS (`ats_cfg` v2):** zmiany trybu, częstotliwości LW, BFO, głośności, głośnika, jasności, obrotu ekranu i trybu enkodera są automatycznie zapisywane w pamięci flash po **3 sekundach** od ostatniej zmiany (z ochroną flasha przed zużyciem i kontrolą CRC-32). Opcjonalne przełączniki **`Serwer HTTP + Wi-Fi`**, **`Filtr szumów USB (DNR)`** oraz strumień Web Serial `AUD` celowo **NIE** są zapamiętywane — przy każdym uruchomieniu radia startują bezpiecznie jako **WYŁ** (`[ ]`). **`Tryb USB`** jest zapisywany osobno (`eczas_usb/usb_mode`), bo wybiera klasę urządzenia USB widoczną dla komputera.

### Sterowanie enkoderem obrotowym (`IO1 / IO2 / IO21` — sprzętowe przerwania GPIO)

| Gdzie jesteś | Obrót pokrętłem | Krótkie kliknięcie (`< 650 ms`) | Długie przytrzymanie (`>= 650 ms`) |
| --- | --- | --- | --- |
| **Ekrany 1–2** (`Zegar`, `PR Jedynka`) | Szybka regulacja **Głośności** (`0..63`) | Otwiera **`MENU PROJEKTU`** | Przełącza ekran (`Zegar → Jedynka → Antena → Zegar`) |
| **Ekran 3** (`Strojenie Anteny`) | Szybkie **BFO `±5 Hz` (zakres `±100 Hz`)** *(lub `LW ±1 kHz` w trybie LW)* | Otwiera **`MENU PROJEKTU`** | Przełącza ekran (`Antena → Zegar`) |
| **`MENU PROJEKTU`** | Przewija listę *(lub zmienia wartość / `Tryb USB` w trybie edycji)* | Otwiera **`Zakładkę e-CzasPL`**, przełącza checkbox `[✓]`/`[ ]`, wchodzi w edycję liczby lub `Tryb USB` (drugi klik zapisuje), uruchamia `Tryb wgrywania (BOOT)` | Natychmiast wraca na poprzedni ekran (anuluje edycję) |
| **`ZAKŁADKA e-CzasPL`** | Przewija checkboxy i skróty widoków *(lub wybiera `Tryb USB` w trakcie edycji)* | Natychmiast zaznacza/odznacza checkbox `[✓]`/`[ ]`, edytuje/zapisuje `Tryb USB` lub przechodzi do widoku | Wraca do **`MENU PROJEKTU`** |

---

## 6. Opcjonalny patch SSB SI4732 (dla trybu e-CzasPL 224 kHz USB)

> **Ważna uwaga prawna (czyste repozytorium Open Source):**
> Układ `SI4732-A10` odbiera **Polskie Radio Jedynka 225 kHz AM** natywnie (bez żadnego patcha). Natomiast tryb **SSB (`224 kHz USB`)** wymagany do przeniesienia modulacji fazowej e-CzasPL na częstotliwość pośrednią `988,7 Hz` wymaga wgrania binarnego patcha SSB firmy Silicon Labs / Skyworks.
> **To repozytorium celowo NIE zawiera żadnych zastrzeżonych plików binarnych patcha SSB.**

Patch wgrywasz z **własnego lokalnego pliku**, w 100% po stronie przeglądarki, w **3 krokach**:

1. **Zdobądź nieskompresowany plik** — oczekiwane nazwy: **`patch_init.h`** lub **`patch_full.h`** (nagłówek C z tablicą `ssb_patch_content[]`, zwykle **~8,7 KB** lub **~15,9 KB** danych) albo surowy, nieskompresowany `.bin` (bloki po 8 bajtów zaczynające się od `0x15` / `0x16`). **NIE** używaj `patch_ssb_compressed.h` (wersja skompresowana — firmware jej nie rozpakowuje). Jeśli masz już pobrane źródła SI4735 / ATS-Mini, plik zwykle znajdziesz w ich lokalnym folderze `patch/` lub `src/`. Projekty open source, w których można je odszukać: **[PU2CLR SI4735](https://github.com/pu2clr/SI4735)** (na GitHubie naciśnij `t`, wpisz `patch_init.h` i pobierz plik przyciskiem **Raw** — zapisanie samej strony HTML nie zadziała) oraz **[esp32-si4732/ats-mini](https://github.com/esp32-si4732/ats-mini)**. To repozytorium nie zawiera ani nie pobiera żadnych plików patcha.
2. **Połącz ATS-Mini V4 i upuść plik** — w zakładce **[📡 Monitor USB](https://cino893.github.io/TimeReceiver225kHz-ATS-Mini/#monitor)** kliknij **„Połącz przez USB”** (radio w domyślnym trybie USB **`Monitor`**), a w podzakładce **„📻 ATS-Mini & Patch SSB”** przeciągnij plik na pole **„Przeciągnij tutaj patch_init.h / patch_full.h / .bin”** (albo kliknij je, by wybrać plik). Przeglądarka sprawdza plik i podpowiada po polsku typowe pomyłki: zapisana strona HTML z GitHuba („kliknij Raw”), wersja skompresowana / zły plik, pusty lub za duży plik. Poprawny patch (wielokrotność 8 bajtów, komendy `0x15`/`0x16`, `CRC-32`) trafia przez USB (`PATCH BEGIN / DATA / END`) do partycji `nvs` (`ssb_patch`).
3. **Gotowe — Plug & Play `Czas (NMEA)`** — po poprawnej weryfikacji firmware odpowiada `PATCH ok saved_and_active`, ustawia tryb `e-CzasPL 225` (zapis w NVS) i — **jeśli radio było w trybie USB `Monitor`** — wysyła `USB MODE TIME (auto after patch; rebooting)`, po ok. 0,4 s restartuje USB i zgłasza się jako **„e-CzasPL 225kHz Czas NMEA”** (`303A:4002`). Web Monitor pokazuje zielony komunikat; Web Serial nie jest już potrzebny. Gdy radio było w innym trybie USB albo weryfikacja się nie powiodła, tryb USB się nie zmienia. Tryb możesz w każdej chwili przełączyć z powrotem (`Monitor`, `Radio`, `Radio+Czas`) w menu LCD (`Tryb USB`) lub komendą `USB MODE ...`.

Usunięcie patcha: przycisk **„Usuń patch z NVS”** lub komenda `PATCH CLEAR` (w trybie `Monitor`).

---

## 6b. Tryby USB Plug & Play (TinyUSB, Linux + Windows bez sterowników)

| Tryb na LCD | Komenda | VID:PID / nazwa urządzenia | Co widzi komputer |
| --- | --- | --- | --- |
| **`Monitor`** (domyślny) | `USB MODE MONITOR` | `303A:4001` „e-CzasPL 225kHz Monitor” | Port CDC-ACM: CLI, telemetria (`ATS`, `STS`, `FRM`, `NET`, `CFG`), patch SSB, Web Serial `AUD` — 100% zgodny z Web Monitorem |
| **`Czas (NMEA)`** | `USB MODE TIME` | `303A:4002` „e-CzasPL 225kHz Czas NMEA” | Port CDC-ACM z czystym NMEA 0183: `$GPZDA` (tylko przy ważnej synchronizacji) + `$GPRMC` co 1 s, wysyłane na krawędzi sekundy; bez `ESP_LOG`/`STS`/`FRM`/`ATS` |
| **`Radio (Audio)`** | `USB MODE RADIO` | `303A:4003` „e-CzasPL 225kHz Radio” | Mikrofon USB Audio Class 1.0: 16 kHz, 16 bit, mono (32 B/ms, `wMaxPacketSize` 34 B); **brak portu COM** |
| **`Radio+Czas`** | `USB MODE RADIO_TIME` | `303A:4004` „e-CzasPL 225kHz Radio+Czas” | Urządzenie złożone z IAD: UAC1 (interfejsy 0+1) + CDC NMEA (2+3) jednym kablem |

- **Audio:** w `Jedynka AM` / `LW` do UAC1 trafia czyste AM z `IO11` (z opcjonalnym DNR); w `e-CzasPL 225` (224 kHz USB) dodatkowo filtr **notch 988,7 Hz** (Q = 4) usuwa gwizd nośnej e-CzasPL, żeby dało się słuchać Jedynki — demodulator fazy zawsze dostaje surowe, niefiltrowane próbki. Upsampler ×2 (interpolacja liniowa) zamienia 8 kS/s na 16 kS/s; między DSP a przerwaniem USB pracuje bezalokacyjny bufor lock-free (2048 próbek).
- **Komendy w trybach NMEA:** port `Czas` / `Radio+Czas` nadal przyjmuje `USB MODE MONITOR`, `USB STATUS`, `BOOTLOADER`, `STATUS` i inne — odpowiada wyłącznie na jawne komendy (linie bez `$`), więc `gpsd` / `chrony` / NMEATime2 nie widzą żadnego szumu.
- **Linux:** `gpsd -n /dev/ttyACM0` + `refclock SHM 0 refid ECZ` w `chrony.conf`; zalecana reguła udev `ENV{ID_MM_DEVICE_IGNORE}="1"` dla `303a:4001|4002|4004`, żeby ModemManager nie sondował portu (gotowy fragment w [`README.md`](../README.md#-tryby-usb-plug--play-linux--windows)).
- **Windows:** `Czas (NMEA)` → `COMx` (`usbser.sys`) dla Meinberg NTP (`server 127.127.20.x mode 0`) lub NMEATime2; `Radio` → *Ustawienia dźwięku → Wejście → e-CzasPL 225kHz Radio → Właściwości → Nasłuchuj → „Nasłuchuj tego urządzenia”*.
- **Powrót do wgrywania:** `Tryb wgrywania (BOOT)` w `MENU PROJEKTU` (działa w każdym trybie, także `Radio` bez portu COM), komenda `BOOTLOADER`, „dotknięcie” portu prędkością 1200 baud (otwórz i zamknij — np. `stty -F /dev/ttyACM0 1200`), w trybie `Monitor` także sekwencja resetu esptool (DTR/RTS) z Web Flashera, a w ostateczności przycisk `BOOT` przy włączaniu zasilania. Przytrzymane pokrętło przy włączaniu zawsze przywraca `Monitor`.
- **Uwaga sprzętowa (uczciwie):** enumeracja UAC1, urządzenia złożonego i przełączanie PHY USB nie były jeszcze testowane na fizycznym ATS-Mini V4 ani na prawdziwych komputerach z Windows / Linux — sprawdzone są wyłącznie testy hosta, kompilacja CI i symulator.

---

## 7. Komendy USB-Serial (port CDC-ACM; prędkość dowolna, np. 115200)

Poza standardowymi komendami `STATUS` i `WIFI ON/OFF/SET`, firmware ATS-Mini V4 obsługuje:

| Komenda | Działanie |
| --- | --- |
| `ATS` | Wypisuje linię telemetrii `ATS mode=... freq=... bfo=... rssi=... snr=... vol=... spk=... bl=... rot=0\|180 vbat=... pct=... patch=... panel=... adc=... wifi_pause=... sync_win=0\|1 sync_rem=<s>` |
| `RADIO AM` | Tryb Polskie Radio Jedynka `225 kHz AM` (działa bez patcha SSB) |
| `RADIO ECZAS` | Tryb zegara atomowego e-CzasPL `224 kHz USB` (wymaga patcha SSB w NVS) |
| `RADIO LW [kHz]` | Ręczne strojenie fal długich (`153..279 kHz`) |
| `BFO <Hz>` | Ustawienie odstrojenia BFO (`-16000..+16000 Hz`, domyślnie **`-11 Hz`** → `989 Hz ≈ 988,70 Hz`) |
| `VOL <0..63>` | Ustawienie głośności SI4732 |
| `SPK ON\|OFF` | Włączenie / wyłączenie wbudowanego głośnika (`IO10`) |
| `BL <10..100>` | Jasność podświetlenia LCD w procentach |
| `ROT 0\|180` | Obrót ekranu LCD na żywo (`0°` lub `180°`, zapisywany automatycznie w NVS) |
| `CFG RESET` | Kasuje zapisane ustawienia z NVS (`ats_cfg`) i przywraca domyślne wartości |
| `VIEW [CLOCK\|RADIO\|ANT\|ECZAS\|MENU]` | Przełączenie ekranu LCD (`Zegar Atomowy`, `PR Jedynka`, `Strojenie Anteny`, `Zakładka e-CzasPL`, `Menu Projektu`) |
| `PATCH STATUS` / `PATCH CLEAR` | Sprawdzenie stanu lub usunięcie patcha SSB z NVS |
| `USB MODE MONITOR\|TIME\|RADIO\|RADIO_TIME` | Zmiana trybu USB Plug & Play (zapis w NVS + restart USB z nowym PID) |
| `USB STATUS` | `USB mode=... pid=0x400x vid=0x303A profile=... cdc=0\|1 uac=0\|1 product="..."` |
| `BOOTLOADER` | Restart do bootloadera ROM USB (`303A:1001`) — wgrywanie w Web Flasherze |

---

## 8. Rozwiązywanie problemów (checklista)

- **Wskaźnik `IO11 ADC` pokazuje `0%` w widoku diagnostycznym:**
  1. Zwiększ głośność `VOL` w radiu (np. na `45`).
  2. Sprawdź ciągłość połączenia od punktu poboru audio (gniazdo 3,5 mm `L` lub SI4732 Pin 1) przez rezystor `1 kΩ` do **Pin 19 (`IO11`)**.
  3. Jeśli używasz **Wariantu A** (gniazdo 3,5 mm), upewnij się, że masz podłączone wszystkie 3 elementy pasywne (`C1 100 nF`, `R1 10 kΩ` do `+3V3`, `R2 10 kΩ` do `GND`) i że `SPK` lub tor słuchawkowy nie jest wyciszony.
- **Ekran jest odwrócony lub ma dziwne kolory:** firmware automatycznie odczytuje identyfikator sterownika (`RDDID 0x04`) przy starcie i dobiera tablicę inicjalizacyjną dla **GC9307 (`0x009307`)**, **ST7789-HG (`0x858552`)** lub standardowego **ST7789V**. Typ wykrytego panelu widać na ekranie diagnostycznym oraz w linii `ATS ... panel=...`.
- **Dlaczego po włączeniu `WIFI ON` zatrzymuje się dekoder e-CzasPL?**
  W układzie **ESP32-S3** przetwornik **`ADC2`** (`IO11 / ADC2_CH0`) nie może sprzętowo pracować równocześnie z radiem Wi-Fi (wszystkie piny `ADC1` na ATS-Mini V4 są już zajęte przez enkoder, LCD i baterię). Dlatego po wydaniu `WIFI ON` firmware bezpiecznie wstrzymuje `ADC2` (na LCD widać `Wi-Fi WŁ`), a po `WIFI OFF` automatycznie wznawia próbkowanie **`8 kS/s` (RTC oneshot ISR)** na `IO11` wraz z czystym resetem bazy czasu i demodulatora. Nie musisz jednak wyłączać Wi-Fi, aby zegar był aktualny: co godzinę o **`xx:57:00`** odbiornik sam na maks. 3 minuty wstrzymuje Wi-Fi i nasłuchuje ramki e-CzasPL (`NASŁUCH CZASU`), po czym wznawia serwer HTTP/NTP.
- **Router pokazuje nieznane urządzenie `espressif`:** od wersji `v2.1.2` ATS-Mini V4 zgłasza się w DHCP jako **`eczas-ats-mini-serwer`** (a własny punkt dostępowy ma tę samą nazwę). Jeśli nadal widzisz starą nazwę, wgraj najnowszy firmware i ponownie włącz Wi-Fi.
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
