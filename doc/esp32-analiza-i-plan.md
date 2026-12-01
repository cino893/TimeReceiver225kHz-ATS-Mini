# Odbiornik e-CzasPL (PCSK-225, 225 kHz) na ESP32 — analiza i plan

Status: analiza i plan, bez implementacji. Data: 2026-11-30. Gałąź: `cursor/esp32-eczas-receiver-f93a`.

Wszystkie liczby w tym dokumencie zostały policzone albo zmierzone na prawdziwych nagraniach sygnału z Solca Kujawskiego.
Każde stwierdzenie ma jeden z trzech statusów: **[zweryfikowane]** (sprawdzone na danych lub w kodzie), **[skorygowane]**
(brief się mylił, podaję poprawną wartość), **[otwarte]** (nie da się rozstrzygnąć bez pomiaru na żywym sygnale; podana jest decyzja domyślna i sposób weryfikacji).

## Źródła

| Źródło | Wersja | Co z niego wzięte |
|---|---|---|
| `doc/PCSK-225 - Distribution of official time on long waves.pdf` + polski bliźniak `e-CzasPL-Opis-ramki-czasu-e-Czas-Radio.pdf` | v1.0 | struktura ramki, sloty, scrambling, 0x680C, opis RS (bez parametrów) |
| `doc/Simple Time Receiver for PCSK-225.pdf` + `e-CzasPL-Opis-projektu-przykladowego-modulu-odbiorczego-e-Czas-Radio.pdf` | v1.0 | parametry modulacji, SI4735 USB/BFO 224 kHz, NMEA, LED, 24 h holdover, BOM |
| github.com/sp5wwp/e-Czas | commit `4f3d0564888c879e0e62872e7712ecbb9eea8502` (2026-10-05), submoduł rs-codes `7303a680` | `main.c`: CRC, RS, bit-order, deskrambler; **nagrania** `samples/224k_1836.wav` (48 kHz, 2024-08-07) i `samples/224k_2102.wav` (8 kHz, 2026-08-13) |
| github.com/sp6hfe/e-CzasPL | commit `01c450fcb68c31b40d4c68b01c546e8eca453711` (2024-10-08) | `src/DataDecoder/DataDecoder.cpp`, `inc/DataDecoder/README.md`: kolejność RS→CRC, odzysk SK1 przez CRC, konwencja RS |
| J. Sadowski, *Receiver network for assessing the accuracy of time distribution in e-Czas Radio service*, Metrol. Meas. Syst. 32(4) 2025, DOI 10.24425/mms.2025.155800 | — | chwila odniesienia znacznika czasu, czas rampy 19 ms (informacja od GUM), RS „initial root 9”, CRC x⁸+x²+x+1 |
| github.com/J-K-Kowalski/PCSK225-Antenna | `0857d4b0` | antena z ferrytu modułu DCF: L ≈ 1,5 mH, C ≈ 333 pF (270+56+6…25 pF), wtórnik JFET BF545A |
| github.com/J-K-Kowalski/PCSK225_RECV_USB | `6e6138a3` | zrzut ekranu wyjścia NMEA i diagnostyki oryginalnego firmware dsPIC |
| Karty katalogowe MAS6180B/C/D, MAS6181B (Micro Analog Systems) | — | zakres pracy typowych układów DCF: 40–100 kHz |

Metoda weryfikacji: oba nagrania WAV (sygnał audio z odbiornika USB na 224 kHz, nośna na ~1004–1008 Hz) przemieszano do pasma podstawowego,
wyliczono fazę, wykryto ramki, zdekodowano bity różnicowo (start w stanie „1”), a potem sprawdzono CRC i syndromy RS na bajtach z eteru.
Z 46 ramek czasu w nagraniu z 2026 r. i 4 ramek w nagraniu z 2024 r. 34 przechodzą CRC bez korekcji. Jedna przechodzi po korekcji 1 symbolu RS,
a jedna po odwróceniu bitu SK1. Niezależny koder (Python, napisany z opisu w §3) odtwarza ramki z eteru bajt w bajt.
Skrypty analityczne leżały w `/tmp` i nie są częścią repo. Ich wyniki, czyli wektory testowe, są w §3.10.

---

## 1. Cel

Zbudować odbiornik czasu e-CzasPL z ESP32 w roli procesora DSP. Ma dekodować sygnał tak jak odbiornik referencyjny GUM (SI4735 + dsPIC33):
ramka 12 B, RS + CRC, 1PPS, `$GPRMC` na UART 3,3 V, diagnostyka 115200 8N1 z surową ramką, 5 diod o znaczeniu jak w oryginale.

Części składowe:

1. **Rdzeń** w czystym C11 (`ESP32/core`): protokół ramki (CRC, scrambling, RS(15,9), pakowanie i rozpakowanie pól) oraz demodulator
   (NCO, decymacja, LPF, synchronizacja, detekcja fazy, estymacja chwili t0). Bez typów ESP-IDF; ten sam kod kompiluje się na hoście.
2. **Aplikacja** w czystym C11 (`ESP32/app`): walidacja ramek, sanity-check względem RTC, dyscyplinowanie zegara, 1PPS, NMEA, linia diagnostyczna, LED-y.
   Sprzęt dostępny wyłącznie przez interfejs HAL.
3. **Firmware ESP32** (`ESP32/firmware`, PlatformIO + ESP-IDF): sama implementacja HAL (ADC DMA, LEDC jako LO, GPTimer + GPIO dla 1PPS, UART, GPIO dla LED-ów).
4. **Narzędzie hosta** `eczas-host` (`ESP32/host`). Syntetyzuje sygnał audio PM 36° (rampy, szum, AM, dryf, bit-slip, zły CRC, ramki-wabiki),
   dekoduje WAV, PCM i stdin, uruchamia macierz scenariuszy z kryteriami pass/fail, a w trybie `board` zastępuje płytkę
   (ta sama aplikacja z HAL-em hosta; NMEA na stdout lub pty).
5. **Front-end** z anteną ferrytową z taniego modułu DCF77 oraz **schemat KiCad** (`ESP32/hardware`).

---

## 2. Werdykt o rezystorze DCF77

**Werdykt: hipoteza jest fałszywa. Zmiana jednego rezystora nie przestroi modułu z 77,5 kHz na 225 kHz.
Nawet poprawnie przestrojony moduł DCF i tak nie odbierze e-Czasu, bo demoduluje obwiednię AM, a e-Czas niesie dane w fazie nośnej.**

### 2.1 Fizyka obwodu LC (liczby)

- f₀ = 1/(2π√(LC)). Rezystancji R nie ma w tym wzorze.
- Stosunek częstotliwości 225 / 77,5 = **2,903**. Iloczyn LC trzeba więc zmniejszyć **2,903² = 8,43 razy**.
- Dla cewki z tego typu modułu L ≈ 1,5 mH (pomiar J-K-Kowalskiego dla tej samej anteny DCF) obecny kondensator rezonansowy ma
  C = 1/((2π·77,5 kHz)²·1,5 mH) = **2,81 nF**. Na 225 kHz potrzeba **C = 333,6 pF** (razem z pojemnościami pasożytniczymi).
- Rezystor równoległy do obwodu zmienia tylko dobroć: Q = R/(ωL). Dla idealnego równoległego RLC maksimum impedancji leży **dokładnie** w ω₀ niezależnie od R.
  Rezystancja szeregowa strat r przesuwa punkt zerowej fazy w dół: ω = ω₀·√(1 − r²C/L). Żaden element rezystancyjny nie podniesie więc f₀,
  a już na pewno nie 2,9 razy.
- R1 na module ma oznaczenie „101”, czyli 100 Ω. Gdyby wisiał równolegle do obwodu, dałby Q = 100/(2π·77,5 kHz·1,5 mH) = **0,14** i obwód by nie działał.
  To niemal na pewno szeregowy filtr zasilania VDD z kondensatorem odsprzęgającym.
- Kwarc 77,5 kHz (tubka 2×6 mm na zdjęciu) jest **filtrem kwarcowym** odbiornika prostego. Układy klasy MAS6180 używają kwarcu 77,503 kHz
  bez pojemności obciążenia jako filtru o paśmie rzędu Hz. Przeciąganie rezonatora kwarcowego to co najwyżej ~C₁/(2C₀) ≈ 10⁻³,
  a potrzeba +190 %. Na 225 kHz kwarc po prostu blokuje sygnał.

### 2.2 Identyfikacja modułu ze zdjęcia

- Typowy moduł DCF77 z AliExpress: pręt ferrytowy o przekroju sześciokątnym (~10 mm, długość ~60 mm), jednowarstwowe uzwojenie z cienkiego drutu emaliowanego,
  mała płytka z układem COB (czarny „blob”), kwarc 77,5 kHz w tubce, C4, C6, R1 = 100 Ω, większy kondensator SMD (najpewniej kondensator obwodu antenowego).
- Napisy na padach, odczytane jako BOM / TUL / GND / COD, to w rzeczywistości **PON / OUT / GND / VDD** czytane do góry nogami (na zdjęciu widać „POW”/„PON”, „OUT”, „GND”, „VDD” obrócone o 180°).
  - PON to power-on (zwykle aktywny niski).
  - OUT (TCO) to cyfrowe wyjście komparatora obwiedni AM.
- Układu pod COB nie da się zidentyfikować. Wszystkie znane układy tej klasy (MAS6180B/C/D, MAS6181B: „input frequency range 40–100 kHz”; podobne klony dla DCF77, MSF, WWVB, JJY i BPC)
  to odbiorniki AM z przedwzmacniaczem, filtrem kwarcowym, AGC, detektorem obwiedni i komparatorem. Żaden nie jest specyfikowany na 225 kHz.
- **Nawet po wymianie kwarcu i kondensatora** pin OUT pokazuje tylko obwiednię. Modulacja e-Czas to fazowa ±0/−36° na nośnej o stałej obwiedni,
  więc dane w obwiedni nie występują. Za to na 225 kHz obwiednia niesie program radiowy (AM DSB) i dynamiczną regulację poziomu nośnej (0…−6,4 dB).
  OUT dawałby tylko śmieci.

### 2.3 Co z modułu da się realnie użyć

| Element | Do użycia na 225 kHz? | Uwagi |
|---|---|---|
| Pręt ferrytowy + uzwojenie (L ≈ 1,5 mH) | **TAK** | Odlutować oba druty od płytki modułu i zmierzyć L (§5.2). Bez przewijania: wystarczy nowy kondensator ~334 pF. |
| Kondensator rezonansowy modułu (~2,8 nF) | NIE | 8,4× za duży. I tak zostaje na płytce modułu. |
| Kwarc 77,5 kHz | NIE | filtr wąskopasmowy na 77,5 kHz |
| Układ COB | NIE | odbiornik AM 40–100 kHz z detektorem obwiedni |
| R1 100 Ω, C4, C6 | NIE (bez znaczenia) | filtr zasilania / AGC |
| Płytka modułu | NIE | można ją zachować do odbioru DCF77 |

Alternatywa „zmienić L zamiast C”: N_nowe = N_stare / 2,903 (L ∝ N²), np. 180 → 62 zwoje. **Nie zalecam**: wymiana kondensatora jest prostsza i odwracalna.

### 2.4 Co jest potrzebne zamiast modułu

Potrzebny jest **detektor iloczynowy** (mieszacz z LO ≈ 225 kHz ± 1 kHz). Przesuwa on nośną do pasma akustycznego (~1 kHz),
tak żeby ESP32 próbkował ton i odtwarzał jego fazę programowo. To ta sama idea co SI4735 w trybie USB z BFO 224 kHz.
Konkretny układ opisuje §5.

### 2.5 Ta sama antena „pod dane państwo” (uwaga z 2026-11-30)

Obserwacja jest trafna dla pasma 40–77,5 kHz i tu się kończy. Opornik i rezystor to ta sama część; częstotliwości nią się nie wybiera.

Chińskie moduły czasu (klony MAS6180, blob COB + kwarc w tubce + pręt 60×10 mm) naprawdę współdzielą **ten sam pręt ferrytowy**. Karty MAS to wprost mówią: wariant 77,5 kHz (DCF77) i wariant 60 kHz (MSF, WWVB, JJY60) mają antenę A1 60×10×9 mm. Wersja pod kraj różni się dwiema rzeczami, obie lutowane, nie programowane:

1. **Kwarc filtru** dobrany ~3 Hz powyżej nośnej, bo układ nie ma pojemności obciążenia: 77,503 kHz (DCF77), 60,003 kHz (MSF/WWVB/JJY60), 40,003 kHz (JJY40), 68,505 kHz (BPC), 75,003 kHz (HBG). To jest selekcja. Pasmo filtru jest rzędu pojedynczych herców.
2. **Kondensator rezonansowy anteny** (albo dobrany zestaw C), tak żeby f₀ = 1/(2π√(LC)) wpadło w daną nośną. Dobroć anteny ma być około 100. Rezystor, jeśli w ogóle siedzi przy obwodzie, tylko tłumi Q albo filtruje zasilanie (R1 = 100 Ω na zdjęciu). AGC to kondensator o upływie > 100 MΩ, nie rezystor nastawczy.

„Program pod dane państwo” siedzi w **mikrokontrolerze zegara**, który czyta impulsy z pinu OUT i składa z nich ramkę DCF77, MSF albo WWVB. Sam blob na płytce radiowej jest odbiornikiem AM. Nie ma w nim rejestru częstotliwości, który firmware mógłby przestawić na 225 kHz.

Stąd granica tej sztuczki:

- Zakres układów tej klasy to **40–100 kHz**. 225 kHz jest 2,25× poza nim.
- W tej rodzinie kwarców nie ma rezonatora 225 kHz, a kwarcu 77,5 kHz nie da się przeciągnąć o +190 %.
- Nawet wspólna antena między 60 a 77,5 kHz jest już kompromisem (stosunek 1,29, czyli LC do zmiany ~1,66×). Między 77,5 a 225 kHz stosunek wynosi 2,90, czyli LC trzeba zmniejszyć 8,43×. To już inny kondensator, policzony w §2.1 (~334 pF przy L ≈ 1,5 mH), a nie inna wartość R1.
- Pin OUT i tak oddaje obwiednię AM. e-Czas jest w fazie nośnej, więc po przestawieniu LC i tak potrzebny jest mieszacz z §5, a nie OUT modułu.

W schemacie (T07) zostaje więc: pręt i uzwojenie z modułu, nowy kondensator ~334 pF z trymerem, reszta płytki modułu nieużywana.

---

## 3. Sygnał i ramka

### 3.1 Parametry modulacji: brief kontra rzeczywistość

| Fakt z briefu | Status | Wartość obowiązująca w projekcie |
|---|---|---|
| nośna 225 kHz, AM + dodatkowa PSK | [zweryfikowane] | AM DSB programu 1 PR, dynamiczna regulacja nośnej 0…−6,4 dB (Sadowski: obserwowane ~4 dB) |
| głębokość fazy „±36° ± 3,6°” | **[skorygowane]** | **unipolarnie**: bit „1” = faza niemodulowanej nośnej (0°), bit „0” = **−36° ± 3,6°** (opóźnienie fazy). Odległość między stanami to 36°, a nie 72°. Pomiar (nagranie z 2026 r., LPF 250 Hz, średnia z 31 ramek): trójkąt w preambule 0x5555 o międzyszczytowej ≈ 35°, minima przy −33…−36°. |
| NRZ, 50 bit/s, rampy liniowe | [zweryfikowane] | rampa liniowa **19 ms** + 1 ms stałej fazy na bit 20 ms (GUM, korespondencja cytowana przez Sadowskiego). Pomiar: rampa trwa praktycznie cały bit, szczyty co 20 ms. |
| odchyłka częstotliwości ≤ ±100 Hz | [zweryfikowane jako limit] | rzeczywiście 36°/360°/19 ms = **5,3 Hz** |
| sloty co 3 s, 20 slotów na minutę, slot 0 o pełnej minucie | [zweryfikowane] | ramki startują w pełnej sekundzie, której numer jest podzielny przez 3 |
| ramka czasu w każdym slocie | **[skorygowane]** | Ramek czasu (0x60) jest od 1 do >10 na minutę, w nieregularnych slotach. Nagranie z 2024 r.: 1 na minutę (sekunda :30). Nagranie z 2026 r.: 46 na 20 min. Pozostałe sloty są puste albo niosą ramki Enei z markerem **0x1F** (0x60 XOR 0x1F = 0x7F, czyli 7 bitów różnicy, zgodnie z PDF). |
| po każdej komendzie modulacja wyłączona do kolejnej pełnej sekundy | [zweryfikowane] | ≥1 s czystej nośnej przed każdą ramką; to referencja fazy dla detekcji koherentnej |
| 12 B / 96 bitów / 1,92 s | [zweryfikowane] | — |
| 0x680C wysyłane PRZED ramką | **[skorygowane: nie występuje w eterze]** | W obu nagraniach (2024-08-07, 2026-08-13) przez 1 s przed `0x5555` faza jest stała (brak przejść). Byłoby ich 6 dla 0x680C. Dekoder **nie może** na tym polegać, ale musi tolerować, gdyby się pojawiło (test S11). |
| „długość ramki 14 bajtów” (wymagania techniczne) | [otwarte, bez wpływu] | Najpewniej 12 B + 2 B sekwencji startu w buforze modulatora. W eterze ramka czasu ma 12 B. |
| scramble XOR 0x0A47554D2B („\NGUM+”) | [zweryfikowane, drobna korekta] | ciąg to `"\nGUM+"` (0x0A = LF). XOR bajtów 3…7 (numeracja od 0). Trzy najstarsze bity 0x0A są zerowe, więc efektywnie skrambluje się bity 27…63 (S0…SK1), a znacznik `101` pozostaje bez zmian. |
| CRC-8 po bajtach 4–8 | [zweryfikowane] | bajty 3…7 (od 0), **po scramblingu**; §3.5 |
| RS: 4-bitowe symbole, 9 danych + 6 parzystości, t = 3, SK1 niechroniony | [zweryfikowane] | RS(15,9) nad GF(16), **po scramblingu**; §3.6 |
| GPRMC 5214.5098,N,02100.0504,E | [zweryfikowane] | 52,24183° = 52° 14,5098′, 21,00084° = 21° 00,0504′. Format z oryginalnego firmware: §4.6. |
| diag 115200 8N1; 1PPS ważne tylko przy świeżym czasie (24 h) | [zweryfikowane] | PDF, §6.1 i §6.4 |
| BOM: SI4735-D60, 32,768 kHz CMR309T, 10 MHz, R27 200k, MCP607, LM1117 | [zweryfikowane] | Uwaga: w `KiCAD/1.0` wartość IC4 to `DSPIC33FJ64MC804-PT`, a w PDF `DSPIC33FJ128GP804`. Bez znaczenia dla ESP32. |
| R2 20k: błąd schematu, potem pull-up w firmware | [zweryfikowane] | README 2024-06-11/14 |
| SI4735: USB, BFO 224 kHz, BPF 200 Hz, Costas na dsPIC | [zweryfikowane] | PDF |

### 3.2 Kształt sygnału fazowego (model dla syntezatora i demodulatora)

- Stan spoczynkowy (brak ramki) to faza φ_idle, równoważna bitowi „1”.
- Bit k (k = 0…95) zajmuje przedział [t0 + 20k ms, t0 + 20(k+1) ms). Jeśli bit k różni się od bitu k−1 (dla k = 0 poprzednikiem jest „1” = idle),
  faza zmienia się liniowo od starego do nowego stanu w czasie T_ramp = 19 ms (parametr), a potem pozostaje stała do końca bitu.
- Faza bitu „0” = φ_idle − D, gdzie D = 36° (parametr 32,4…39,6°). Znak D zależy od toru odbiorczego:
  mieszanie z LO poniżej nośnej (USB, SI4735) zachowuje znak, a LO powyżej nośnej (nasz wariant, §5.4) go odwraca. **Demodulator musi być niezależny od znaku**:
  znak ustala pierwsze przejście idle → „0”, czyli pierwszy bit preambuły.
- Po ostatnim bicie faza wraca do φ_idle (rampa), a modulacja milknie do następnej pełnej sekundy.
- Zakłócenia „własne” sygnału: AM DSB programu (pasmo audio ~100 Hz–4,5 kHz), dynamiczna regulacja nośnej (wolne zmiany do −6,4 dB),
  resztkowa AM w paśmie ±125 Hz około 19 % rms (pomiar, nagranie z 2026 r.).

### 3.3 Tabela bitów (numeracja w kolejności nadawania; bajt n = bity 8n…8n+7, MSB pierwszy)

| Bity | Bajt (od 0) | Pole | Wartość / znaczenie | Chronione RS | Chronione CRC | Scramblowane |
|---|---|---|---|---|---|---|
| 0–15 | 0–1 | SYNC | 0x5555 (0101…) | — | — | — |
| 16–23 | 2 | MARKER | 0x60 = ramka czasu (0x1F = Enea, ignorować) | — | — | — |
| 24–26 | 3 [7:5] | ENTRY | 0b101 (stałe; początek bitu 25 = t0 + 0,500 s) | — | ✓ | (XOR 000) |
| 27–56 | 3 [4:0], 4, 5, 6, 7 [7] | S0…S29 | liczba okresów 3 s od 2000-01-01 00:00:00 UTC, **S0 = MSB** | ✓ | ✓ | ✓ |
| 57 | 7 [6] | TZ0 | offset czasu lokalnego = TZ0 + 2·TZ1 [h] (00 = +0, 10 = +1, 01 = +2, 11 = +3; zapis „TZ0 TZ1”) | ✓ | ✓ | ✓ |
| 58 | 7 [5] | TZ1 | j.w. | ✓ | ✓ | ✓ |
| 59 | 7 [4] | LS | 1 = zapowiedź sekundy przestępnej | ✓ | ✓ | ✓ |
| 60 | 7 [3] | LSS | 0 = dodanie, 1 = odjęcie sekundy | ✓ | ✓ | ✓ |
| 61 | 7 [2] | TZC | 1 = w najbliższą niedzielę o 01:00 UTC zmiana czasu lokalnego (zapowiedź do 6 dni wcześniej) | ✓ | ✓ | ✓ |
| 62 | 7 [1] | SK0 | stan nadajnika = SK0 + 2·SK1 (00 = normalnie, 10 = wyłączenie 1 dzień, 01 = tydzień, 11 = > tydzień) | ✓ | ✓ | ✓ |
| 63 | 7 [0] | SK1 | j.w. | **✗** | ✓ | ✓ |
| 64–87 | 8–10 | ECC | 6 nibli parzystości RS, starszy nibel bajtu pierwszy | (parzystość) | — | — |
| 88–95 | 11 | CRC | CRC-8 | — | — | — |

Na przykładzie prawdziwej ramki (2024-08-07 16:36:30 UTC, TZ = +2) wygląda to tak: `55 55 60 AD F1 30 60 0B 0C B2 09 37`.
Odwrócenie scramblingu bajtów 3…7 daje `A7 B6 65 2D 20`, czyli N = 258787930, a 3·N + 946684800 = 1723048590 (Unix).
Bajt `0x20` oznacza TZ0 = 0, TZ1 = 1 (+2 h), a pozostałe flagi są zerowe.

### 3.4 Kolejność operacji

**Nadajnik (i nasz koder/syntezator):**
1. Złożyć bity 0…63 jawnie (SYNC, MARKER, 101, S, TZ, LS, LSS, TZC, SK).
2. **Scramble**: bajty 3…7 XOR `0A 47 55 4D 2B`.
3. **RS**: z bitów 27…62 (po scramblingu) wziąć 9 nibli i policzyć 6 nibli parzystości, które trafiają do bajtów 8…10.
4. **CRC-8** z bajtów 3…7 (po scramblingu) zapisać do bajtu 11.
5. Nadać 96 bitów, MSB-first, od bajtu 0.

**Odbiornik (decyzja projektowa, uzasadnienie w §3.9):**
1. Synchronizacja na `0x5555`, potem sprawdzenie, czy bajt 2 = 0x60. Inne wartości oznaczają „ramkę obcą” (licznik + linia diag), bez dalszego przetwarzania.
2. **Sprawdzenie stałych**: bity 24…26 = `101`, inaczej BAD_STATIC. Przy okazji wyłapuje to ramki zanegowane po zgubionym przejściu w detekcji różnicowej.
3. **Dekodowanie RS** na bajtach w postaci z eteru (scramblowanych). Ponad 3 błędne symbole lub dekoder bez rozwiązania oznaczają BAD_RS.
4. **CRC** na bajtach 3…7 (scramblowanych, po korekcji RS). Jeśli się nie zgadza, odwrócić SK1 (bit 63) i sprawdzić ponownie.
   Zgodność po odwróceniu daje status OK_SK1, a brak zgodności BAD_CRC.
5. **Deskrambling** bajtów 3…7 i rozpakowanie pól.
6. **Sanity-check względem RTC** (§4.4) w aplikacji, nie w bibliotece ramki.

### 3.5 CRC-8 [zweryfikowane na 34 + 2 ramkach z eteru]

- Wielomian **0x07** (x⁸ + x² + x + 1), init **0x00**, bez odbicia (refin = refout = false), xorout **0x00**.
  W katalogu reveng to „CRC-8/SMBUS”; wartość kontrolna dla `"123456789"` to **0xF4**.
- Dane wejściowe: bajty **3, 4, 5, 6, 7** w kolejności rosnącej, w postaci **po scramblingu** (dokładnie tak, jak przyszły z eteru). Wynik idzie do bajtu 11.
- Zgodność źródeł: sp5wwp `CRC8(0x07, 0x00, &raw[3], 5)` po bajtach scramblowanych; sp6hfe `CRC8_POLYNOMIAL 0x07`, `CRC8_INIT_VALUE 0x00` przed deskramblingiem;
  Sadowski: „CRC-8 CCITT, x⁸+x²+x+1, initial state all 0”. Wszystkie trzy się zgadzają.

### 3.6 Reed-Solomon RS(15,9) [zweryfikowane na ramkach z eteru, trzy równoważne sformułowania]

- Ciało GF(2⁴), wielomian pierwotny **x⁴ + x + 1** (0x13, „19”), element pierwotny α = 2 (x).
- n = 15, k = 9, 2t = 6, t = 3 symbole.
- Słowo kodowe w **kolejności eterowej** to c[0…14] (nible):
  - c[0] = bity 27…30 (S0…S3), c[1] = bity 31…34, …, c[8] = bity 59…62 (LS, LSS, TZC, SK0);
  - c[9] = starszy nibel bajtu 8, c[10] = młodszy nibel bajtu 8, …, c[14] = młodszy nibel bajtu 10.
  - Bity 24…26 (`101`) i bit 63 (SK1) są poza słowem kodowym.
- Trzy sformułowania tego samego kodu. Dowód numeryczny: identyczna parzystość dla 200 losowych wektorów danych (kod jest liniowy, więc to dowód).
  Wszystkie trzy dają zerowe syndromy na prawdziwych ramkach:
  1. **(definicja do implementacji)** Σₖ c[k]·α^(i·k) = 0 dla i = 1…6. Nibel eterowy k jest współczynnikiem przy xᵏ, a pierwiastki generatora to α¹…α⁶.
  2. **Kodowanie systematyczne** (konwencja sp6hfe, kompatybilna z typowymi bibliotekami, np. Python `reedsolo` z `c_exp=4, prim=0x13, fcr=1, generator=2`):
     wiadomość w kolejności „od najwyższej potęgi” to [c[8], c[7], …, c[0]], a parzystość z biblioteki [p5…p0] mapuje się na c[14], c[13], …, c[9].
     Innymi słowy, c[0] jest współczynnikiem x⁶, c[8] x¹⁴, c[9] x⁰, c[14] x⁵, a g(x) = Π(x − αⁱ) dla i = 1…6.
  3. **Konwencja Sadowskiego**: nibel eterowy k jest współczynnikiem x^(14−k), pierwiastki α⁹…α¹⁴ („initial root 9”).
- RS liczony jest na bitach **po scramblingu**. Syndromy dla bitów zdeskramblowanych są niezerowe na wszystkich ramkach.
- Właściwość ważna dla odbiornika: słowo złożone z samych 0xF jest słowem kodowym, więc **dopełnienie słowa kodowego też jest słowem kodowym**.
  Ramka zanegowana od pewnego miejsca (zgubione przejście w detekcji różnicowej) może przejść RS. Łapie ją dopiero CRC albo kontrola `101`.
  Obserwowane w eterze: ramka z 2026 r. w 1018 s nagrania, `55 55 60 DD E0 89 3C 74 CD EF A7 0D`: syndromy zerowe, CRC zły, znacznik `110`.
- Dekoder: Berlekamp-Massey + Chien + Forney, albo przeszukiwanie (15 pozycji, t ≤ 3). Ma zwracać liczbę poprawionych symboli lub −1.

### 3.7 Epoka czasu i pola pomocnicze

- t_UTC = 946684800 + 3·N [s Unix], N = S0…S29 (30 bitów, S0 = MSB). Zakres: do 2102-01. Czas jest w skali **POSIX** (bez sekund przestępnych).
  Ramki leżą na siatce 3 s od pełnej minuty UTC, a zdekodowane czasy z nagrań mają sekundy ≡ 0 mod 3 zgodne z UTC (:30, :03, :42).
  Gdyby licznik obejmował sekundy przestępne (+5 od 2000), siatka byłaby przesunięta. **[zweryfikowane pośrednio]**
- Czas jest **UTC(PL)**. Offset lokalny TZ służy tylko do wyświetlania: RMC zawsze podaje UTC.
- Sekunda przestępna: LS = 1 przez kilka dni przed 1.01, 1.04, 1.07 lub 1.10 o 00:00 UTC. Przy LSS = 0 zegar odbiornika wstawia 23:59:60,
  przy LSS = 1 pomija 23:59:59. Ponieważ N jest w skali POSIX, następne ramki „przeskoczą” o 1 s.
  Sanity-check musi to oczekiwać i nie odrzucać (scenariusz S13).
- TZC i SK: tylko informacyjnie (linia diag).

### 3.8 Chwila 1PPS

- **t0** to początek rampy pierwszego bitu preambuły (przejście idle → „0”), czyli chwila rozpoczęcia nadawania ramki.
- **Znacznik czasu odnosi się do t0**: t_UTC(t0) = 946684800 + 3·N. **[zweryfikowane źródłowo]** Sadowski 2025: „the start of the symbol ‘0’ in this sequence
  is delayed by exactly 0.5 second from the nominal transmission time of the packet, indicated by the timestamp … the timestamp data refer to the start of the entire message transmission”.
  Zgodne z PDF GUM: „w każdym slocie transmisja rozpoczyna się od początku sekundy”, a bit 25 zaczyna się o t0 + 25·20 ms = t0 + 0,5 s.
- **[otwarte]** Nieokreślone jest, czy „początek symbolu” to początek rampy, czy przejście przez półgłębokość (różnica 9,5 ms; Sadowski przyjmuje początek rampy).
  Do tego dochodzi stałe opóźnienie toru nadawczego. **Decyzja**: t0 = początek rampy, a w konfiguracji jest stała `ECZAS_T0_OFFSET_US` (domyślnie 0).
  Linia diag zawsze podaje surowe t0, więc kalibracja nie wymaga zmiany kodu. Pomiar weryfikujący jest w §8.
- Estymacja t0: dopasowanie wzorca fazy preambuły (16 bitów, trójkąt o rampie 19 ms) do fazy w paśmie podstawowym, z interpolacją podpróbkową.
  Alternatywnie (Sadowski): średnia z położeń ekstremów fazy na końcach bitów 2…15 minus 20·k ms.
- 1PPS = t0 + k·1 s − (opóźnienie propagacji + opóźnienie analogowe + opóźnienie cyfrowe), §4.5.
  Propagacja falą przyziemną to 1 ms na ~300 km (Solec Kujawski–Warszawa ≈ 0,8 ms) i jest stałą konfiguracyjną.

### 3.9 Rozbieżności między dekoderami referencyjnymi i wybór

| Kwestia | sp5wwp/e-Czas (`main.c`) | sp6hfe/e-CzasPL (`DataDecoder.cpp`) | Wybór i powód |
|---|---|---|---|
| Kolejność | CRC → (gdy zły) RS → CRC | stałe pola → RS (zawsze) → CRC z próbą odwrócenia SK1 | **sp6hfe**. PDF GUM (opis odbiornika): „R-S correction is performed. Then, the correctness … is verified”. Najpierw RS, potem weryfikacja. Wynik jest ten sam, a kolejność sp6hfe pozwala odzyskać SK1. |
| Odzysk SK1 przez CRC | brak | tak | **tak**. Potwierdzone w eterze: ramka z 2026 r. w 925 s ma syndromy RS = 0, zły CRC, a po odwróceniu SK1 CRC się zgadza. |
| Kontrola `101` | brak (tylko 0x60) | tak | **tak**. PDF: bity stałe. Odrzuca też ramki zanegowane (§3.6). |
| Scrambling | XOR 5 bajtów (40 bitów) | opis: 37 bitów, kod: XOR 5 bajtów | równoważne (górne 3 bity 0x0A = 000) |
| Konwencja RS | rs-codes, wektor c[0…14] | `ReedSolomon<4,3>`, ten sam wektor | ten sam kod, sformułowania z §3.6 |
| TZ | dodaje TZ do znacznika (czas lokalny) | trzyma UTC i TZ osobno | **osobno**. RMC = UTC. |
| SK0/SK1 | nie dekoduje | dekoduje (tabela zgodna z PDF) | zgodnie z PDF: SK0 + 2·SK1 |
| Detekcja | różnicowa (FM-demod, przełączanie bitu przy impulsie) | różnicowa, histereza | **koherentna z referencją fazy idle + różnicowa jako zapas** (§4.3). Różnicowa propaguje błąd (negacja reszty ramki). |

Dekodery nie różnią się w żadnym parametrze kodu (CRC, RS, bit-order). Różnią się wyłącznie strategią przetwarzania.

### 3.10 Wektory testowe (do `ESP32/tests/vectors/`)

**A. Ramki z eteru, CRC poprawne bez korekcji** (bajty 0…11 hex; N; UTC = 946684800 + 3N):

```
# nagranie 224k_1836.wav (2024-08-07), TZ=+2, flagi 0
55 55 60 AD F1 30 60 0B 0C B2 09 37  N=258787930  2024-08-07T16:36:30Z
55 55 60 AD F1 30 0C 0B 89 AF 93 3E  N=258787970  2024-08-07T16:38:30Z
55 55 60 AD F1 30 06 0B 0D 53 82 BC  N=258787990  2024-08-07T16:39:30Z
# nagranie 224k_2102.wav (2026-08-13), TZ=+2, flagi 0
55 55 60 A2 1F 77 B7 8B 40 B5 24 6F  N=279987701
55 55 60 A2 1F 76 4C 0B 9B CA 58 0E  N=279987714
55 55 60 A2 1F 76 43 8B C1 7C D4 44  N=279987741
55 55 60 A2 1F 76 5D 8B 7D 5B E7 C5  N=279987745
55 55 60 A2 1F 76 5E 0B 3E 45 94 73  N=279987750
55 55 60 A2 1F 76 59 0B 8D C3 FB 18  N=279987752
55 55 60 A2 1F 76 6D 0B C1 9B FA B5  N=279987776
55 55 60 A2 1F 76 6B 8B 4B 3E 5D 42  N=279987789
55 55 60 A2 1F 76 67 0B 45 67 EB 37  N=279987796
55 55 60 A2 1F 76 66 8B 7C 44 23 AB  N=279987799
55 55 60 A2 1F 76 7F 0B 64 14 36 C8  N=279987812
55 55 60 A2 1F 76 0A 8B F9 59 B9 A2  N=279987855
55 55 60 A2 1F 76 11 0B 9B 34 17 EB  N=279987896
55 55 60 A2 1F 76 13 8B F6 F8 E5 48  N=279987901
55 55 60 A2 1F 76 2B 0B B4 F9 52 90  N=279987916
55 55 60 A2 1F 76 3F 8B 9B D3 39 1A  N=279987941
55 55 60 A2 1F 76 C8 0B 8F CF 81 EC  N=279987978
55 55 60 A2 1F 76 CB 8B CC D1 F2 5A  N=279987981
55 55 60 A2 1F 76 DD 8B 8E 37 6B 73  N=279988001
55 55 60 A2 1F 76 DF 0B E3 FB 99 D0  N=279988004
55 55 60 A2 1F 76 D9 0B 7E AF 77 AE  N=279988008
55 55 60 A2 1F 76 D8 0B 50 7D F6 BB  N=279988010
55 55 60 A2 1F 76 DB 8B 13 63 85 0D  N=279988013
55 55 60 A2 1F 76 D7 0B 1D 3A 33 78  N=279988020  2026-08-13T19:21:00Z
55 55 60 A2 1F 76 EF 0B 48 CA CD 29  N=279988036
55 55 60 A2 1F 76 EE 8B 71 E9 05 B5  N=279988039
55 55 60 A2 1F 76 E9 8B C2 6F 6A DE  N=279988041
55 55 60 A2 1F 76 EA 0B 81 71 19 68  N=279988046
55 55 60 A2 1F 76 EA 8B 96 80 50 E1  N=279988047
55 55 60 A2 1F 76 E1 8B 3C AE C0 76  N=279988057
55 55 60 A2 1F 76 E0 0B 05 8D 08 EA  N=279988058
```

**B. Ramki z eteru wymagające korekcji:**

```
# 1 błędny symbol RS (nibel c[5]) -> OK_RS, N=279987893 (2026-08-13T19:14:39Z)
in : 55 55 60 A2 1F 76 37 8B 11 91 B0 1C
out: 55 55 60 A2 1F 76 17 8B 11 91 B0 1C
# syndromy RS = 0, CRC zły, po odwróceniu SK1 -> OK_SK1, N=279987966 (2026-08-13T19:18:18Z)
in : 55 55 60 A2 1F 76 32 0B BB 58 0E 7D
out: 55 55 60 A2 1F 76 32 0A BB 58 0E 7D
# zanegowany ogon: syndromy RS = 0, znacznik 110 -> BAD_STATIC (nie może przejść)
in : 55 55 60 DD E0 89 3C 74 CD EF A7 0D
# znacznik 111 -> BAD_STATIC
in : 55 55 60 E2 1F 77 BD 8B C4 49 35 ED
```

**C. Syntetyczne (koder z §3.4; trzy ramki z A odtworzone przez ten koder bajt w bajt):**

```
2026-11-30T10:30:00Z TZ=1                      -> 55 55 60 A2 37 57 51 6B 17 77 DA C1
2000-01-01T00:00:00Z TZ=0                      -> 55 55 60 AA 47 55 4D 2B 21 D2 02 50
2026-03-27T12:00:03Z TZ=1 TZC=1                -> 55 55 60 A2 7E D2 ED EF 40 BD F2 11
2026-06-25T00:00:00Z TZ=2 LS=1 LSS=0 SK=2(01)  -> 55 55 60 A2 0A 67 4D 1A 6D 72 FF 8C
2099-12-31T23:59:57Z TZ=3 SK=3                 -> 55 55 60 B5 1E D6 72 C8 DB 7E FF 23
```

(SK = SK0 + 2·SK1, TZ = TZ0 + 2·TZ1.)

**D. NMEA** (sumy kontrolne policzone; pierwsza to dokładny zrzut z oryginalnego firmware):

```
$GPRMC,180315,A,5214.5098,N,02100.0504,E,0.00,000.0,250724,,E,A*09
$GPRMC,103002,A,5214.5098,N,02100.0504,E,0.00,000.0,301126,,E,A*06
$GPRMC,103002,V,5214.5098,N,02100.0504,E,0.00,000.0,301126,,E,N*1E
$GPRMC,,V,,,,,,,,,,N*53
```

**E. Nagrania WAV** (licencja repo sp5wwp: GPL-3.0, więc **nie kopiować do repo**). Pobierać skryptem z przypiętego commitu `4f3d0564888c879e0e62872e7712ecbb9eea8502`
do katalogu w `.gitignore`. Parametry:
- `224k_1836.wav`: 48 kHz, 258,7 s, nośna 1007,8 Hz, 4 ramki czasu.
- `224k_2102.wav`: 8 kHz, 1208,9 s, nośna 1004,15 Hz, 46 ramek czasu, 92 ramki 0x1F; zegar próbkowania nagrania ≈ −22 ppm.

Moja prosta detekcja różnicowa dała na nich 3/4 i 34+2/46 ramek poprawnych. **To dolna granica dla naszego demodulatora.**

---

## 4. Architektura softu

### 4.1 Warstwy i katalogi (wszystko nowe; istniejące pliki repo pozostają nietknięte)

```
ESP32/
  CMakeLists.txt                  # build hosta: core + app + host + tests (ctest)
  core/                           # C11, zero zależności, zero typów IDF; komponent IDF i biblioteka CMake jednocześnie
    include/eczas/{frame.h,rs.h,crc.h,demod.h,dsp.h,config.h}
    src/*.c
  app/                            # C11: walidacja, timekeeper, NMEA, diag, LED, PPS-scheduler; HAL jako struktura wskaźników
    include/eczas_app/{app.h,hal.h,timekeeper.h,nmea.h,diag.h}
    src/*.c
  host/                           # syntezator, WAV/PCM I/O, hal_host, main eczas-host
  tests/                          # testy jednostkowe + scenariusze; vectors/*.h
  tools/{fetch_samples.sh,ci_host.sh}
  firmware/                       # PlatformIO + ESP-IDF: platformio.ini, CMakeLists.txt, src/{main.c,hal_esp32_*.c}, sdkconfig.defaults
  hardware/                       # KiCad (schemat), generator, specyfikacja netlisty, README montażu
```

### 4.2 Platforma i język: decyzje

- **PlatformIO z `framework = espidf`** (ESP-IDF 5.x), nie Arduino. Uzasadnienie:
  1. Potrzebny jest sterownik `adc_continuous` (DMA) ze stałą częstotliwością próbkowania. W ESP-IDF 5.x jest pierwszoplanowy, a oficjalna platforma PlatformIO dla Arduino-ESP32 tkwi na 2.0.x (IDF 4.4).
  2. GPTimer z alarmem w ISR i LEDC z jawnym źródłem zegara APB (dokładny dzielnik całkowity, §5.4).
  3. Zadania FreeRTOS przypięte do rdzeni.
  4. `pio run` sam pobiera toolchain, co ułatwia odtworzenie buildu w CI i na maszynie hobbysty.
  Wersję platformy należy przypiąć (`platform = espressif32 @ <konkretna 6.x z IDF 5.x>`) i zapisać w README.
- Komponenty `core` i `app` są włączane do firmware przez `EXTRA_COMPONENT_DIRS` w `firmware/CMakeLists.txt`.
  Ich `CMakeLists.txt` są dwutrybowe: `if(ESP_PLATFORM) idf_component_register(...) else() add_library(...) endif()`.
- **Język: C11** dla core, app i host. Prosty, przenośny, wywoływalny z C++.
  Build hosta z flagami `-std=c11 -Wall -Wextra -Werror -O2` plus drugi wariant z `-fsanitize=address,undefined`.
- **Arytmetyka**: DSP w `float` (ESP32 ma sprzętowe FPU dla single precision; `double` jest emulowany).
  Czas w `int64_t` (µs albo próbki w Q16). `double` dozwolony tylko poza ścieżką gorącą (raz na ramkę lub sekundę).
- Testy: własny minimalny harness w C (makra `CHECK`), uruchamiany przez `ctest`. Bez zależności zewnętrznych.
- **Cel sprzętowy: ESP32 klasyczny (ESP32-DevKitC V4, ESP32-WROOM-32)**. Najtańszy i najpopularniejszy.
  ESP32-S3 jest kompatybilny przez HAL (lepszy ADC i niższe minimalne fs), ale nie jest celem pierwszym.

### 4.3 Łańcuch DSP (rdzeń; parametry w `config.h`, domyślne dla ESP32)

| Etap | Parametr domyślny | Uwagi |
|---|---|---|
| wejście | int16 PCM, fs_in = **40 000 Hz** (ESP32); host: dowolne fs_in = R·1000, R całkowite (8 k, 40 k, 48 k) | Klasyczny ESP32 w trybie ciągłym obsługuje 20 kHz…2 MHz (`SOC_ADC_SAMPLE_FREQ_THRES_LOW` = 20 kHz). 40 kHz odsuwa aliasy (§5.5). |
| usunięcie DC | IIR 1. rzędu, fc ≈ 5 Hz | — |
| NCO + mieszanie zespolone | f_IF nominalnie **988,70 Hz** (ESP32), 1000 Hz dla nagrań; ±60 Hz zakres akwizycji | tablica sin/cos lub rekurencja z renormalizacją |
| decymacja | CIC 4. rzędu, R = fs_in/1000 → **1 kHz zespolone** | tłumienie aliasów w ±50 Hz wokół k·1 kHz: > 100 dB dla R = 40 |
| LPF w paśmie podstawowym | FIR liniowofazowy, fc **60 Hz** (do strojenia w {40, 50, 60, 80, 100} na nagraniach), 63 odczepy @1 kHz | Odpowiednik BPF 200 Hz z oryginału. Sadowski: pasmo AM programu zaczyna się od ~100 Hz i używa 40 Hz. Opóźnienie grupowe znane dokładnie i kompensowane. |
| akwizycja nośnej | FLL (dyskryminator iloczynowy) aż do \|Δf\| < 0,5 Hz, potem PLL 2. rzędu, B_L ≈ 1 Hz, ζ = 0,707, **tylko w idle** | Nośna jest zawsze obecna (modulacja unipolarna, ≥1 s idle co 3 s). |
| detekcja preambuły | korelacja fazy z wzorcem trójkątnym 16 bitów (rampa 19 ms, D z estymacji) w oknie przesuwnym; próg na znormalizowanej korelacji; **niezależna od znaku** | Wyjście: t0 (Q16 próbek wejściowych), D (głębokość i znak), CNR. |
| decyzje koherentne | φ_k = faza na końcu bitu k (t0 + 20k + 19,5 ms, z kompensacją opóźnienia FIR) względem φ_ref; bit = \|φ_k − φ_ref\| < \|D\|/2 ? 1 : 0; φ_ref = faza idle ekstrapolowana przez PLL zamrożony przy wykryciu preambuły, dalej **decision-directed** (błąd = φ_k − φ_ref − d_k·D, B_L ≈ 0,3 Hz) | Brak propagacji błędu. |
| decyzje różnicowe (zapas) | Δφ_k = φ(koniec bitu k) − φ(koniec bitu k−1), przełączenie bitu, gdy \|Δφ_k\| > \|D\|/2, start w „1” | Jak dekodery referencyjne. Tryb `both`: najpierw ramka koherentna, a gdy nie przejdzie walidacji, różnicowa. |
| DCD | po wykryciu 0x5555 + 0x60 (≈ t0 + 0,48 s) do t0 + 1,92 s | zdarzenie do aplikacji |
| metryki | CNR w 100 Hz, rms fazy w idle, f_IF, min/max/rms ADC | do linii STS |

Koszt na ESP32: mieszanie i CIC przy 40 kS/s to ~0,5 MMAC/s, a FIR 63×2 przy 1 kS/s jest pomijalny. Całość < 2 % rdzenia przy 240 MHz.

### 4.4 Aplikacja: walidacja, sanity, zegar

- Biblioteka ramki zwraca status OK / OK_RS / OK_SK1 / NOT_TIME / BAD_STATIC / BAD_RS / BAD_CRC oraz pola i liczbę poprawionych symboli.
- **Sanity-check** (zgodnie z PDF GUM: „time shift / jump into the future”):
  - Przed pierwszym FIX potrzebne są **dwie** ramki OK*, dla których (T₂ − T₁) zgadza się z (t0₂ − t0₁) z dokładnością ±50 ms.
  - Po FIX każda nowa ramka OK* musi mieć \|T − RTC(t0)\| ≤ 50 ms. Inaczej trafia do statusu SANITY_REJECT.
    Krok zegara następuje dopiero po dwóch kolejnych spójnych ze sobą ramkach odrzuconych.
  - Wyjątek: oczekiwany skok ±1 s wokół zapowiedzianej sekundy przestępnej.
- **Timekeeper**: lokalna podstawa czasu to 64-bitowy licznik µs (GPTimer 1 MHz; na hoście licznik symulowany). Mapowanie local → UTC to offset + rate.
  - Aktualizacja z par (t0_local_skorygowane, T) ważoną regresją liniową w oknie 2 h.
  - Rate ograniczony do ±200 ppm. Przy \|błąd\| < 50 ms korekta slew (rozłożona), powyżej step.
- **FIX** = ostatnia ramka OK* nie starsza niż 24 h. Po 24 h FIX gaśnie, ale 1PPS i RMC lecą dalej. RMC ma wtedy status `V` i tryb `N` (decyzja, §8).

### 4.5 Wyjścia, piny, linie

**Piny ESP32-DevKitC V4** (układ złączy do zweryfikowania z dokumentacją Espressif):

| Funkcja | GPIO | Uwagi |
|---|---|---|
| wejście audio (ADC1_CH6) | **34** | tylko wejście, ADC1 (działa także przy WiFi; WiFi i BT i tak wyłączone) |
| LO do mieszacza (LEDC, HS timer, 1 bit, APB 80 MHz, dzielnik 177) | **18** | 225 988,70 Hz, 50 % |
| 1PPS (3,3 V CMOS, impuls 100 ms, zbocze narastające na sekundzie) | **23** | GPTimer alarm, zapis GPIO w ISR (IRAM) |
| NMEA TX (UART2, 115200 8N1 domyślnie; 9600/4800 w konfiguracji) | **17** | RX = GPIO16 (opcjonalnie) |
| diagnostyka (UART0, 115200 8N1) | 1/3 (USB DevKitu) | — |
| LED1 FRM (ramka OK) | **21** | — |
| LED2 DCD | **22** | — |
| LED3 FIX | **19** | — |
| LED4 PPS | **26** | kopia 1PPS |
| LED5 PWR | — | na stałe z 3V3 przez rezystor |

Unikać pinów strapping (0, 2, 5, 12, 15) i flash (6–11).

**LED-y** (znaczenia jak w PDF GUM, §6.4):
- LED1 FRM zapala się na zboczu najbliższej pełnej sekundy po walidacji ramki (OK*, sanity OK) i świeci 500 ms. Ramka kończy się o t0 + 1,92 s, więc zbocze wypada o t0 + 2 s.
- LED2 DCD świeci od rozpoznania znacznika 0x60 do końca ramki.
- LED3 FIX zgodnie z §4.4.
- LED4 PPS jest kopią wyjścia 1PPS.
- LED5 to zasilanie.

**1PPS:**
- Mapowanie numeru próbki ADC na lokalny µs: w callbacku zakończenia ramki DMA odczyt licznika GPTimer, potem regresja (jitter ISR zostaje uśredniony).
- t0_local (z rdzenia) minus D_total. D_total = opóźnienie cyfrowe (dokładne: CIC N(R−1)/2 próbek + FIR (L−1)/2 próbek @1 kHz)
  + analogowe (≈ 0,9 ms: obwód LC Q/(πf0) ≈ 85 µs + MFB 2Q/ω0 ≈ 0,82 ms, do kalibracji) + propagacja (konfiguracja) − `ECZAS_T0_OFFSET_US`.
- Alarm GPTimer na lokalną chwilę każdej sekundy UTC.

**NMEA**: `$` wysyłany ≤ 2 ms po zboczu 1PPS. Pole czasu to sekunda, która właśnie się zaczęła. Format (dokładnie jak oryginał):
`$GPRMC,hhmmss,A,5214.5098,N,02100.0504,E,0.00,000.0,ddmmyy,,E,A*CS\r\n`.
- Przed pierwszym FIX: `$GPRMC,,V,,,,,,,,,,N*53`.
- Po 24 h bez ramki: status `V`, tryb `N`.
- Pozycja i baud w konfiguracji.

**Linia diagnostyczna** (UART0, ASCII, pola rozdzielone przecinkami, `\r\n`):
- `STS,<utc ISO|->,<fix 0/1>,<wiek_ostatniej_ramki_s|->,<adc_min>,<adc_max>,<adc_rms>,<f_if_Hz.2>,<cnr_dB.1>,<faza_rms_deg.1>` co 1 s.
- `FRM,<t0_local_us>,<12 bajtów hex bez spacji, jak z eteru>,<status>,<rs_nerr>,<D_deg.1>,<det: C|D>,<utc ISO|->` po każdej wykrytej preambule (także 0x1F: status `OTHER1F`).
- `EVT,<tekst>`: zmiany stanu (FIX on/off, step zegara, leap).

Format jest celowo inny niż `$PGGUM` oryginału (pola tej linii nie są jednoznacznie udokumentowane).
`$PGGUM` może być opcją wyłączoną domyślnie.

### 4.6 Ograniczenia ADC ESP32 (klasyczny) i jak je obchodzimy

- Wyłącznie **ADC1** (GPIO32–39). ADC2 koliduje z WiFi. Zastosowanie: GPIO34.
- Tłumienie **ADC_ATTEN_DB_12** (dawniej DB_11): użyteczny zakres ~150–2450 mV. Na krańcach nieliniowość (poniżej ~150 mV i powyżej ~2,45 V).
  Polaryzacja 1,65 V, sygnał nominalnie 0,8 V p-p, maksymalnie ±0,8 V. (DB_6 to 150–1750 mV, DB_0 to 100–950 mV.)
- Efektywna rozdzielczość ~9–10 ENOB, szum surowy kilka LSB rms, znane błędy DNL i INL (do ~±10 LSB).
  Dla nas to nieistotne. Nieliniowość generuje harmoniczne 2 i 3 kHz, które odcina LPF, a fazy podstawowej nie zmienia.
  Zysk przetwarzania 40 kS/s → pasmo ±60 Hz to ≈ 22 dB. Przy 280 mV rms sygnału szum ADC jest > 55 dB poniżej.
- Tryb ciągły na klasycznym ESP32 idzie przez I2S0 i DMA. Rzeczywistą częstotliwość próbkowania trzeba **zmierzyć**
  (liczba próbek / µs GPTimer w 60 s). Odchyłka > 100 ppm od nominału oznacza fs jako parametr runtime z pomiaru.
  Pierwsze bufory po starcie odrzucić.
- Kalibracja eFuse (Vref) nie jest potrzebna: liczy się faza, a nie wolty. Min/max/rms w STS służą do ustawienia wzmocnienia potencjometrem.
- Zegar ADC i LEDC pochodzi z tego samego kwarcu 40 MHz (APB), więc LO i próbkowanie są koherentne.
  Błąd kwarcu ±10…20 ppm daje ±2…5 Hz przesunięcia IF, które śledzi FLL i PLL.

---

## 5. Front-end (wariant A, podstawowy: ferryt z modułu DCF + detektor iloczynowy na ESP32-LEDC)

### 5.1 Schemat blokowy

```
 [GŁOWICA ANTENOWA, 0,5–2 m od ESP32, kabel 3-żyłowy ekranowany: +5V / sygnał / GND=ekran]
  L1 (ferryt DCF, ~1,5 mH) ‖ C1 270p ‖ C2 39p ‖ CT1 5–30p   -> f0 = 225 kHz, Q ≈ 40–100
        |
  Q1 BF545A wtórnik źródłowy (Rs 2k2), ×0,85, Zout ≈ 0,3–0,5 kΩ  -> C5 100n -> kabel
 [PŁYTA GŁÓWNA]
  C10/R10 (100n/100k do VREF) -> U1A MCP6022 nieodwracający ×11 (fGBW 10 MHz -> fc ≈ 900 kHz)  = RF_AMP
                                -> U1B odwracający ×−1 wokół VREF                             = RF_INV
  U2 74HC4053 (sekcja a): ax=RF_AMP, ay=RF_INV, a=MIX_OUT, A=LO  -> mnożenie przez ±1 (prostokąt LO) = mieszacz odwracający polaryzację
  LO: ESP32 GPIO18 (LEDC 80 MHz/354 = 225 988,70 Hz) -> R15 100R -> U2.A
  U3A MCP6022 MFB pasmowo-przepustowy: f0 ≈ 993 Hz, Q ≈ 2,6, wzm. ≈ 10,5 (R17 3k9, R18 82k, R19 16k, C13=C14 10n)
  U3B nieodwracający, wzm. 1,47…23,7 (R23 4k7 do VREF, R24 2k2 + RV1 100k, C15 470p)
  R25 1k + C16 10n (fc 15,9 kHz) -> ESP32 GPIO34 (ADC1_CH6, DB_12), polaryzacja VREF = 1,65 V
 [ZASILANIE] 5 V z USB DevKitu -> FB1 -> +5V_F; LDO MCP1700-3302 -> +3V3A (tylko analog); VREF = dzielnik 10k/10k + 10µ‖100n;
             +5V_HEAD = +5V_F przez R20 47R + C22 100µ
```

### 5.2 Obwód antenowy: wartości, przykład, strojenie

- L1 trzeba **zmierzyć** po odlutowaniu od modułu, na jeden z dwóch sposobów:
  1. Miernik LCR przy 100 kHz.
  2. Rezonans z kondensatorem wzorcowym C0G 1 nF, generator przez 1 MΩ i oscyloskop: L = 1/((2πf_r)²·C).
- Pojemność całkowita: C_tot = 1/((2π·225 kHz)²·L). Pasożytnicze ≈ 10 pF: pojemność własna cewki ~5 pF, Ciss JFET ~3–5 pF, PCB ~2 pF.

| L (mH) | C_tot (pF) | C stały (C1+C2), przy trymerze w środku (~15 pF) i 10 pF pasożyt. |
|---|---|---|
| 1,0 | 500,4 | 475 (np. 470p + 4,7p) |
| 1,2 | 417,0 | 392 (390p) |
| **1,5** | **333,6** | **309 (270p + 39p)** |
| 1,8 | 278,0 | 253 (220p + 33p) |
| 2,2 | 227,4 | 202 (180p + 22p) |

- Przykład dla L = 1,5 mH: 270 + 39 + (5…30) + 10 = 324…349 pF, co daje **zakres strojenia 228,3…220,0 kHz**. Kondensatory wyłącznie C0G/NP0 albo mika, bo X7R dryfuje.
- Dobroć: przy Q = 60 rezystancja rezonansowa R_p = QωL = 127 kΩ, a pasmo f0/Q = 3,75 kHz. Opóźnienie grupowe Q/(πf0) = 85 µs, stałe w ±100 Hz.
  Szum termiczny √(4kTR_p) = 45 nV/√Hz, czyli 0,64 µV w 200 Hz. Pomijalny wobec sygnału (§5.7) i zakłóceń atmosferycznych.
- Strojenie: CT1 na maksimum `adc_rms` lub `cnr_dB` w linii STS. Alternatywnie oscyloskop na TP1 (RF_AMP) z widocznym 225 kHz.
- Orientacja: oś pręta **prostopadle** do kierunku na Solec Kujawski (wzdłuż osi jest minimum). Odległość ≥ 1 m od monitorów, zasilaczy impulsowych i lamp LED.
- Gotowa alternatywa głowicy: antena J-K-Kowalskiego (PCSK225-Antenna) z tym samym ferrytem, 270p + 56p + 6–25p, BF545A, zasilanie fantomowe po koncentryku.
  Wymaga wtedy zasilacza fantomowego na płycie głównej; ten wariant nie wchodzi do schematu.

### 5.3 Głowica i wzmacniacz RF

- **Q1 BF545A** (SOT-23; zamienniki THT: BF245A, J113) jako wtórnik źródłowy. G na gorący koniec obwodu (zimny do GND; cewka daje drogę DC bramki),
  D przez R2 100R do +5V_HEAD (C3 100n + C4 10µ), S przez R1 2k2 do GND.
  Przy BF545A (I_DSS 2–6,5 mA) daje to I_D ≈ 0,3–1 mA, V_S ≈ 0,5–2 V, g_m ≈ 1,5–3 mS, wzmocnienie g_m·R_S/(1 + g_m·R_S) = 0,77–0,87.
  Wyjście: C5 100n i R3 100k do GND, potem kabel.
- **U1A** (MCP6022, 10 MHz GBW, RRIO, 2,5–5,5 V, en ≈ 8,7 nV/√Hz): wejście C10 100n i R10 100k do VREF (fc = 16 Hz).
  Wzmocnienie 1 + R11/R12 = 1 + 10k/1k = **11** (20,8 dB). R12 przez C11 1µ do GND, co daje wzmocnienie DC = 1 i fc = 159 Hz.
  Pasmo 10 MHz/11 ≈ 900 kHz: na 225 kHz spadek < 0,3 dB, przesunięcie fazy stałe ~14° (bez znaczenia).
- **U1B**: odwracający ×−1 (R13 = R14 = 10k, wejście nieodwracające = VREF), wyjście RF_INV.

### 5.4 Mieszacz, LO, częstotliwość lustrzana, filtracja

- **Dlaczego nie dokładnie 224,000 kHz**: LEDC na klasycznym ESP32 dzieli APB 80 MHz przez dzielnik 10.8 (stałoprzecinkowy) razy 2^res.
  Dla 50 % wypełnienia przy res = 1 bit dzielnik dla 224 kHz wynosi 178,571. Część ułamkowa jest realizowana ditheringiem (okresy 178/179 taktów),
  co daje jitter 12,5 ns (≈ 1° przy 224 kHz) i okresowe prążki LO co ~1,75 kHz. Ich produkty mogą wpaść w okolice 1 kHz.
  Dokładne 224 kHz wymagałoby APLL + I2S, czyli kolizji z ADC-DMA na I2S0.
- **Decyzja: LO = 80 MHz / (2·177) = 225 988,70 Hz** (dzielnik całkowity, zero jittera ułamkowego). **IF = 988,70 Hz ≈ 1 kHz**, tak jak w oryginale.
  LO leży powyżej nośnej, więc widmo jest odwrócone (znak fazy), co demodulator ignoruje (§3.2).
  Opcja kompilacji: LO = 80 MHz/358 = 223 463,69 Hz (IF 1536,3 Hz).
  Pozostałe całkowite: /356 → IF 280,9 Hz (za nisko), /352 → IF 2272,7 Hz.
  Akceptacja w firmware: `ledc_get_freq()` == 225988 i dzielnik w rejestrze bez części ułamkowej.
- **Mieszacz**: 74HC4053 (3,3 V, R_on ~150–250 Ω przy obciążeniu 3,9 kΩ, czyli < 0,5 dB strat) przełącza wejście MFB między RF_AMP a RF_INV w rytmie LO.
  Efektywnie mnoży przez prostokąt ±1. Składowa użyteczna ma amplitudę (4/π)/2 = **0,637** (−3,9 dB). Nośna RF nie przecieka (prostokąt nie ma składowej stałej).
  Oba wejścia mają tę samą składową stałą VREF, więc przesłuch LO ogranicza się do szpilek ładunku przełączania.
  Nieużywane sekcje b i c oraz wejścia B, C, INH i VEE idą do GND.
- **Częstotliwość lustrzana**: f_img = LO + IF = **226,977 kHz**. To górna wstęga programu tej samej stacji przy 1,977 kHz audio.
  Mieszacz z prostokątem jest DSB, więc ta składowa ląduje na 988,7 Hz razem z nośną. Szacunek:
  - przy m_rms ≈ 0,3 moc jednej wstęgi to m²/4 = −16,5 dBc;
  - ~5 % (−13 dB) z niej przypada w ±50 Hz wokół 2 kHz, co daje ≈ −30 dBc w paśmie decyzji;
  - wynikowy szum fazy to σ ≈ 10^(−30/20)/√2 rad ≈ **1,3° rms** wobec marginesu decyzji 18°, a przy głośnych fragmentach (−15 dBc) ~7°.
  Wniosek: dopuszczalne. To główna przewaga SI4735 (tłumienie wstęgi przeciwnej).
  Zakłócenia od programu w ±60 Hz wokół nośnej (pasmo < 100 Hz audio) są DSB symetryczne, czyli AM, a nie PM, i limiter (atan2) je usuwa.
- **Harmoniczne LO**: 3·LO = 677,97 kHz (odpowiedź na RF 676,98 i 678,96 kHz; kanały MW 675 i 684 kHz trafiają poza IF), 5·LO = 1129,94 kHz (kanały 1125 i 1134 też poza IF).
  Dodatkowo obwód LC tłumi 3. harmoniczną o 44 dB, a konwersja n-tej harmonicznej ma 1/n.
- **Sąsiednie stacje LW** (o ile nadają; sprawdzić wodospadem): 198, 207, 216, 234, 252 kHz. Tłumienie obwodu LC przy Q = 60:
  207 kHz −20 dB, 216 kHz −14 dB, 234 kHz −13,6 dB, 252 kHz −22,7 dB.
  Po zmieszaniu leżą przy ≥ 8 kHz, a cyfrowy LPF 60 Hz je odcina.
- **Aliasing ADC** (fs = 40 kHz): na 988,7 Hz aliasuje się tylko produkt mieszania na 39,01 i 40,99 kHz, czyli RF 186,98 i 265,0 kHz (brak takich kanałów).
  Łączne tłumienie: LC ≥ 26 dB + MFB −40 dB względem szczytu + biegun U3B + R25/C16 −8 dB, razem > 80 dB.
  (Przy fs = 20 kHz aliasowałaby się stacja 207 kHz na 1,011 kHz, czyli 22 Hz od naszej nośnej. Dlatego **fs = 40 kHz**.)

### 5.5 Tor m.cz. i ADC

- **U3A MFB** (polaryzacja VREF): R17 3k9 (MIX_OUT → węzeł N1), C13 10n (N1 → wejście −), C14 10n (N1 → wyjście), R18 82k (wyjście → wejście −), R19 16k (N1 → VREF).
  - Obliczenia: f0 = 992,5 Hz, Q = 2,56, wzmocnienie w f0 ≈ 10,5 (przy 988,7 Hz: 10,51).
  - Pasmo −3 dB ≈ 800–1200 Hz. Opóźnienie grupowe 2Q/ω0 ≈ 0,82 ms (stałe, kompensowane).
  - Tłumienie względem 0 dB: 50 Hz −13,7 dB, 5 kHz −1,4 dB, 19 kHz −13,3 dB, 39 kHz −19,6 dB (względem szczytu +20,4 dB, czyli 34–40 dB mniej).
  - Kondensatory C0G lub foliowe (stabilność f0).
  - Wartości teoretyczne (Q = 2,5, H0 = 10): R1 = 3,98k, R2 = 79,6k, R3 = 15,9k. Użyto E24.
- **U3B**: wzmocnienie 1 + (R24 + RV1)/R23 = 1,47…23,7. C15 470p równolegle do gałęzi sprzężenia daje biegun 3,3…154 kHz.
  Wyjście AF_OUT idzie przez R25 1k na ADC_IN z C16 10n do GND (fc 15,9 kHz, zasobnik ładunku dla próbkowania SAR).
- Poziom docelowy: **0,8 V p-p (≈ 280 mV rms) na ADC**, ustawiany RV1 według `adc_min`/`adc_max` w STS (jak „STS: MAX/MIN” w oryginale).
- Silny sygnał (> ~100 dBµV/m, okolice nadajnika): wyjście U1A ograniczy się przy ±1,6 V. Należy zmniejszyć wzmocnienie RF (R11 → 0 Ω, ×1). Uwaga na schemacie.

### 5.6 Zasilanie

- 5 V z USB DevKitu (pin 5V) przez FB1 (koralik 600 Ω @100 MHz) do +5V_F, C20 100µ + C21 100n.
- U4 **MCP1700-3302E** (LDO 250 mA, SOT-23 lub TO-92) daje +3V3A (C23 1µ wejście, C24 1µ + C25 10µ wyjście). Analog **nie** korzysta z 3V3 ESP32.
- VREF: R21/R22 10k/10k z +3V3A, C26 10µ + C27 100n. Wejścia op-ampów nie pobierają prądu, więc bufor nie jest potrzebny.
- +5V_HEAD: R20 47R z +5V_F, C22 100µ. Prąd głowicy ~1 mA.
- Odsprzęganie: 100n przy każdym IC (C28 U1, C29 U2, C30 U3).

### 5.7 Poziomy oczekiwane

Założenia: pręt ~0,8 cm² przekroju, μ_rod ≈ 30, N ≈ 180 zwojów. Wysokość efektywna h_eff = 2πNAμ_rod/λ ≈ 1,9 mm (λ = 1333 m), Q = 60.

| Punkt | 70 dBµV/m (3,2 mV/m, słaby obszar) | 78 dBµV/m (7,9 mV/m, typowo w PL) | 90 dBµV/m (31,6 mV/m) |
|---|---|---|---|
| SEM indukowana | 6,0 µV | 15 µV | 60 µV |
| obwód LC (×Q) | 0,36 mV rms | 0,90 mV | 3,6 mV |
| wyjście głowicy (×0,85) | 0,31 mV | 0,77 mV | 3,0 mV |
| RF_AMP (×11) | 3,4 mV | 8,4 mV | 33 mV |
| IF po mieszaczu (×0,637) | 2,1 mV | 5,4 mV | 21 mV |
| po MFB (×10,5) | 22 mV | 56 mV | 222 mV |
| wymagane wzmocnienie U3B dla 280 mV rms | 12,7 | 5,0 | 1,26 |

Zakres RV1 (1,47…23,7) pokrywa ten przedział. Liczby antenowe są szacunkiem ±6 dB; poziom ustawia się według STS.

### 5.8 Lista elementów = specyfikacja netlisty dla schematu

Nazwy sieci są wiążące dla zadania KiCad. Numery pinów 74HC4053 według CD4053B (pinout zgodny):
ax = 12, ay = 13, a = 14, bx = 2, by = 1, b = 15, cx = 5, cy = 3, c = 4, INH = 6, VEE = 7, VSS = 8, C = 9, B = 10, A = 11, VDD = 16.
MCP6022: 1 = OUTA, 2 = −INA, 3 = +INA, 4 = VSS, 5 = +INB, 6 = −INB, 7 = OUTB, 8 = VDD.

**Arkusz HEAD (głowica)**

| Ref | Wartość | Połączenia |
|---|---|---|
| L1 | ferryt DCF ~1,5 mH | ANT_HOT, GND |
| C1 | 270p C0G | ANT_HOT, GND |
| C2 | 39p C0G (dobrać wg L, §5.2) | ANT_HOT, GND |
| CT1 | trymer 5–30p | ANT_HOT, GND |
| Q1 | BF545A | G = ANT_HOT, D = HEAD_VD, S = HEAD_SRC |
| R1 | 2k2 | HEAD_SRC, GND |
| R2 | 100R | +5V_HEAD, HEAD_VD |
| C3 | 100n | HEAD_VD, GND |
| C4 | 10µ | HEAD_VD, GND |
| C5 | 100n | HEAD_SRC, HEAD_OUT |
| R3 | 100k | HEAD_OUT, GND |
| J1 | złącze 3-pin | 1 = +5V_HEAD, 2 = HEAD_OUT, 3 = GND |

**Arkusz MAIN**

| Ref | Wartość | Połączenia |
|---|---|---|
| J2 | złącze 3-pin (kabel do J1) | 1 = +5V_HEAD, 2 = SIG_IN, 3 = GND |
| FB1 | koralik 600R@100MHz | +5V, +5V_F |
| C20 | 100µ/10V | +5V_F, GND |
| C21 | 100n | +5V_F, GND |
| R20 | 47R | +5V_F, +5V_HEAD |
| C22 | 100µ/10V | +5V_HEAD, GND |
| U4 | MCP1700-3302E | VIN = +5V_F, VOUT = +3V3A, GND |
| C23 | 1µ | +5V_F, GND |
| C24 | 1µ | +3V3A, GND |
| C25 | 10µ | +3V3A, GND |
| R21 | 10k | +3V3A, VREF |
| R22 | 10k | VREF, GND |
| C26 | 10µ | VREF, GND |
| C27 | 100n | VREF, GND |
| C10 | 100n | SIG_IN, U1A_INP |
| R10 | 100k | U1A_INP, VREF |
| U1 | MCP6022 | 3 = U1A_INP, 2 = U1A_INM, 1 = RF_AMP; 5 = VREF, 6 = U1B_INM, 7 = RF_INV; 8 = +3V3A, 4 = GND |
| R11 | 10k | RF_AMP, U1A_INM |
| R12 | 1k | U1A_INM, RF_G |
| C11 | 1µ | RF_G, GND |
| R13 | 10k | RF_AMP, U1B_INM |
| R14 | 10k | U1B_INM, RF_INV |
| C28 | 100n | +3V3A, GND |
| U2 | 74HC4053 | 12 = RF_AMP, 13 = RF_INV, 14 = MIX_OUT, 11 = LO; 1, 2, 3, 4, 5, 15, 9, 10, 6, 7, 8 = GND; 16 = +3V3A |
| C29 | 100n | +3V3A, GND |
| R15 | 100R | LO_ESP, LO |
| U3 | MCP6022 | 3 = VREF, 2 = BP_INM, 1 = BP_OUT; 5 = BP_OUT, 6 = U3B_INM, 7 = AF_OUT; 8 = +3V3A, 4 = GND |
| R17 | 3k9 | MIX_OUT, BP_N1 |
| R19 | 16k | BP_N1, VREF |
| C13 | 10n C0G/folia | BP_N1, BP_INM |
| C14 | 10n C0G/folia | BP_N1, BP_OUT |
| R18 | 82k | BP_OUT, BP_INM |
| R23 | 4k7 | U3B_INM, VREF |
| R24 | 2k2 | U3B_INM, AF_FB |
| RV1 | 100k trymer (reostat: 1 = AF_FB, 2 = AF_OUT, 3 = AF_OUT) | AF_FB, AF_OUT |
| C15 | 470p | U3B_INM, AF_OUT |
| C30 | 100n | +3V3A, GND |
| R25 | 1k | AF_OUT, ADC_IN |
| C16 | 10n | ADC_IN, GND |
| J3/J4 | 2× Conn_01x19 (ESP32-DevKitC V4) | 5V = +5V, GND = GND, 3V3 = +3V3D, IO34 = ADC_IN, IO18 = LO_ESP, IO23 = PPS_ESP, IO17 = NMEA_TX, IO16 = NMEA_RX, IO21 = LED_FRM, IO22 = LED_DCD, IO19 = LED_FIX, IO26 = LED_PPS; pozostałe NC |
| R26 | 100R | PPS_ESP, PPS_OUT |
| J5 | złącze 4-pin (wyjście, odpowiednik SV2) | 1 = GND, 2 = NMEA_TX, 3 = PPS_OUT, 4 = NMEA_RX |
| D1 + R30 | LED pomarańczowa + 470R | LED_FRM → R30 → D1 → GND |
| D2 + R31 | LED niebieska + 100R | LED_DCD → R31 → D2 → GND |
| D3 + R32 | LED zielona + 470R | LED_FIX → R32 → D3 → GND |
| D4 + R33 | LED żółta + 470R | LED_PPS → R33 → D4 → GND |
| D5 + R34 | LED czerwona + 1k | +3V3D → R34 → D5 → GND |
| TP1…TP4 | punkty pomiarowe | RF_AMP, LO, AF_OUT, GND |

Kolory diod jak u J-K-Kowalskiego (DCD niebieska, FIX zielona, PPS żółta, FRM pomarańczowa).

### 5.9 Czy layout PCB jest wymagany? Reguły na schemacie

Nie. Częstotliwości są niskie (225 kHz na odcinku głowica–mieszacz, potem ~1 kHz), a najwrażliwszy element (obwód LC + JFET) leży w osobnej głowicy.
Montaż na płytce uniwersalnej lub prostej dwustronnej jest wystarczający. Schemat **musi** jednak nieść notatki:

1. Głowica ≥ 0,5 m od ESP32 i zasilaczy, kabel ekranowany 3-żyłowy, ekran = GND po obu stronach.
2. Ciągła masa (strona dolna lub szyna). Gwiazda mas analogowej przy U4. Prąd LED-ów i ESP32 nie płynie przez masę U1–U3.
3. Ścieżka LO (GPIO18 → R15 → U2.11) najkrótsza, z dala od U1 i SIG_IN. R15 przy ESP32.
4. Każdy IC ma 100n najbliżej pinów zasilania. VREF odsprzęgnięty przy U1 i U3.
5. C1, C2, C13, C14 w C0G/NP0 (lub folia/mika).
6. WiFi i BT w ESP32 wyłączone w firmware (żadnych impulsów TX w pobliżu toru).
7. Przy > 100 dBµV/m: R11 = 0 Ω.
8. Pręt prostopadle do kierunku na Solec Kujawski. Żadnych metalowych elementów wzdłuż pręta.

### 5.10 Ocena wariantu A i wariant B (fallback: blok SI4735)

**Ocena.** Wariant A jest **sensowny** dla Polski (≥ 70 dBµV/m), ale mniej odporny niż SI4735:

| Cecha | A (ferryt + 74HC4053 + LEDC) | B (SI4735-D60, jak oryginał) |
|---|---|---|
| tłumienie lustra (program przy 2 kHz) | brak (DSB), szacunkowo 1–7° szumu fazy | filtr SSB, kilkadziesiąt dB |
| AGC | brak (ręczny RV1; faza jest niewrażliwa na amplitudę) | jest |
| ryzyko zakłóceń od ESP32 | średnie (głowica zdalna) | podobne |
| części | ~45 tanich, ogólnodostępnych | SI4735-D60 (dostępność zmienna), kwarc 32,768 kHz, **patch SSB** do załadowania przez I2C |
| licencje | brak problemów | patch SSB to blob Silicon Labs rozpowszechniany w bibliotece PU2CLR (status licencji niejasny) |
| sprawdzony w eterze | nie (tor obliczony) | tak (GUM, J-K-Kowalski) |

**Zdanie wprost:** jeśli celem jest niezawodny wzorzec czasu poza dobrym zasięgiem albo w zakłóconym otoczeniu, blok SI4735 jest pewniejszy.
Na zlecenie użytkownika schemat podstawowy to jednak **wariant A**, a B pozostaje nazwanym planem awaryjnym.

**Wariant B (opis do ewentualnego zadania T08):**
- SI4735-D60 jak w `KiCAD/1.0`: Y1 32,768 kHz, C 22p, LOUT przez C 4µ7 do stopnia U3B (pominąć MIX i MFB albo zostawić MFB).
- I2C z ESP32: SDA GPIO32, SCL GPIO33, RST GPIO25.
- Zasilanie 3V3A.
- Firmware: inicjalizacja AM/LW, załadowanie patcha SSB, tryb USB, BFO 224 kHz, AVC.
- Rdzeń DSP bez zmian (IF 1000 Hz, fs 40 kHz).

---

## 6. Narzędzie testowe (host): `eczas-host`

Jedna binarka, cztery podkomendy, zero zależności poza libc i libm (+ `openpty` z libutil dla `--pty`).

1. `synth`: syntezator sygnału audio po mieszaczu.
   - **Model:** zespolona obwiednia nośnej z fazą wg §3.2, potem model toru odbiorczego `--rx-model dsb|ssb`
     (dsb = nasz mieszacz z lustrem programu; ssb = SI4735), potem rzeczywisty sygnał przy IF, potem kwantyzacja do int16.
   - **Opcje:**
     - `--fs` (8000/40000/48000), `--if` (988.7), `--start 2026-11-30T10:30:00Z`, `--duration`.
     - `--slots` (deterministyczny lub losowy rozkład ramek czasu ≥ 1/min + wabiki 0x1F), `--depth 36`, `--ramp-ms 19`.
     - `--cnr-db` (C/N w 100 Hz), `--am-rms 0.2` (program, pasmo 100–4500 Hz), `--dcc-db 6.4` (dynamiczna regulacja nośnej, τ ~0,1–1 s).
     - `--image-dbc -30` (dla dsb), `--freq-offset-hz`, `--freq-drift-hz-per-s`, `--clock-ppm` (zegar próbkowania), `--delay-us` (propagacja + analog).
     - `--bit-slip F:B` (przesunięcie o pół bitu od bitu B ramki F), `--bad-crc F`, `--flip F:bits`, `--rs-errors F:n`, `--invert-phase`,
       `--preamble-680c`, `--tx-off a..b`, `--leap`, `--seed`.
   - Wyjście WAV (PCM16 mono) lub raw S16LE. Do tego plik `.truth.jsonl` z prawdą: t0 każdej ramki w próbkach, bajty, UTC, chwile każdej sekundy UTC w próbkach.
2. `decode -i plik.wav|raw|- [--fs] [--if] [--mode coherent|differential|both]`: wypisuje linie `FRM,…` oraz `TIME,…` (JSON lines przy `--json`).
3. `selftest [--quick]`: uruchamia macierz scenariuszy S1–S15 (§7) na syntezie w pamięci i porównuje z prawdą. Tabela wyników, kod wyjścia 0 lub 1.
4. `board --source synth:…|wav:…|stdin [--realtime] [--pty] [--nmea-out plik] [--diag-out plik]`: **zastępuje płytkę**.
   - Uruchamia dokładnie tę samą aplikację (`ESP32/app`) z `hal_host`.
   - Linie NMEA i diag są identyczne z ESP32. Zdarzenia 1PPS i LED idą jako `PPS,<próbka>,<utc>` / `LED,<n>,<0|1>,<próbka>`.
   - `--realtime` taktuje zegarem systemowym i bieżącym UTC (syntezuje „dzisiejsze” ramki).
   - `--pty` tworzy pseudo-terminal z NMEA, który można podać gpsd lub chrony jako „GPS”.

---

## 7. Kryteria zaliczenia (Definition of Done całości)

Build i jakość:
- `tools/ci_host.sh` buduje host (Release i ASan/UBSan), uruchamia `ctest` (wszystko zielone) i `eczas-host selftest` (wszystko PASS). Czas < 5 min na 1 rdzeniu.
- `cd ESP32/firmware && pio run -e esp32dev` przechodzi. Kod własny kompiluje się z `-Werror`.
- `core/` i `app/` nie zawierają `#include` z ESP-IDF ani FreeRTOS (test grep w CI).

Protokół (T01):
- Koder odtwarza wektory A, B(out) i C bajt w bajt. Dekoder: wszystkie A dają OK z poprawnym N, B daje dokładnie podane statusy.
- RS: wszystkie wzorce 1 i 2 błędnych symboli (15·15 + C(15,2)·15² = 23 850) na 3 ramkach A są poprawiane.
  10 000 losowych wzorców 3 symboli jest poprawianych.
  Przy 4–6 błędnych symbolach (10 000 prób) liczba fałszywych akceptacji po CRC wynosi ≤ 0,3 % (teoria ≈ 0,04 %).
- CRC: `"123456789"` daje 0xF4.

Scenariusze `selftest` (domyślnie fs = 8 kHz dla szybkości, S1 także przy 40 kHz; IF = 988,7 Hz; ≥ 30 ramek czasu na scenariusz):

| Id | Warunki | Kryterium |
|---|---|---|
| S1 | czysty, CNR 30 dB, wabiki 0x1F | 100 % ramek czasu OK, 0 fałszywych, 1PPS \|błąd\| ≤ 1 ms od 2. ramki |
| S2 | CNR 15 dB, AM 0,2, image −30 dBc | ≥ 99 % OK (koherentny), ≥ 95 % (różnicowy) |
| S3 | CNR 10 dB | ≥ 80 % OK (koherentny), 0 fałszywych czasów w aplikacji |
| S4 | AM 0,3 + DCC skoki 0/−6,4 dB, CNR 20 dB | ≥ 99 % |
| S5 | offset IF ±30 Hz, dryf 0,1 Hz/s | ≥ 99 % |
| S6 | zegar próbkowania ±50 ppm, opóźnienie 1,2 ms skompensowane w konfiguracji | 1PPS \|błąd\| ≤ 1 ms (95 %) i ≤ 2 ms (max) po zbieżności; holdover 1 h po ≥ 30 min dyscypliny: ≤ 10 ms |
| S7 | bit-slip w połowie ramki | ramka odrzucona, następna OK, 0 fałszywych |
| S8 | zły CRC / odwrócony tylko SK1 | odpowiednio BAD_CRC / OK_SK1 |
| S9 | 1–3 / 4–6 błędnych symboli RS w ramce | OK_RS / odrzucone (aplikacja: 0 błędnych kroków zegara) |
| S10 | D = 32,4° i 39,6°; rampa 1, 10, 19 ms; CNR 20 dB | ≥ 99 % |
| S11 | z preambułą 0x680C | jak S1 |
| S12 | przerwa nadajnika 2 h / 25 h (czas przyspieszony) | FIX trwa / gaśnie po 24 h ± 1 s; RMC `V` po 24 h; 1PPS bez przerwy |
| S13 | sekunda przestępna (LS = 1, LSS = 0) | 23:59:60 w RMC, brak SANITY_REJECT po skoku |
| S14 | odwrócony znak fazy (`--invert-phase`) | jak S1 |
| S15 | nagrania WAV (jeśli pobrane) | 2102: ≥ 36/46 ramek czasu OK, 1836: ≥ 3/4; 0 ramek z (3N − t_nagr) odbiegającym od mediany o > 0,1 s |

NMEA i diag:
- Formaty z §4.5 porównywane jako stringi z wektorami D.
- W trybie `board` `$` zaczyna się ≤ 2 ms (w czasie próbek) po zdarzeniu PPS.

Sprzęt (T07):
- `kicad-cli sch erc` daje 0 błędów (ostrzeżenia uzasadnione w README).
- Wyeksportowana netlista jest zgodna ze specyfikacją §5.8 (skrypt porównujący daje 0 różnic).
- BOM CSV i PDF schematu w repo.

Na sprzęcie (poza tym środowiskiem, checklista w README):
- Pomiar L i strojenie. STS pokazuje CNR > 20 dB. Ramki OK.
- Pomiar fs ADC. Porównanie 1PPS z GPS PPS (§8).

---

## 8. Ryzyka i otwarte kwestie

| # | Ryzyko / kwestia | Wpływ | Środek zaradczy |
|---|---|---|---|
| R1 | Absolutne odniesienie t0 (początek rampy vs półgłębokość, ±9,5 ms) i stałe opóźnienia toru nadawczego | błąd 1PPS do ~10 ms | `ECZAS_T0_OFFSET_US` w konfiguracji. **Pomiar**: 1PPS z ESP32 i z odbiornika GPS na dwóch kanałach oscyloskopu lub analizatora logicznego przez ≥ 1 h; średnia różnica to korekta. Bez GPS: NTP na PC (±5 ms) wystarczy do wykrycia błędów ≥ 10 ms. |
| R2 | Zakłócenia od ESP32, zasilaczy, LED na 225 kHz | utrata odbioru | głowica zdalna, WiFi/BT off, LDO dla analogu, STS pokazuje CNR |
| R3 | Lustro DSB (program przy ~2 kHz) | szum fazy 1–7° | margines 18°, RS, decyzje koherentne; w razie problemów wariant B |
| R4 | GUM zmieni głębokość, rampę lub prędkość („may be changed”) | błędne decyzje | estymacja D z preambuły, wzorzec z parametrem rampy, testy S10. Prędkość 50 bit/s jest w konfiguracji. |
| R5 | Rzeczywiste fs ADC klasycznego ESP32 ≠ nominał | dryf czasu | pomiar fs w runtime, regresja próbka → µs |
| R6 | L cewki inna niż 1,5 mH | brak rezonansu | tabela §5.2, trymer, pomiar przed montażem |
| R7 | Ramki zanegowane przechodzą RS | fałszywy czas | kontrola `101` + CRC + sanity (dwie spójne ramki) |
| R8 | Sekundy przestępne i DST | fałszywe odrzucenia | S13; DST nie dotyczy RMC (UTC) |
| R9 | Przerwy nadajnika (~20 h rocznie, 2 tygodnie co 5 lat) | utrata FIX | holdover 24 h. Dyscyplina rate daje dryf ~0,1–1 ppm (temperatura), czyli 9–86 ms na 24 h. To zgodne z zastrzeżeniem GUM. |
| R10 | Licencje: nagrania sp5wwp na GPL-3.0, patch SSB SI4735 | — | nagrania tylko pobierane, nie commitowane; kod referencyjny nie jest kopiowany (implementacja własna z opisu); patch SSB tylko w wariancie B, pobierany przez użytkownika |
| R11 | Brak KiCad i `kicad-cli` w środowisku agenta | brak ERC | zadanie T07 instaluje KiCad ≥ 8 (PPA). Plik w formacie KiCad 8 (wersja 20231120, jak `KiCAD/1.0`). |
| R12 | Brak sprzętu w CI | firmware nietestowany na żywo | maksimum logiki w `app`/`core` testowane na hoście; HAL cienki; checklista uruchomienia |
| R13 | Napisy na padach modułu i układ COB nieidentyfikowalne ze zdjęcia | — | bez znaczenia: z modułu używamy tylko cewki |
| R14 | 0x680C i „14 bajtów” z dokumentacji | pozorna niezgodność | dekoder ich nie wymaga i toleruje je (S11) |

**Decyzje domyślne podjęte w tym planie** (egzekutor nie pyta, tylko stosuje):
- ESP32 klasyczny, PlatformIO + ESP-IDF, C11.
- fs = 40 kHz, LO = 225 988,70 Hz (/354), IF = 988,70 Hz, LPF 60 Hz (do strojenia), demodulator `both` (koherentny + różnicowy).
- Kolejność RX: stałe → RS → CRC (+ SK1) → deskrambling → sanity.
- t0 = początek rampy bitu 0 = sekunda UTC znacznika; offset 0.
- RMC: UTC; przed FIX pusty `V`; po 24 h `V/N`. NMEA 115200 (jak oryginał).
- Piny wg §4.5. Wartości elementów wg §5.8.
- Wariant B tylko jako opcja.
- Brak PCB; jest schemat z notatkami.

---

## Errata / stan po realizacji

Stan po T01–T07. T08 (SI4735) nie został zrobiony. T09 nie obniża progów demodulatora i nie edytuje `ESP32/core/src/demod.c`, `dsp.c` ani `ESP32/tests/test_demod*.c`. `tools/ci_host.sh` dalej kończy się niezerowo, bo `demod_snr` i `demod_offsets` są czerwone; skrypt ich nie pomija.

Zgodne z planem: kolejność pól i operacji z §3 (scramble, RS(15,9), CRC-8, epoka `946684800 + 3·N`), formaty `STS` / `FRM` / `EVT` / `$GPRMC` i piny z §4.5, netlista z §5.8 (0 różnic). Kryteria §7, których demodulator nie trzyma, zostają przy oryginalnych progach jako DEFER albo jako czerwony ctest.

Rozbieżności zostawione albo opisane, nie „naprawione” w demodulatorze:

- LPF domyślnie 40 Hz, nie 60 Hz z §8. Przebieg {40, 50, 60, 80, 100} jest w `ESP32/NOTES.md` (T03). 40 Hz trzyma koherentne CNR 15 dB; 50 Hz spada z 60/60 do 59/60.
- Regresja timekeepera jest nieważona. §4.4 mówi „ważona” i nie podaje wag. Równe wagi to zwykłe najmniejsze kwadraty przy jednakowym szumie t0.
- `digital_delay_us` jest 0. Demodulator już odejmuje opóźnienie grupowe CIC+FIR (około 31 ms). Drugie odejmowanie przesunęłoby 1PPS do przodu.
- U3B przy rezystorach z §5.8 (R23 4k7, R24 2k2, RV1 100k) ma wzmocnienie `1 + (2,2 kΩ + 0…100 kΩ) / 4,7 kΩ = 1,47…22,7`, nie 23,7. Schemat trzyma te trzy elementy. Napis 23,7 jest cytatem z planu.
- `selftest` zwraca 0 (same PASS albo SKIP), 2 (jedynymi nie-PASS są wiersze DEFER przy progach z §7) albo 1. §6 mówi o kodzie 0 albo 1. DEFER: S2 różnicowy, S3 koherentny, S10 rampa 1 ms i 10 ms, S11.
- Pominięte `--am-rms`, `--dcc-db`, `--image-dbc` i `--cnr-db` zostawiają zakłócenie wyłączone. Liczby z §6 są wartością podanej flagi.
- Pętla 40 kHz w `eczas_demod_process` jest na `float` i nic nie alokuje. Krok 1 kHz używa `double` do indeksu próbki w każdej milisekundzie, częściej niż „raz na ramkę albo sekundę” z §4.2. Zostawione w `demod.c`. `double` syntezatora jest tylko na hoście.
- `ledc_get_freq` w ESP-IDF 5.5.3 zwraca 225989 przy dzielniku 177,0 (sprzętowo 225988,70 Hz). Firmware wypisuje EVT i nie woła `assert`.
- `firmware/src/no_wifi_stub.h` jest wciągany tylko do `wifi_default_ap.c`, bo IDF 5.5.3 kompiluje ten plik przy wyłączonym Wi-Fi. Nic nie woła `esp_wifi_init`.
- S6–S9 zaliczają się miękcej niż zdanie §7: slip sprawdzany na jednej ramce, zły CRC w trybie BOTH bywa `OK_RS` z dobrą sekundą, 4–6 symboli RS jest naprawiane, a ±50 ppm nie idzie 30 min przez demodulator. Progi nie są ruszone.
- W `demod.c` około linii 820 suma `st` jest liczona i nigdzie nie czytana. GCC z `-Werror` to przyjmuje, clang nie. Zostawione.
- Obraz firmware kopiuje `ECZAS_T0_OFFSET_US`, `ECZAS_ANALOG_DELAY_US` i `ECZAS_PROP_DELAY_US` z `core/include/eczas/config.h` (domyślnie 0). Wcześniej `main.c` wpisywał cztery zera po `eczas_app_config_init`, więc sama zmiana makra t0 nie wchodziła do obrazu. Analog i propagacja są tylko we firmware. Makro t0 wchodzi też do hosta przez `eczas_app_config_init`; selftest zakłada 0.

Horyzont liczników przy 40 kHz i roku 365,25 doby: `int64` mikrosekund do `2^63−1` to 292271 lat; indeks Q16 (`próbka · 65536`) to 111,49 lat. Oba są dłuższe niż rok. Szczegóły i tabela S1–S15 są w `ESP32/NOTES.md`, sekcja T09.

## Errata po Z01–Z08

Recenzja T10 (`doc/esp32-recenzja-opus.md`) jest wykonana. `tools/ci_host.sh` i pełny `selftest` wychodzą 0. Wierszy DEFER nie ma. Akapit T09 o czerwonych testach i miękkich S6–S9 opisuje stan sprzed tych zleceń.

- Z01: `adc_rms` jest liczone po odjęciu składowej stałej. Nieużywana suma `st` zniknęła, więc clang z `-Werror` przechodzi.
- Z02: siatka 3 s jest prostą dopasowaną, z okresem ściśniętym do ±300 ppm. Emisja jest przyczynowa. S6 idzie 30 min pełnym torem audio przy ±50 ppm.
- Z03: zdarzenia demodulatora idą statyczną kolejką z `dsp_task` do `app_task`.
- Z04: LO zalicza dzielnik `0xB100`, rozdzielczość 1 bit i zegar APB. `ledc_get_freq` równe 225989 zostaje w linii informacyjnej i nie daje `EVT,LO`.
- Z05: po wykryciu kandydata oceniany jest bank ramp 1, 10 i 19 ms, a start ramki bierze wyższy wzorzec 24-bitowy. `demod_offsets` jest zielony, w tym rampa 1 ms, 10 ms i `0x680C`.
- Z06: budżet naprawy to co najwyżej 4 (odwrócone bity + poślizgi + błędy RS). Rozpoznany `0x60`, który nie przechodzi, wychodzi jako `BAD_*`. S7, S8 i S9 są według planu. Na teście 900 s fałszywych czasów jest 0.
- Z07: detektor koherentny to max-log-MAP po trajektorii fazy. Progi: koherentnie 15 dB ≥ 99 %, 12 dB ≥ 80 %, 10 dB ≥ 20 %; różnicowo 20 dB ≥ 95 %; różnicowo 15 dB jest tylko wydrukiem. Próg 80 % przy 10 dB leży ponad idealnym detektorem z tym budżetem (około 44 %). Zmierzono 60/60, 48/60, 16/60 i 60/60.
- Z08: D5, R34 i sieć `+3V3D` usunięte. Pin 1 J3 jest NC. D1–D4 są opcjonalne. Lutowane jest 13 pinów elektrycznych i dwa skrajne piny mechaniczne.

Zostają z erraty T09: LPF 40 Hz, nieważona regresja, `digital_delay_us` równe 0, wzmocnienie U3B 1,47…22,7 oraz `no_wifi_stub.h`. T08 (SI4735) nie został zrobiony. Ze drzewa wypadły `KiCAD/`, `Eagle/`, `Firmware/` i `img/`. Zostały cztery PDF-y opisu ramki i odbiornika, bo ten plan się na nie powołuje.

Bez płytki zostają: t0 względem GPS 1PPS, opóźnienie analogowe, rzeczywiste fs ADC i CNR z eteru.
