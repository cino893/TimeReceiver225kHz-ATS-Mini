# Odbiornik czasu e-CzasPL i Polskiego Radia Jedynka (225 kHz) — dokumentacja sprzętu

Projekt udostępnia **dwie w pełni zweryfikowane ścieżki sprzętowe (KiCad 10, 0/0 ERC)**:

---

## ⭐ Ścieżka główna (polecana dla początkujących): Modyfikacja 1-przewodowa **ATS-Mini V4** (`ats_mini/`)

> **Zaczynasz od zera i nie chcesz zamawiać płytek PCB w JLCPCB?**
> Gotowe kieszonkowe radio **ATS-Mini V4** (`ESP32-S3-WROOM-1` + `SI4732-A10` + ekran LCD `320×170` + akumulator) wymaga **tylko 1 przewodu** (do wolnego **Pin 19 = `IO11` / `ADC2_CH0`** — 5. pad od lewej na dolnej krawędzi modułu ESP32-S3-WROOM-1), aby podać sygnał audio do dekodera zegara atomowego **e-CzasPL 225 kHz**!
>
> 👉 **Pełny przewodnik krok po kroku:** [`doc/ATS_MINI.md`](../../doc/ATS_MINI.md)

![Schemat podłączenia modyfikacji e-CzasPL na ATS-Mini V4 (Pin 19 = IO11)](ats_mini/ats_mini_v4_wiring_render.png)

| Plik w `ESP32/hardware/ats_mini/` | Zawartość |
| --- | --- |
| [`ats_mini/ats_mini_v4_wiring_render.png`](ats_mini/ats_mini_v4_wiring_render.png) · [`.svg`](ats_mini/ats_mini_v4_wiring_render.svg) | **Wizualny render lutowania HD (`2400×1500 px`)** — dokładny układ padów ESP32-S3-WROOM-1 (`Pin 19 = IO11`), `SI4732-A10` (`Pin 1 = LOUT`), gniazda 3,5 mm oraz oba warianty połączenia. |
| [`ats_mini/ats_mini_eczas_mod.pdf`](ats_mini/ats_mini_eczas_mod.pdf) · [`.svg`](ats_mini/ats_mini_eczas_mod.svg) · [`.kicad_sch`](ats_mini/ats_mini_eczas_mod.kicad_sch) | **Schemat KiCad 10 (`0 błędów, 0 ostrzeżeń ERC`)**: Wariant A (gniazdo 3,5 mm `L` → `C1 100 nF` → dzielnik `R1/R2 10 kΩ` + `R3 1 kΩ` → `IO11`), Wariant B (`SI4732-A10 Pin 1 LOUT` → `R4 1 kΩ` → `IO11`) oraz antena ferrytowa 225 kHz na SMA. |
| [`ats_mini/gen_ats_mini_mod.py`](ats_mini/gen_ats_mini_mod.py) | Skrypt generujący schemat KiCad 10, bibliotekę symboli `ats_mini.kicad_sym` i grafikę wektorową SVG. |

> ⚠️ **Uwaga przy Wariancie B (`SI4732-A10` SOIC-16):** wyjście audio `LOUT` to **Pin 1** (tuż przy kropce Pin 1). **Pin 13** to zegar referencyjny `RCLK (32,768 kHz)` — nie podłączaj tam przewodu audio!

---

## Ścieżka 2 (DIY / stacjonarna z 1PPS i NMEA): płytki Rev 2.2 (`HEAD` + `MAIN`, KiCad 10 + JLCPCB PCBA)

Dwie niezależne 2-warstwowe płytki PCB zaprojektowane z myślą o **maksymalnej dostępności części i montażu fabrycznym JLCPCB PCBA (SMT)** oraz **jednoczesnym odbiorze zegara atomowego e-CzasPL (PM) i Polskiego Radia Program I (Jedynka, AM na 225 kHz)**:

- **`head/`** (`45 × 28 mm`, PCB 2-warstwowe): antena ferrytowa `L1` z obwodem rezonansowym 225 kHz (`C1`, `C2`, opcjonalny trymer `CT1` = **DNP**) oraz wtórnik źródłowy JFET `MMBFJ310` (`Q1`). Pod cewką `L1` (`x = 0..13,5 mm`) znajduje się pełna strefa wykluczenia miedzi (`NO GND`), aby nie tłumić dobroci pręta ferrytowego.
- **`main/`** (`94 × 56 mm`, PCB 2-warstwowe): wzmacniacz i inwerter RF `MCP6022` (`U1`), mieszacz synchroniczny `74HC4053D` (`U2`), **szerokopasmowy filtr dolnoprzepustowy 15,6 kHz MFB** (przepuszcza płasko zarówno wąskie `IF = 989 Hz`, jak i szerokie `IF = 9,95 kHz ± 4,5 kHz` dla mowy AM Jedynki) + regulacja wzmocnienia `MCP6022` (`U3` + potencjometr SMD `RV1` `TC33X`), **sprzętowe wyjście audio `J6 AUDIO_OUT`** z pinu `D2/GPIO3` przez filtr RC `R34/C31/C32`, analogowy stabilizator `+3.3VA` `XC6206P332MR` (`U4`), 4 diody statusowe LED (`D1–D4`), złącze wyjściowe `1PPS`/`NMEA` (`J5`) oraz gniazdo pod **Seeed Studio XIAO ESP32-S3** (`U5`).

Sekcja analogowa (`U1–U4`, `J2`) znajduje się po lewej stronie płytki `main`, a cyfrowa (`U5`, `D1–D4`, `J5`, `J6`) po prawej — nad wspólną płaszczyzną masy `GND` na dolnej warstwie (`B.Cu`), z odseparowanym zasilaniem analogowym przez koralik ferrytowy `FB1` i stabilizator `U4`.

Wszystkie schematy, PCB, Gerbery, pakiety JLCPCB PCBA oraz firmware (`ESP32/firmware`, `[env:seeed_xiao_esp32s3]`) są spójne dla **Rev 2.2** i modułu **Seeed Studio XIAO ESP32-S3**.

---

## Zamawianie gotowych zmontowanych płytek w JLCPCB (PCBA) — 3 pliki na płytkę

Projekt Rev 2.2 został zoptymalizowany pod zasadę **dostępność ważniejsza od egzotycznych parametrów**:
- Wszystkie elementy SMD umieszczono **wyłącznie po górnej stronie (`Top`)** — najtańszy montaż jednostronny JLCPCB Economic PCBA.
- **26 z 32 pozycji BOM to części JLCPCB Basic** (0 USD opłaty przygotowawczej), w tym **wszystkie rezystory 0805, wszystkie 4 diody LED, cały filtr IF 15,6 kHz, cały tor audio RC `R34/C31/C32`, koralik `FB1`, stabilizator `U4` (`XC6206P332MR`) oraz większość kondensatorów**.
- Wszystkie numery `LCSC Part #` i orientacje (`Rotation`) w plikach CPL zostały zweryfikowane względem aktualnych stanów magazynowych JLCPCB, not katalogowych producentów oraz geometrii padów EasyEDA.

### Jak zamówić w JLCPCB (krok po kroku)

Dla każdej płytki (`head` oraz `main`) wgraj **dokładnie 3 gotowe pliki** z katalogu `jlcpcb/`:

| Płytka | 1. Gerbery (`Add Gerber file`) | 2. BOM (`Add BOM File`) | 3. Pozycje (`Add CPL File`) | Montaż JLCPCB |
| --- | --- | --- | --- | --- |
| **`HEAD`** | [`head/jlcpcb/eczas_head_gerbers.zip`](head/jlcpcb/eczas_head_gerbers.zip) | [`head/jlcpcb/bom_jlcpcb.csv`](head/jlcpcb/bom_jlcpcb.csv) | [`head/jlcpcb/cpl_jlcpcb.csv`](head/jlcpcb/cpl_jlcpcb.csv) | 9 SMD (6 Basic + 2 Extended) |
| **`MAIN`** | [`main/jlcpcb/eczas_main_gerbers.zip`](main/jlcpcb/eczas_main_gerbers.zip) | [`main/jlcpcb/bom_jlcpcb.csv`](main/jlcpcb/bom_jlcpcb.csv) | [`main/jlcpcb/cpl_jlcpcb.csv`](main/jlcpcb/cpl_jlcpcb.csv) | 50 SMD (20 Basic + 4 Extended) |

1. Wgraj plik `*_gerbers.zip` na [jlcpcb.com](https://jlcpcb.com/) (parametry PCB wykryją się automatycznie: 2 warstwy, FR-4 1,6 mm, 1 oz, HASL lead-free).
2. Włącz opcję **PCB Assembly** → wybierz **Economic** → **Assemble top side** → **Confirm**.
3. Wgraj `bom_jlcpcb.csv` oraz `cpl_jlcpcb.csv` i kliknij **Process BOM & CPL**.
4. W podglądzie 3D JLCPCB rzuć okiem na orientację układów (`Q1`, `U1–U4`, `C20/C22`, `RV1`, `D1–D4`) — w razie ewentualnej zmiany biblioteki po stronie JLCPCB można skorygować kąt jednym kliknięciem przed zapłatą.

---

## Co lutujesz w domu? (tylko 4 proste kroki THT)

Po otrzymaniu gotowych zmontowanych płytek z JLCPCB **nie musisz lutować ani jednego elementu SMD** — w domu wykonujesz tylko 4 proste połączenia przewlekane (THT):

1. **Cewka ferrytowa `L1` (na `HEAD`)** — przylutuj 2 wyprowadzenia cewki (~1,5 mH z modułu DCF77 lub nawiniętej na pręcie ferrytowym) do padów `L1`. Trymer `CT1` jest oznaczony jako **DNP (opcjonalny)** — z fabrycznymi kondensatorami `C1 = 270 pF` + `C2 = 47 pF` (~330 pF z pojemnością montażową) obwód dla `L1 ≈ 1,5 mH` trafia od razu w okolice 225 kHz bez konieczności montażu `CT1`.
2. **Przewód 3-żyłowy ekranowany `HEAD` ↔ `MAIN` (`J1` ↔ `J2`)** — połącz 3 piny (`1 = +5V_HEAD`, `2 = sygnał`, `3 = GND + ekran`) kablem o długości 0,5–2 m (np. goldpiny 2,54 mm 1×3 albo bezpośrednie wlutowanie przewodów).
3. **Moduł Seeed Studio XIAO ESP32-S3 (`U5` na `MAIN`)** — wlutuj dwie listwy żeńskie 1×7 (raster 2,54 mm) i wepnij XIAO portem **USB-C w stronę górnej krawędzi płytki** (zgodnie z nadrukiem `USB-C` na soldermasce). Opcjonalnie wlutuj listwę 1×4 w `J5` (`PPS_NMEA`), jeśli potrzebujesz wyjścia sprzętowego `1PPS` / `NMEA`.
4. **Kabel USB-C** — podłącz do komputera, wgraj firmware i gotowe!

---

## Podgląd płytek i schematów

### Płytka `HEAD` (`45 × 28 mm`)

![Schemat HEAD](head/eczas_head_sch.png)

| Góra (`F.Cu` + opis) | Dół (`B.Cu` — masa GND poza strefą `L1`) |
| --- | --- |
| ![HEAD PCB top](head/eczas_head_top.png) | ![HEAD PCB bottom](head/eczas_head_bot.png) |

### Płytka `MAIN` (`94 × 56 mm`)

![Schemat MAIN](main/eczas_main_sch.png)

| Góra (`F.Cu` + opis) | Dół (`B.Cu` — ciągła płaszczyzna masy GND) |
| --- | --- |
| ![MAIN PCB top](main/eczas_main_top.png) | ![MAIN PCB bottom](main/eczas_main_bot.png) |

---

## Zweryfikowana lista części (BOM) — JLCPCB/LCSC + sklepy PL (TME / Botland / Allegro)

### A. Elementy montowane fabrycznie przez JLCPCB (SMT, strona `Top`)

| Oznaczenia | Płytka | Wartość / opis | Obudowa | LCSC Part # | Klasa JLCPCB | Zamienniki / sklepy w Polsce (TME / Botland / Allegro) |
| --- | --- | --- | --- | --- | --- | --- |
| `Q1` | `HEAD` | `MMBFJ310` (JFET N-ch RF, `1=D, 2=S, 3=G`) | `SOT-23` | **`C33416`** | Extended | `MMBFJ310LT1G` (TME / Mouser / Allegro); pin-kompatybilny: `MMBFJ309`, `MMBF4393` |
| `U1`, `U3` | `MAIN` | `MCP6022-I/SN` (2× op-amp 10 MHz R2R) | `SOIC-8` | **`C57639`** | Extended | `MCP6022-I/SN` (TME / Botland / Allegro); tańszy zamiennik LCSC: `TSV912IDT` (`C1509138`, 8 MHz) |
| `U2` | `MAIN` | `74HC4053D` (Nexperia 3×2-ch analog mux, 2–9 V) | `SOIC-16` | **`C547012`** | Extended | `74HC4053D` / `CD74HC4053M96` / `SN74LV4053ADR` (TME / Allegro; LCSC alt: `C5647`, `C6545`, `C90714`) |
| `U4` | `MAIN` | `XC6206P332MR` (LDO 3,3 V, `1=GND, 2=OUT, 3=IN`) | `SOT-23` | **`C5446`** | **Basic** | `XC6206P332MR` (Allegro / TME); **upgrade niskoszumowy 1:1** (ten sam pinout SOT-23): `MCP1700-3302E/TT` (TME / Botland) |
| `RV1` | `MAIN` | `100k` potencjometr montażowy SMD (`TC33X-2-104E`) | `TC33X` (3,8×3,6 mm) | **`C719186`** | Extended | `Bourns TC33X-2-104E` (TME) |
| `FB1` | `MAIN` | Koralik ferrytowy `600R @ 100 MHz` (500 mA) | `0805` | **`C1017`** | **Basic** | Dowolny koralik SMD 0805 `600 Ω @ 100 MHz ≥ 300 mA` (TME / Allegro) |
| `D1` | `MAIN` | LED czerwona (`FRM` — ramka) | `0805` | **`C84256`** | **Basic** | Dowolna LED SMD 0805 czerwona/pomarańczowa (TME / Botland / Allegro) |
| `D2` | `MAIN` | LED biała (`DCD` — nośna) | `0805` | **`C34499`** | **Basic** | Dowolna LED SMD 0805 biała lub niebieska (LCSC Basic alt niebieska: `C2293`) |
| `D3` | `MAIN` | LED zielona (`FIX` — synchronizacja czasu) | `0805` | **`C2297`** | **Basic** | Dowolna LED SMD 0805 zielona (TME / Botland / Allegro) |
| `D4` | `MAIN` | LED żółta (`PPS` — impuls 1PPS) | `0805` | **`C2296`** | **Basic** | Dowolna LED SMD 0805 żółta (TME / Botland / Allegro) |
| `C1` | `HEAD` | `270p C0G` (50 V NP0 ±5%) | `0805` | **`C113828`** | Extended | MLCC 0805 `270 pF C0G/NP0 50 V` (TME / Allegro) |
| `C2`, `C15` | `HEAD`+`MAIN` | `47p C0G` (50 V NP0 ±5%, 2 szt.) | `0805` | **`C14857`** | **Basic** | MLCC 0805 `47 pF C0G/NP0 50 V` (TME / Allegro) |
| `C13` | `MAIN` | `470p` (50 V X7R, filtr 15,6 kHz MFB) | `0805` | **`C1743`** | **Basic** | MLCC 0805 `470 pF 50 V` (TME / Botland / Allegro) |
| `C14`, `C16`, `C31` | `MAIN` | `10n` (50 V X7R, filtr IF / ADC / RC audio, 3 szt.) | `0805` | **`C1710`** | **Basic** | MLCC 0805 `10 nF 50 V` (TME / Botland / Allegro) |
| `C3,C5,C10,C21,C27–C30` | `HEAD`+`MAIN` | `100n` (50 V X7R, 8 szt.) | `0805` | **`C49678`** | **Basic** | MLCC 0805 `100 nF 50 V X7R` (TME / Botland / Allegro) |
| `C11,C23,C24` | `MAIN` | `1u` (50 V X7R, 3 szt.) | `0805` | **`C28323`** | **Basic** | MLCC 0805 `1 µF 25–50 V X7R` (TME / Botland / Allegro) |
| `C4,C25,C26,C32` | `HEAD`+`MAIN` | `10u` (25 V X5R, zasilanie + sprzężenie `J6`, 4 szt.) | `0805` | **`C15850`** | **Basic** | MLCC 0805 `10 µF 16–25 V` (TME / Botland / Allegro) |
| `C20`, `C22` | `MAIN` | `100u/16V` elektrolityczny SMD | `6.3×5.4 mm` | **`C37308`** | Extended | Elektrolit SMD `100 µF 16 V` Ø6,3×5,4 mm (TME / Allegro) |
| `R20` | `MAIN` | `47R` (1%) | `0805` | **`C17714`** | **Basic** | Rezystor SMD 0805 `47 Ω 1%` (TME / Botland / Allegro) |
| `R2,R15,R26,R31` | `HEAD`+`MAIN` | `100R` (1%, 4 szt.) | `0805` | **`C17408`** | **Basic** | Rezystor SMD 0805 `100 Ω 1%` (TME / Botland / Allegro) |
| `R30,R32,R33` | `MAIN` | `470R` (1%, 3 szt.) | `0805` | **`C17710`** | **Basic** | Rezystor SMD 0805 `470 Ω 1%` (TME / Botland / Allegro) |
| `R12,R17,R25,R34` | `MAIN` | `1k` (1%, 4 szt., w tym filtr IF `R17` i audio `R34`) | `0805` | **`C17513`** | **Basic** | Rezystor SMD 0805 `1 kΩ 1%` (TME / Botland / Allegro) |
| `R1,R19,R24` | `HEAD`+`MAIN` | `2k2` (1%, 3 szt., w tym filtr IF `R19`) | `0805` | **`C17520`** | **Basic** | Rezystor SMD 0805 `2,2 kΩ 1%` (TME / Botland / Allegro) |
| `R23` | `MAIN` | `4k7` (1%) | `0805` | **`C17673`** | **Basic** | Rezystor SMD 0805 `4,7 kΩ 1%` (TME / Botland / Allegro) |
| `R11,R13,R14,R18,R21,R22` | `MAIN` | `10k` (1%, 6 szt., w tym filtr IF `R18`) | `0805` | **`C17414`** | **Basic** | Rezystor SMD 0805 `10 kΩ 1%` (TME / Botland / Allegro) |
| `R3,R10` | `HEAD`+`MAIN` | `100k` (1%, 2 szt.) | `0805` | **`C149504`** | **Basic** | Rezystor SMD 0805 `100 kΩ 1%` (TME / Botland / Allegro) |

> **Wskazówka o `U4` (`XC6206P332MR` vs `MCP1700`):** `XC6206P332MR` (`C5446`) to najpopularniejszy stabilizator 3,3 V JLCPCB Basic (setki tysięcy sztuk na stanie, ~$0,01), mający **identyczny układ wyprowadzeń SOT-23** (`1=GND, 2=VOUT, 3=VIN`) co `MCP1700-3302E/TT`. Dla odbioru w typowych warunkach działa bez problemu; w trudnym środowisku zakłóceń można go zastąpić 1:1 bez zmian PCB układem `MCP1700-3302E/TT` (niższy szum własny i wyższy PSRR).

### B. Elementy montowane w domu (wykluczone z JLCPCB SMT)

| Oznaczenie | Płytka | Część | Gdzie kupić w Polsce | Uwagi |
| --- | --- | --- | --- | --- |
| `U5` | `MAIN` | **Seeed Studio XIAO ESP32-S3** + listwy 2×(1×7) 2,54 mm | Botland / Kamami / Allegro / Seeed | Wlutuj listwy żeńskie i wepnij moduł USB-C do góry |
| `L1` | `HEAD` | Antena ferrytowa ~1,5 mH (np. cewka z modułu DCF77 lub pręt 10×100 mm) | Allegro / Botland / demontaż modułu DCF77 | 2 wyprowadzenia lutowane w pady `L1` |
| `J1`, `J2` | `HEAD`+`MAIN` | Listwa goldpin 1×3 2,54 mm (lub kabel lutowany bezpośrednio) | Botland / TME / Allegro | Kabel ekranowany 3-żyłowy (0,5–2 m) |
| `J5` | `MAIN` | Listwa goldpin 1×4 2,54 mm (`PPS_NMEA`) | Botland / TME / Allegro | Opcjonalna (tylko jeśli używasz wyjścia 1PPS/NMEA) |
| `J6` | `MAIN` | Listwa goldpin 1×2 2,54 mm (`AUDIO_OUT`) | Botland / TME / Allegro | Opcjonalna (sprzętowe wyjście audio AM Jedynki na głośnik aktywny / wzmacniacz) |
| `CT1` | `HEAD` | Trymer 5–30 pF (`Murata TZB4-A`) | **DNP — nie montować** | Opcjonalny tylko dla niestandardowej cewki `L1` |
| `TP1–TP4`, `H1–H4` | `HEAD`+`MAIN` | Pady pomiarowe D1,5 mm + otwory M3 | — | Brak elementów do zakupu |

Pełne zestawienia wygenerowane z KiCad 10 znajdują się w [`head/bom_head.csv`](head/bom_head.csv) oraz [`main/bom_main.csv`](main/bom_main.csv).

---

## Wyprowadzenia Seeed Studio XIAO ESP32-S3 (`U5`)

Numeracja pinów jest w 100% zgodna z biblioteką (`lib/eczas.kicad_sym`, `lib/eczas.pretty/Seeed_XIAO_ESP32S3.kicad_mod`), netlistą `main/eczas_main.net` oraz plikiem `ESP32/firmware/src/hal_esp32.c`:

| Pin `U5` | Etykieta XIAO / GPIO | Sieć na schemacie | Makro w `hal_esp32.c` | Funkcja |
| --- | --- | --- | --- | --- |
| 1 | `D0` / `GPIO1` (`ADC1_CH0`) | `/ADC_IN` | `PIN_ADC` (`GPIO_NUM_1`, `ADC_CHANNEL_0`) | Wejście ADC 40 kS/s 12-bit (z `AF_OUT` przez `R25`/`C16`) |
| 2 | `D1` / `GPIO2` | `/LED_FRM` | `PIN_LED1_FRM` (`GPIO_NUM_2`) | `D1` czerwona LED — odebrana ramka (stan wysoki) |
| 3 | `D2` / `GPIO3` | `/AUDIO_PWM` | `PIN_AUDIO_OUT` (`GPIO_NUM_3`) | Wyjście audio AM (LEDC 312,5 kHz PWM → `R34`/`C31`/`C32` → `J6 AUDIO_OUT`) |
| 4 | `D3` / `GPIO4` | `/LED_DCD` | `PIN_LED2_DCD` (`GPIO_NUM_4`) | `D2` biała LED — wykryta nośna 225 kHz (stan wysoki) |
| 5 | `D4` / `GPIO5` | `/LED_FIX` | `PIN_LED3_FIX` (`GPIO_NUM_5`) | `D3` zielona LED — zsynchronizowany czas (stan wysoki) |
| 6 | `D5` / `GPIO6` | `/LED_PPS` | `PIN_LED4` (`6`) | `D4` żółta LED — impuls 1PPS (równolegle z `PIN_PPS`) |
| 7 | `D6` / `GPIO43` | `/NMEA_TX` | `PIN_NMEA_TX` (`GPIO_NUM_43`, `UART_NUM_1`) | Wyjście NMEA `$GPRMC` (`J5` pin 2) |
| 8 | `D7` / `GPIO44` | `/NMEA_RX` | `PIN_NMEA_RX` (`GPIO_NUM_44`, `UART_NUM_1`) | Wejście NMEA RX z wewnętrznym pull-up (`J5` pin 4) |
| 9 | `D8` / `GPIO7` | `/PPS_ESP` | `PIN_PPS` (`7`) | Wyjście 1PPS (100 ms HIGH) przez `R26` (100 Ω) na `J5` pin 3 |
| 10 | `D9` / `GPIO8` | `NC` | — | Celowo niepodłączony (rezerwa) |
| 11 | `D10` / `GPIO9` | `/LO_ESP` | `LO_GPIO` (`9`) | Generator heterodyny LO 225,989 kHz (TIME) / 215,054 kHz (RADIO) przez `R15` (100 Ω) na `U2` pin 11 |
| 12 | `3V3_OUT` | `NC` | — | **Celowo niepodłączony — NIE zwierać z `+3.3VA`!** |
| 13 | `GND` | `GND` | — | Wspólna masa systemu |
| 14 | `5V_VBUS` | `+5V` | — | Zasilanie 5 V z USB-C (przez `FB1` → `/+5V_F` → `U4` oraz `+5V_HEAD`) |

Diagnostyka (`STS` / `FRM` / `EVT` oraz `ESP_LOG`) działa przez natywny port **USB-Serial/JTAG** modułu XIAO ESP32-S3, zostawiając `UART_NUM_1` (`D6`/`D7`) wyłącznie dla wyjścia NMEA.

### Złącza zewnętrzne

| Złącze | Płytka | Pin 1 | Pin 2 | Pin 3 | Pin 4 |
| --- | --- | --- | --- | --- | --- |
| `J1` (`HEAD_CABLE`) | `head` | `+5V_HEAD` | `/HEAD_OUT` | `GND` | — |
| `J2` (`FROM_HEAD`) | `main` | `+5V_HEAD` | `/SIG_IN` | `GND` | — |
| `J5` (`PPS_NMEA`) | `main` | `GND` | `/NMEA_TX` | `1PPS` (za `R26`) | `/NMEA_RX` |
| `J6` (`AUDIO_OUT`) | `main` | `/AUDIO_OUT` (za `R34`/`C31`/`C32`) | `GND` | — | — |

---

## Uwagi montażowe i strojenie (`L1`, `C1`/`C2`, `RV1`)

- Umieść płytkę `HEAD` w odległości **0,5–2 m** od `MAIN`, kabli USB, monitorów i zasilaczy impulsowych. Pręt ferrytowy ustaw **prostopadle** do kierunku na Solec Kujawski (czyli osią w przybliżeniu poprzecznie do azymutu nadajnika).
- Zasilaj `MAIN` wyłącznie przez port USB-C modułu XIAO ESP32-S3. Nigdy nie łącz pinu 12 (`3V3_OUT`) z analogową szyną `+3.3VA`.
- W polach o bardzo dużym natężeniu (> 100 dBµV/m, blisko Solca Kujawskiego) można zmniejszyć wzmocnienie stopnia RF, wymieniając `R11` z `10 kΩ` na `0 Ω` (wzmocnienie 11× zamiast 21×).
- **Filtr szerokopasmowy IF MFB LPF (`U3A` Rev 2.2):** `R17 = 1 kΩ`, `R19 = 2,2 kΩ`, `R18 = 10 kΩ`, `C14 = 10 nF`, `C13 = 470 pF` daje częstotliwość graniczną `f_c = 15,65 kHz`, dobroć `Q = 0,72` (płaskie pasmo przenoszenia w całym zakresie `0,3–14,5 kHz` z wzmocnieniem `-10×`) i tłumienie aliasingu powyżej Nyquista (`> 20 kHz`). Dzięki temu ten sam tor analogowy obsługuje zarówno wąskopasmowy tryb zegara (`IF = 988,7 Hz`), jak i tryb szerokopasmowy **Zegar + Polskie Radio Jedynka AM** (`IF = 9,95 kHz ± 4,5 kHz`).
- **Wyjście audio `J6 AUDIO_OUT`:** `U5` pin 3 (`D2 / GPIO3`) generuje nośną PWM 312,5 kHz (8-bit, aktualizowaną z częstotliwością 8 kS/s); filtr RC `R34 = 1 kΩ` + `C31 = 10 nF` (`f_c = 15,9 kHz`) usuwa nośną PWM, a `C32 = 10 µF` odcina składową stałą (bezpośrednio na wejście liniowe / aktywny głośniczek).

### Dobór `C1 + C2` dla niestandardowej cewki `L1`

Cel dla 225 kHz to `C_tot = 1 / ((2π · 225 kHz)² · L)`. Uwzględniając ~10–15 pF pojemności montażowej i wejściowej JFET (przy **nieobsadzonym `CT1`**):

| `L1` (mH) | `C_tot` (pF) | Stałe `C1 + C2` (pF, bez `CT1`) |
| --- | --- | --- |
| 1,0 | 500,4 | ~485 pF (np. 470 pF + 15 pF) |
| 1,2 | 417,0 | ~405 pF (np. 390 pF + 15 pF) |
| **1,5** | **333,6** | **317 pF (`270 pF + 47 pF` — domyślnie w Rev 2.1)** |
| 1,8 | 278,0 | ~265 pF (np. 220 pF + 47 pF) |
| 2,2 | 227,4 | ~215 pF (np. 180 pF + 33 pF) |

### Uruchomienie krok po kroku (bring-up)

1. **Test zasilania (bez `HEAD`):** Podłącz USB-C do XIAO ESP32-S3. Zmierz napięcie na `U4` pin 2 (`+3.3VA` ≈ `3,30 V`) oraz `/VREF` (≈ `1,65 V`).
2. **Wgranie firmware:** Uruchom `cd ESP32/firmware && pio run -e seeed_xiao_esp32s3 -t upload && pio device monitor`. Sprawdź w logach USB-Serial/JTAG komunikat o dzielniku `0xb100`, `ADC1 ch0 GPIO1 40 kHz frame 400` i brak błędów `EVT,LO`.
3. **Podłączenie `HEAD` i regulacja `RV1`:** Kręć ostrożnie trymerem SMD `RV1` (mały śrubokręt krzyżakowy/płaski), aż w liniach `STS` poziom `adc_rms` i `cnr_dB` będą stabilne, a wartości `adc_min` / `adc_max` pozostaną wyraźnie z dala od przesterowania `0` i `4095` (optymalnie ~0,8 Vpp na `TP3`).
4. **Oczekiwany efekt:** `cnr_dB > 20`, kolejne linie `FRM,...,OK,...`, zapalenie diod `D2` (`DCD`), `D1` (`FRM`), `D3` (`FIX`) oraz impulsy co sekundę na `D4` (`PPS`) i `J5` pin 3.

---

## Weryfikacja KiCad 10 (ERC / DRC) i testy automatyczne CI

Wszystkie 3 projekty sprzętowe przechodzą rygorystyczną kontrolę **KiCad 10** (`kicad-cli` 10.0.8) z zerową liczbą błędów i ostrzeżeń:

| Projekt | ERC (`--severity-all`) | DRC (`--severity-all`) | Niepołączone pady | Gotowe wyjścia |
| --- | --- | --- | --- | --- |
| **`ats_mini` (`ats_mini_eczas_mod`)** ⭐ | **0 błędów, 0 ostrzeżeń** | — *(schemat modu)* | — | Schemat PDF/SVG + render HD `2400×1500` PNG/SVG |
| `head` (`eczas_head`) | **0 błędów, 0 ostrzeżeń** | **0 błędów, 0 ostrzeżeń** | **0** | 8/8 Gerberów w ZIP, 9 SMD |
| `main` (`eczas_main`) | **0 błędów, 0 ostrzeżeń** | **0 błędów, 0 ostrzeżeń** | **0** | 8/8 Gerberów w ZIP, 50 SMD |

Automatyczna weryfikacja działa w GitHub Actions (`hardware-check`, wyłącznie Python 3 stdlib, bez potrzeby instalacji KiCad):

```sh
python3 ESP32/hardware/verify_hardware.py
```

Skrypt `verify_hardware.py` sprawdza:
- Kompletność i poprawność modyfikacji **ATS-Mini V4** (`ats_mini/ats_mini_eczas_mod.kicad_sch`, PDF, SVG, render SVG + PNG `>= 1800×1000 px`, jawna weryfikacja `Pin 19 / IO11 / ADC2_CH0` oraz `SI4732 Pin 1 LOUT`).
- Kompletność plików KiCad 10, netlist, BOM, PDF, PNG oraz 8/8 Gerberów + wierceń dla `head` i `main`.
- Zgodność 1:1 komponentów, wartości i footprintów między netlistą, BOM i PCB.
- Poprawność pakietów `head/jlcpcb/` i `main/jlcpcb/` (`*_gerbers.zip` zgodny bajt-do-bajtu z `gerbers/`, nagłówki i numery `C\d+` w `bom_jlcpcb.csv`, współrzędne w obrysie płytki i kąty `[0, 360)` w `cpl_jlcpcb.csv`, brak przecieku elementów THT/DNP/mechanicznych).
- Zgodność pinoutu kabla `J1` ↔ `J2`, strefę `NO GND` pod `L1`, topologię analogową oraz zgodność 1:1 pinów `U5` (`XIAO ESP32-S3`) z `ESP32/firmware/src/hal_esp32.c` i `platformio.ini`.

Regeneracja lokalna (wymaga KiCad 10):

```sh
python3 ESP32/hardware/ats_mini/gen_ats_mini_mod.py
python3 ESP32/hardware/gen_schematics.py
python3 ESP32/hardware/gen_pcbs.py
python3 ESP32/hardware/gen_jlcpcb.py
kicad-cli sch erc --severity-all --exit-code-violations ESP32/hardware/ats_mini/ats_mini_eczas_mod.kicad_sch
kicad-cli sch erc --severity-all --exit-code-violations ESP32/hardware/head/eczas_head.kicad_sch
kicad-cli sch erc --severity-all --exit-code-violations ESP32/hardware/main/eczas_main.kicad_sch
kicad-cli pcb drc --severity-all --exit-code-violations ESP32/hardware/head/eczas_head.kicad_pcb
kicad-cli pcb drc --severity-all --exit-code-violations ESP32/hardware/main/eczas_main.kicad_pcb
python3 ESP32/hardware/verify_hardware.py
```
