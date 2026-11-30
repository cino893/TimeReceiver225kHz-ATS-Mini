# Recenzja T10 (Opus): odbiornik e-CzasPL na ESP32

Gałąź: `cursor/esp32-t10-review-f93a` (main po T09, T08 pominięte). Recenzent nie zmieniał kodu ani nie budował niczego od nowa. Wszystkie dodatkowe pomiary zrobiłem binarką `build/release/eczas-host` z T09 i biblioteką `build/release/core/libeczas_core.a`, a pliki tymczasowe leżały w `/tmp`. Metody są w załączniku na końcu.

---

## 1. Werdykt: poprawić

Protokół (CRC, RS, scrambling, kolejność z §3.4, epoka), aplikacja (FIX, sanity, timekeeper, NMEA, linie diag), narzędzie hosta i schemat (0 różnic z §5.8, ERC czyste) są w porządku i ich nie ruszam. Demodulator ma jednak dwie wady, które wyjdą na prawdziwej płytce i których żaden obecny test nie łapie.

Pierwsza wada: siatka 3 s zakłada dokładnie `3·fs_in` próbek na slot. Przy błędzie zegara próbkowania 10–20 ppm, normalnym dla kwarcu ESP32, po 15 minutach ginie około jednej trzeciej ramek, a raportowane t0 odjeżdża o 5–9 ms. S6 tego nie widzi, bo przez demodulator przechodzi tylko 24 s.

Druga wada: wyszukiwanie naprawy (chase plus około 3200 wzorców „poślizgu” w `diff_repair`) sprawia, że kodek przepuszcza fałszywe czasy. W trybie różnicowym przy CNR 12 dB wychodzi 27 złych czasów na 2 dobre. To ten sam mechanizm, który robi z S7, S8 i S9 wiersze miękkie.

Firmware ma wyścig między rdzeniami: callbacki aplikacji idą z `dsp_task` na rdzeniu 1, a `eczas_app_poll` na rdzeniu 0, i oba piszą stan timekeepera oraz plan impulsu 1PPS bez blokady.

Czerwone progi T03 rozstrzygam tak:
- Próg „koherentnie 80 % przy CNR 10 dB” jest fizycznie nieosiągalny: idealny detektor z pełną wiedzą o nośnej, t0 i D, z tym samym chase i RS, robi 68 %.
- Próg „różnicowo 95 % przy CNR 15 dB” przenoszę na 20 dB.
- Rampy 1 ms i 10 ms oraz `0x680C` to wady korelatora. Progi zostają, demodulator do poprawy.
- Detektor koherentny jest około 2 dB za idealnym, więc trzeba go poprawić.

Platforma zostaje: ESP32-DevKitC V4. Zlecenia Z01–Z08 poniżej, w kolejności wykonania.

---

## 2. Zlecenia dla Groka 4.7 extra high

Zasady wspólne dla każdego zlecenia:
- Jedno zlecenie to jedna sesja i commit z prefiksem `[T10-Zxx]`.
- Wpis w `ESP32/NOTES.md` w sekcji `T10-Zxx`: co, dlaczego, liczby przed i po.
- Żaden test zielony przed zleceniem nie może po nim zczerwienieć.
- Asercji się nie luzuje, poza tymi, które zlecenie wprost zmienia.
- `doc/esp32-*.md` zostają nietknięte. Erratę planu dopisuje dyrygent.

### Z01: dwie drobne poprawki w `demod.c` (clang, `adc_rms`)

- **Pliki:** `ESP32/core/src/demod.c`, `ESP32/tests/test_demod_stats.c` (nowy), `ESP32/tests/CMakeLists.txt`, `ESP32/tools/ci_host.sh`, `ESP32/README.md` (sekcja Host build), `ESP32/hardware/README.md` (akapit o strojeniu CT1), `ESP32/NOTES.md`.
- **Co jest nie tak:**
  1. W `refine_peak` (`demod.c:820`) suma `st` jest liczona i nigdy nie czytana. clang z `-Werror` (`-Wunused-but-set-variable`) odrzuca plik.
  2. `adc_rms` w `emit_stats` liczy RMS z próbki przed DC-blockiem (`d->adc_sq += xf * xf`). Na hoście PCM jest wycentrowane w zerze, więc nic nie widać. Na ESP32 HAL podaje surowe kody 0…4095 z biasem około 2048, więc `adc_rms` ≈ √(2048² + AC²). Przy docelowym poziomie 0,8 V p-p (około 140 kodów RMS) zmienia się o 0,2 %. Strojenie CT1 „na maksimum `adc_rms`”, które zaleca `hardware/README.md`, jest wtedy bezużyteczne.
- **Zmiana:**
  1. Usunąć `st`.
  2. Akumulować `adc_sq` z wartości po DC-blocku (`y`), czyli liczyć RMS składowej zmiennej. `adc_min` i `adc_max` zostają surowe.
  3. `ci_host.sh`: gdy w `PATH` jest clang, zbudować dodatkowo `build/clang` (Release, `-Werror`, bez ASan).
  4. Z README usunąć zastrzeżenie o clangu.
- **Test, który ma to złapać:**
  - Nowy ctest `demod_stats`: 3 s sygnału `2048 + 200·sin(2π·988,7·t)` przy 40 kHz w porcjach po 400 próbek. Każde `on_stats` poza pierwszym ma `adc_rms` w [134, 149] (AC RMS = 141,4), `adc_min` 1848 ± 4 i `adc_max` 2248 ± 4. Dziś wychodzi około 2053, więc test zawodzi.
  - `CC=clang cmake -S ESP32 -B ESP32/build/clang -DCMAKE_BUILD_TYPE=Release && cmake --build ESP32/build/clang` kończy się kodem 0.

### Z02: demodulator musi znieść błąd zegara próbkowania (siatka 3 s), S6 przez pełny tor audio

- **Pliki:** `ESP32/core/src/demod.c`, `ESP32/core/include/eczas/demod.h`, `ESP32/tests/test_demod_clock.c` (nowy), `ESP32/tests/test_demod_util.h`, `ESP32/tests/CMakeLists.txt`, `ESP32/host/scenarios.c` (S6), `ESP32/README.md` (Known limits), `ESP32/NOTES.md`.
- **Co jest nie tak:** `grid_push` i `emit_held` zastępują t0 każdej ramki średnią epoką siatki plus `slot·3·fs_in`, ze stałym nominalnym okresem i bez okna. `note_dec` i `dec_predict` trzymają epokę jako średnią z 16 ramek przy stałym okresie 3000 ms, z bramką 5 ms, a słaby szczyt jest „dosuwany” do tej epoki aż o 90 ms. Ramki przychodzą co 3,000 s UTC, a ADC liczy próbki z kwarcu ESP32, który ma ±10 ppm albo więcej. Siatka odjeżdża.
  - Mój pomiar: 900 s, 8 kHz, CNR 25 dB, seed 3, ramka w każdym slocie.

    | `--clock-ppm` | ramki czasu | \|t0 − prawda\| na końcu |
    | ---: | ---: | ---: |
    | 0 | 300/300 | max 0,058 ms |
    | +10 | 195/300 | 4,8 ms |
    | +20 | 200/300 | 9,0 ms |
    | −20 | 190/300 | 7,7 ms |
    | +50 | 187/300 | 21,4 ms |

  - Pierwsze zgubione ramki pojawiają się po 1–5 min. Zdanie z README („more than about 100 ppm is absorbed by that fit”) jest prawdziwe dla mapowania próbka → µs w HAL, ale nie dla demodulatora.
  - Dodatkowo testy demodulatora podają cały plik jednym wywołaniem, więc `emit_held` wstrzymuje ramkę do następnej i uśrednia ją z przyszłością. Firmware podaje porcje po 400 próbek i dostaje t0 tylko z przeszłości. Różnica jest dziś mała (max 0,058 ms przy całym pliku, 0,079 ms przy porcjach), ale testy nie mierzą tego, co zobaczy płytka.
- **Zmiana:**
  1. Siatka ma być prostą `n = epoka + slot·okres` dopasowaną najmniejszymi kwadratami po ostatnich ≤ 16 ramkach i ≤ 15 min. Okres startuje od `3·fs_in` i jest przycięty do ±300 ppm. To samo w dziedzinie 1 kHz dla `note_dec`, `dec_predict` i `resolve_candidates`: bramki i predykcja liczone względem dopasowanej prostej, nie stałego 3000.
  2. Raportowane t0 to własne `refine_t0` ramki, dopóki prosta ma mniej niż 3 punkty, potem wartość prostej w danym slocie. Nigdy średnia przy stałym okresie.
  3. Emisja przyczynowa: ramka wychodzi na końcu ramki albo na końcu bieżącej porcji, z dopasowaniem tylko z przeszłości. Wyjście nie może zależeć od podziału wejścia na porcje.
  4. S6 przepisać na pełny tor audio: 30 min przy ±50 ppm z `delay_us` 1200 i `analog_delay_us` 1200 przez `eczas_play_pcm` (ścieżka `board`), potem `tx_off` przez 1 h. Kryteria z §7 bez zmian: 1PPS ≤ 1 ms w 95 % i ≤ 2 ms max po zbieżności, holdover ≤ 10 ms. Usunąć ścieżkę `s6_clock` na indeksach syntezatora.
  5. W README poprawić zdanie o 100 ppm.
- **Test, który ma to złapać:**
  - Nowy ctest `demod_clock`: 8 kHz, 1800 s, CNR 30 dB, ramka w każdym slocie, porcje po 80 próbek (10 ms), `clock_ppm` ∈ {−200, −50, −20, 0, +20, +50, +200}. Dla każdego ≥ 99 % ramek czasu OK\* i max \|t0 − t0_prawda\| ≤ 0,2 ms od trzeciej ramki (próg `demod_clean`).
  - Ten sam test porównuje wyjście przy całym pliku i przy porcjach 80 próbek dla 0 i +50 ppm: identyczne bajty i identyczne `t0_q16`.
  - Selftest S6 jak w punkcie 4 (PASS dla obu znaków).
  - Dziś `demod_clock` zawodzi już przy ±20 ppm.

### Z03: firmware, wyścig między rdzeniami w aplikacji

- **Pliki:** `ESP32/firmware/src/main.c`, `ESP32/firmware/src/hal_esp32.c`, `ESP32/firmware/src/hal_esp32.h`, `ESP32/firmware/README.md`, `ESP32/NOTES.md`.
- **Co jest nie tak:** `main.c` podaje `eczas_app_on_dcd`, `eczas_app_on_frame` i `eczas_app_on_stats` jako callbacki `eczas_demod_init`, więc wykonują się w `dsp_task` na rdzeniu 1. Równolegle `app_task` na rdzeniu 0 woła `eczas_app_poll` i `eczas_app_next_event_us`. Obie strony modyfikują `app->tk` (`eczas_tk_apply` / `eczas_tk_service`) oraz `app->pulse_*` (`plan_pulse`, `emit_pulse`), bez blokady. Na 32-bitowym Xtensie `int64_t` zapisuje się dwoma rozkazami, więc odczyt bywa rozerwany i impuls 1PPS może zostać zaplanowany z pół-zaktualizowanego modelu. Plan T06 przewidywał zdarzenia w `app_task` przez kolejki. Host jest jednowątkowy i tego nie zobaczy.
- **Zmiana:**
  1. Statyczna kolejka FreeRTOS (`xQueueCreateStatic`) zdarzeń `{DCD, FRAME, STATS}` przekazywanych przez kopię (struktury z `demod.h`). Callbacki demodulatora w firmware tylko wrzucają do kolejki, bez czekania. Przepełnienie zwiększa licznik, raportowany jednym `EVT,evq drops N`.
  2. Jedynym wołającym `eczas_app_*` jest `app_task`. Zdarzenia z kolejki zdejmuje tylko wtedy, gdy `eczas_app_next_event_us − now ≥ 50 ms`, oraz zaraz po wysłaniu NMEA. Dzięki temu dekodowanie ramki i regresja timekeepera nie opóźniają zbocza 1PPS, które `app_task` uzbraja w `emit_pulse`, ani okna 2 ms dla `$`.
  3. Strażnik w wrapperach w `main.c`: jeśli `xTaskGetCurrentTaskHandle()` nie jest `app_task`, jednorazowe `EVT,app call off app_task`.
- **Test, który ma to złapać:**
  - `cd ESP32/firmware && pio run -e esp32dev`: SUCCESS, bez ostrzeżeń w `src/`.
  - `grep -n "eczas_app_on_\(frame\|dcd\|stats\)" ESP32/firmware/src/main.c` pokazuje wywołania wyłącznie w funkcji opróżniającej kolejkę w `app_task`, a nie argumenty `eczas_demod_init`.
  - `tools/ci_host.sh` bez regresji.
  - W `firmware/README.md` lista linii po starcie mówi, że `EVT,app call off app_task` i `EVT,evq drops` nie mogą się pojawić.

### Z04: firmware, kontrola LO na rejestrze zamiast `ledc_get_freq`

- **Pliki:** `ESP32/firmware/src/hal_esp32.c`, `ESP32/firmware/src/lo_check.h` (nowy, czyste C, bez nagłówków IDF), `ESP32/tests/test_lo_check.c` (nowy), `ESP32/tests/CMakeLists.txt`, `ESP32/firmware/README.md`, `ESP32/hardware/README.md` (bring-up, krok 2), `ESP32/README.md` (Known limits, linia LO), `ESP32/NOTES.md`.
- **Co jest nie tak:** każdy prawidłowy start wypisuje `EVT,LO ledc_get_freq 225989 expected 225988 …`. Kryterium z planu (`== 225988`) zakładało API obcinające, a IDF 5.5.3 zaokrągla (225988,70 → 225989). Linia błędu przy poprawnym sprzęcie uczy ignorować `EVT`.
- **Zmiana:**
  1. Funkcja `lo_divider_ok(div_num, duty_res, tick_sel)` w `lo_check.h`. Warunek zaliczenia: `div_num == 0xB100` (177,0 w Q10.8, część ułamkowa 0), `duty_res == 1` i `tick_sel == 1` (APB).
  2. Wynik `ledc_get_freq` i wyliczone `hw` tylko w `ESP_LOGI`. `EVT,LO …` wyłącznie wtedy, gdy `lo_divider_ok` zwraca 0 albo konfiguracja LEDC zwróciła błąd.
  3. Poprawić opisy oczekiwanych linii w README.
- **Test, który ma to złapać:**
  - Nowy ctest `lo_check`: `(0xB100, 1, 1)` daje 1; `(0xB180, 1, 1)` (ułamek), `(0xB200, 1, 1)` (zły dzielnik), `(0xB100, 1, 0)` (REF_TICK) i `(0xB100, 2, 1)` (zła rozdzielczość) dają 0.
  - `pio run -e esp32dev` SUCCESS.

### Z05: korelator preambuły, rampy 1 ms i 10 ms oraz `0x680C`

- **Pliki:** `ESP32/core/src/demod.c`, `ESP32/core/include/eczas/demod.h`, `ESP32/host/scenarios.c` (S10, S11), `ESP32/NOTES.md`.
- **Co jest nie tak:**
  1. Wzorzec korelatora (`build_template`) i model do `refine_t0` (`ideal_phase_ms`, stałe `19.0`) mają zaszytą rampę 19 ms. Przy krótszej rampie szczyt przesuwa się o ułamek bitu i znacznik się sypie. CNR 20 dB: rampa 1 ms 162/200, rampa 10 ms 130/200.
  2. Przy `0x680C` 16-bitowy wzorzec `0x5555` ma plateau, a reguła „najwcześniejszy szczyt na plateau” wybiera prefiks: 78/100.
  3. Selftest S11 biegnie przy CNR 20 dB z progiem 100 %. Plan mówi „jak S1”, czyli CNR 30 dB i 100 %, a tam jest dziś 30/30. Próg 99 % przy 20 dB pochodzi z `demod_offsets`.
- **Zmiana:**
  1. Detekcja zostaje na wzorcu 19 ms (koszt). Po wykryciu kandydata oceniać bank wzorców z rampą {1, 10, 19} ms i brać najlepszy. Wybrana rampa idzie do `refine_t0` i (po Z07) do detektora. Definicja t0 jako początku rampy się nie zmienia.
  2. Wybór startu ramki: wynik 24-bitowego wzorca `0x5555‖0x60` albo `0x5555‖0x1F` (większy z dwóch) zamiast reguły najwcześniejszego szczytu. Usuwa to plateau prefiksu `0x680C` i przesunięte obrazy `0x5555`.
  3. S11 rozbić na S11 (CNR 30 dB, 100 %, jak plan) oraz S11-20dB (≥ 99 %). Zdjąć flagę DEFER z S10-ramp1, S10-ramp10 i S11.
- **Test, który ma to złapać:**
  - `demod_offsets` cały zielony: rampy 1 i 10 ms oraz `0x680C` ≥ 99 % przy CNR 20 dB, reszta wierszy bez spadku.
  - `demod_clean` bez zmian (100 %, \|t0\| ≤ 0,2 ms).
  - `demod_real_wav` ≥ 36/46 i ≥ 3/4.
  - `demod_speed` < 10 s.
  - Selftest S10-ramp1, S10-ramp10, S11 i S11-20dB: PASS.

### Z06: ograniczona naprawa ramek, ramki BAD_\* w FRM, S7/S8/S9 według planu

- **Pliki:** `ESP32/core/src/demod.c`, `ESP32/core/include/eczas/demod.h`, `ESP32/host/scenarios.c` (S7, S8, S9), `ESP32/host/cmd_decode.c`, `ESP32/tests/test_demod_false.c` (nowy), `ESP32/tests/CMakeLists.txt`, `ESP32/NOTES.md`.
- **Co jest nie tak:**
  1. `chase` próbuje do 155 wariantów, a `diff_repair` 80 pojedynczych i 3160 par poślizgów. Każdy wariant idzie przez RS t = 3 i CRC-8. Dla słowa przypadkowego P(odległość ≤ 3 od słowa kodowego) ≈ 9,3 %, a CRC z próbą SK1 przepuszcza 2/256. Przy tysiącach prób śmieciowa ramka niemal zawsze „naprawia się” w jakieś słowo kodowe.
  2. Pomiar: 900 s, 8 kHz, seed 5, liczba ramek z UTC spoza prawdy.

     | CNR | coherent (dobre / złe) | differential (dobre / złe) | both (dobre / złe) |
     | ---: | ---: | ---: | ---: |
     | 8 dB | 1 / 1 | 0 / 1 | 1 / 2 |
     | 10 dB | 59 / 3 | 0 / 5 | 55 / 6 |
     | 12 dB | 197 / 0 | 2 / 27 | 197 / 3 |

  3. Aplikacja łapie to sanity-checkiem. Kodek przestaje jednak spełniać §7, gdzie fałszywe akceptacje po CRC mają wynosić ≤ 0,3 %.
  4. Te same poszukiwania „naprawiają” odwrócony bajt CRC z S8 (jeden poślizg od bitu 88) oraz 4 błędne symbole RS z S9 (para poślizgów plus RS t = 3).
  5. Demodulator w ogóle nie emituje ramek, które nie przeszły walidacji (`emit_frame`: `if (!ok) return;`). Linia `FRM` z `BAD_CRC`, `BAD_RS` albo `BAD_STATIC` nie może się więc pojawić, choć §4.5 każe wypisać FRM po każdej wykrytej preambule.
- **Zmiana:**
  1. Budżet korekcji: (liczba odwróconych bitów + liczba poślizgów) + `rs_nerr` ≤ 4.
  2. Kandydaci do odwrócenia to tylko bity z marginesem poniżej progu, najwyżej 8 najsłabszych i najwyżej 3 odwrócenia.
  3. Poślizgi tylko w miejscach 4 najsłabszych decyzji przełączenia (najmniejsze \|\|Δφ\| − \|D\|/2\|).
  4. Ramkę, która mimo to nie przechodzi, emitować z bajtami z detektora koherentnego bez naprawy, gdy znacznik rozpoznano jako 0x60 (`frame_dcd == 1`). Aplikacja wypisze wtedy `FRM,…,BAD_*`.
  5. W `eczas_demod_frame_t` dodać pole z liczbą odwróceń i poślizgów (na potrzeby testów). Format `FRM` bez zmian.
- **Test, który ma to złapać:**
  - Nowy ctest `demod_false_accept`: tryb BOTH, 8 kHz, 900 s przy CNR 8, 10 i 12 dB (seedy 5, 6, 7). Ramek OK\* z UTC spoza prawdy jest łącznie ≤ 0,3 % nadanych ramek czasu (≤ 2 z 900). Osobno tryb DIFFERENTIAL przy 12 dB: ≤ 0,3 %. Dziś: 11 w BOTH i 27 w trybie różnicowym.
  - S7: poślizg +10 ms od bitu 30 i od bitu 48, kolejno na ramkach 2…7 (osobne rendery albo ramki przedzielone czystymi). Każda ramka z poślizgiem nie daje OK\*, następna jest OK, aplikacja ma 0 fałszywych czasów.
  - S8 według planu: ramka ze złym CRC daje w trybie BOTH linię `FRM` ze statusem `BAD_CRC`, a odwrócony SK1 daje `OK_SK1`.
  - S9 według planu: 1–3 symbole dają `OK_RS` z prawdziwym UTC; 4–6 symboli nie daje OK\* (jest `FRM` z `BAD_RS` albo `BAD_CRC`); aplikacja ma 0 błędnych kroków.
  - Dotychczasowe zielone progi trzymają: koherentny CNR 15 dB ≥ 99 %, `demod_clean`, `demod_real_wav`, `demod_offsets` po Z05.

### Z07: detektor koherentny z dopasowaniem sekwencji, nowe progi SNR, koniec DEFER, zielone CI

- **Pliki:** `ESP32/core/src/demod.c`, `ESP32/core/include/eczas/demod.h`, `ESP32/core/include/eczas/config.h`, `ESP32/tests/test_demod_snr.c`, `ESP32/host/scenarios.c` (S2, S3, kod wyjścia), `ESP32/host/cmd_selftest.c`, `ESP32/tools/ci_host.sh`, `ESP32/README.md`, `ESP32/NOTES.md`.
- **Co jest nie tak:**
  1. `decide_coherent` bierze jedną próbkę fazy na bit (t0 + 20k + 19,5 ms) po filtrze 40 Hz. Cała informacja o bicie siedzi w 19-milisekundowej trajektorii fazy, a pojedyncza próbka po wąskim filtrze ma interferencję międzysymbolową (oko około 0,45 rad zamiast 0,63) i szum około 0,11 rad. Wychodzi detektor około 2 dB gorszy od idealnego.
  2. Demodulator, seed 3, 180 s: CNR 12 dB daje 35/60 (58 %), a idealny detektor robi tyle przy około 9,8 dB. Szczegóły w punkcie 6.
  3. Progi z planu są częściowo nieosiągalne fizycznie: 80 % przy 10 dB to więcej niż idealny detektor (68 % bez budżetu, 44 % przy budżecie z Z06).
- **Zmiana:**
  1. Detektor koherentny jako Viterbi albo max-log-MAP na kratownicy dwustanowej (stan = poprzedni bit). Gałęzie to cztery odcinki rampy (rampa z Z05) przepuszczone przez ten sam filtr, którym idą próbki; mechanizm jak w `filtered_frame`.
  2. Metryka: Re(Σ x·e^{−jφ_gałęzi}) na zespolonym paśmie podstawowym 1 kHz z szerokiego toru (FIR 180 Hz albo wyjście CIC), obróconym o `phi_ref` z dotychczasowym śledzeniem decision-directed.
  3. \|LLR\| zastępuje dotychczasowy `margin` w chase z Z06.
  4. Detektor różnicowy zostaje jako zapas.
  5. Nowe progi w `test_demod_snr` (180 s, 60 ramek):

     | Tryb | CNR | Próg | Było |
     | --- | ---: | ---: | --- |
     | koherentny | 15 dB | ≥ 99 % | bez zmian |
     | koherentny | 12 dB | ≥ 80 % | nowy wiersz |
     | koherentny | 10 dB | ≥ 20 % | 80 % |
     | różnicowy | 20 dB | ≥ 95 % | 95 % przy 15 dB |
     | różnicowy | 15 dB | tylko wydruk | 95 % |

  6. S2-diff przy CNR 20 dB (AM 0,2, image −30 dBc) ≥ 95 %. S3-coh przy 12 dB ≥ 80 % plus nowy wiersz S3-10dB ≥ 20 %. S3-false przy 10 dB zostaje: 0 fałszywych czasów w aplikacji.
  7. Usunąć mechanizm DEFER: selftest zwraca 0 albo 1, jak w §6. `ci_host.sh` akceptuje tylko 0.
  8. Uzasadnienie zmian progów (liczby z punktu 6 tej recenzji) do `NOTES.md`. W `test_demod_snr` można dodać wydruk detektora idealnego (genie) z tymi samymi ramkami. To tylko wydruk, bez asercji.
- **Test, który ma to złapać:**
  - `demod_snr` z nowymi progami.
  - `demod_false_accept` z Z06 nadal zielony.
  - `demod_speed` < 10 s.
  - `cd ESP32 && tools/fetch_samples.sh && tools/ci_host.sh` kończy się kodem 0.
  - `build/release/eczas-host selftest` kończy się kodem 0 i nie wypisuje żadnego DEFER.

### Z08: sprzęt, usunięcie duplikatu diody zasilania i wskazówki montażu

- **Pliki:** `ESP32/hardware/gen_schematic.py`, `ESP32/hardware/netlist_spec.csv`, `ESP32/hardware/kicad/*`, `ESP32/hardware/bom.csv`, `ESP32/hardware/schematic.pdf`, `ESP32/hardware/README.md`, `ESP32/NOTES.md`.
- **Co jest nie tak:** D5 z R34 (LED5 PWR z +3V3D) dubluje czerwoną diodę zasilania, która już jest na kupionym DevKitC V4. To 2 części i 4 luty bez funkcji, a sieć +3V3D istnieje tylko dla nich.
  - Na J3 i J4 jest 38 pinów gniazd, a elektrycznie używanych jest 13: 5V, 3 × GND oraz IO34, IO26, IO23, IO22, IO21, IO19, IO18, IO17 i IO16.
- **Zmiana:**
  1. Usunąć D5, R34 i sieć +3V3D, a J3 pin 1 ustawić jako NC.
  2. W README dopisać: diody D1–D4 są opcjonalne (firmware działa bez nich), a w gniazdach J3/J4 wystarczy przylutować 13 używanych pinów (plus po jednym skrajnym na każdej listwie dla mechaniki), zamiast wszystkich 38.
  3. Odchylenie od §5.8 i §4.5 (LED5) wpisać do NOTES.
- **Test, który ma to złapać:**
  - `python3 gen_schematic.py` dwa razy: drugi przebieg nie zmienia `kicad/`.
  - `kicad-cli sch erc --severity-error --exit-code-violations` daje exit 0.
  - `check_netlist.py` na zaktualizowanym `netlist_spec.csv` daje `0 differences`.
  - W `bom.csv` nie ma D5 ani R34. W wyeksportowanej netliście nie ma sieci `+3V3D`.

---

## 3. Rzeczy nierozstrzygalne bez sprzętu albo bez GPS 1PPS (to nie są zlecenia kodu)

1. **Plan §8 R1, t0 względem GPS.** Początek rampy czy półgłębokość (do 9,5 ms) oraz stałe opóźnienie nadajnika. Mierzy się to tylko porównaniem GPIO23 z GPS PPS przez ≥ 1 h. Średnia różnica idzie do `ECZAS_T0_OFFSET_US`. Procedura jest w `ESP32/README.md`. Bez GPS: NTP (±5 ms) wykryje błąd ≥ 10 ms.
2. **Opóźnienie analogowe** obwodu LC i MFB (szacunek 0,9 ms). Albo pomiar generatorem i oscyloskopem, albo zostaje wchłonięte w R1.
3. **Rzeczywiste fs ADC i błąd zegara względem UTC** (R5). `EVT,adc fs` pokaże odchyłkę. Po Z02 demodulator ma tolerować ±200 ppm. Jeśli płytka pokaże więcej (dzielnik I2S-ADC klasycznego ESP32 może nie trafiać w 40 kHz), potrzebne jest osobne zlecenie: niecałkowite `fs_in` albo resampling. Bez płytki nie wiadomo, czy to w ogóle wystąpi.
4. **Poziomy i CNR na miejscu.** §5.7 to szacunek ±6 dB. Nie wiadomo, czy zakres RV1 (1,47…22,7) wystarczy, jaka jest realna dobroć obwodu i jaki CNR pokaże `STS`.
5. **Lustro DSB i zakłócenia własne ESP32 na 225 kHz** (R2, R3). Jeśli CNR w eterze wyjdzie poniżej około 15 dB albo faza będzie szumieć ponad szacunek, decyzja o wariancie B (moduł SI4732/SI4735 plus patch SSB o niejasnej licencji) należy do użytkownika.
6. **Widmo i jitter LO na GPIO18** oraz przeciek LO do toru RF. Sprawdza się to częstościomierzem lub analizatorem na TP2 i TP1.
7. **NMEA na linii:** `$` ≤ 2 ms po zboczu 1PPS, prędkości 9600 i 4800, polaryzacja diod.
8. **Zapas czasu rzeczywistego na Xtensie:** obciążenie i stos `dsp_task`, koszt `double` w kroku 1 kHz oraz detektora z Z07, a także to, czy radia rzeczywiście milczą.
9. **Czy w eterze kiedykolwiek pojawi się rampa inna niż 19 ms albo `0x680C`** (R4, R14). Rozstrzygnie to tylko długie logowanie na żywym sygnale.

---

## 4. Koszt i platforma

**Werdykt: zostajemy przy ESP32-DevKitC V4.** Przeniesienie na inną płytkę nie usuwa żadnego lutu na płytce antenowej ani w torze analogowym. Odpadłyby tylko 1–2 USD na module i 22 piny gniazd. Te same piny da się nie lutować na DevKicie (Z08: 13 używanych z 38).

Porównanie na zasadzie „luty, części, rachunek, bez utraty dekodowania fazy”:

| Płytka | Cena orient. | Co by zyskało | Co kosztuje port |
| --- | --- | --- | --- |
| ESP32-DevKitC V4 (klon, WROOM-32) | 2,5–4 USD | stan obecny; HAL zbudowany, piny z §4.5 | — |
| ESP32-C3 SuperMini | 1–2 USD | 1–2 USD; listwy 2×8 zamiast 2×19 | 1 rdzeń RISC-V 160 MHz na DSP i 1PPS/NMEA; ADC ciągły tylko GPIO0–4 do ~83 kHz (ADC2 wadliwy w trybie ciągłym); brak GPIO22/23/26/34, czyli nowy pinout i schemat; LEDC tylko low-speed (APB 80 MHz jest, 80 MHz/354 = 225 988,70 Hz da się odtworzyć); nowy HAL (format ADC TYPE2), ponowna weryfikacja |
| Raspberry Pi Pico (RP2040) | 2–4 USD | — | brak FPU; rdzeń DSP jest na `float` i przy 40 kS/s nie wyrobi bez przepisania na stałoprzecinkowe; odpada |
| Pico 2 (RP2350) | 4–5 USD | ADC z DMA, FPU | drożej, nowy HAL, zero lutów mniej |
| STM32F411 „Black Pill” | 3–4 USD | FPU, ADC z DMA, timery do LO | nowy HAL, USB CDC zamiast mostka UART, zero lutów mniej |

Przenosin nie zlecam.

**Lista zakupowa** (AliExpress, pojedyncza sztuka, ceny orientacyjne):

| Nazwa | Rola | Cena orient. |
| --- | --- | --- |
| ESP32-DevKitC V4 (klon, ESP32-WROOM-32, 38 pin, z wlutowanymi goldpinami) | MCU, LO, ADC, 1PPS, NMEA | 2,5–4 USD |
| Moduł DCF77 z prętem ferrytowym ~60×10 mm | pręt z uzwojeniem L1 (tylko odlutować dwa druty) | 2–4 USD |
| MCP6022 (SOIC-8) × 2 | U1 wzmacniacz RF ×11 i inwerter; U3 filtr MFB i wzmacniacz AF | 0,6–1 USD/szt. |
| 74HC4053 (SOIC-16) | U2 mieszacz ±1 | 0,1–0,2 USD (paczka 10 szt. ~1 USD) |
| BF545A (SOT-23) lub J113/BF245A (TO-92) | Q1 wtórnik w głowicy | 0,1–0,3 USD (paczka) |
| MCP1700-3302E (SOT-23) | U4 LDO 3,3 V dla analogu | 0,2–0,3 USD |
| Trymer 5–30 pF + trymer 3296W 100 kΩ | CT1 strojenie, RV1 poziom | ~0,4 USD |
| Kondensatory C0G: 270p, 39p (lub wg tabeli §5.2), 10n × 2 | obwód LC, filtr MFB | ~1 USD (albo zestaw C0G ~3 USD) |
| Zestaw R/C 0805 (100n, 1µ, 470p, 10n, rezystory E24) | reszta pasywnych | 3–5 USD |
| Elektrolity 100 µF/10 V × 2, 10 µF × 3 | zasilanie, VREF | ~0,5 USD |
| Koralik ferrytowy 0805, LED 0805 × 4 | FB1, D1–D4 | ~0,2 USD |
| Gniazda 1×19 × 2, listwy 1×3 × 2, 1×4 | J3/J4 (DevKit), J1/J2 (kabel), J5 (wyjście) | ~1 USD |
| Kabel ekranowany 3-żyłowy 1–2 m | głowica ↔ płyta | ~1 USD |
| Płytka uniwersalna × 2 | HEAD i MAIN | ~1 USD |

Razem około 15–20 USD z zestawami. Same części na płytkach kosztują poniżej około 8 USD.

---

## 5. Montaż

Policzone z `netlist_spec.csv` (stan po T07, odpowiada §5.8):

| Płytka | Części | Punkty lutownicze |
| --- | ---: | ---: |
| HEAD (głowica antenowa) | 12 (L1, C1, C2, CT1, Q1, R1, R2, R3, C3, C4, C5, J1) | **26** (+2 druty cewki do listwy L1) |
| MAIN (RF, mieszacz, AF, zasilanie, LED, gniazda) | 57 | 175 pól, w tym 38 pinów gniazd DevKitu i 4 pola testowe bez części, czyli **171 lutów** |
| Kabel | — | 6 (3 na każdym końcu) |

Po Z08 MAIN ma 55 części i 167 lutów. Jeśli w gniazdach lutować tylko 13 używanych pinów i 2 mechaniczne, zostaje około 144.

Bloki MAIN:

| Blok | Części | Luty |
| --- | ---: | ---: |
| RF (U1, C10, R10–R14, C11, C28) | 9 | 24 |
| MIX (U2, C29, R15) | 3 | 20 |
| AF (U3, R17–R19, R23–R25, C13–C16, RV1, C30) | 13 | 33 |
| PWR (FB1, C20–C27, R20–R22, U4) | 13 | 27 |
| LED (D1–D5, R30–R34) | 10 | 20 |
| Wyjście (J2, J5, R26) | 3 | 9 |
| Gniazda DevKitu (J3, J4) | 2 | 38 |

**Czego się nie lutuje, bo jest na kupionym module:**
- ESP32-WROOM-32 (MCU, flash, kwarc 40 MHz, antena);
- mostek USB-UART (CP2102 albo CH340) i gniazdo micro-USB;
- regulator 3,3 V dla części cyfrowej;
- przyciski EN i BOOT z automatycznym resetem;
- dioda zasilania (dlatego Z08 usuwa D5);
- z modułu DCF: gotowe uzwojenie na pręcie, odlutowuje się tylko dwa druty.

**Ocena:**
- Głowica już ma kształt idealny: pręt, kondensatory rezonansowe i jeden wzmacniacz (wtórnik JFET), bez mieszacza, 26 lutów.
- Do układu „płytka cyfrowa bez lutowania + mała płytka antenowa” brakuje zniknięcia MAIN. Bez utraty dekodowania fazy da się to zrobić tylko na dwa sposoby:
  1. Moduł SI4732/SI4735 (wariant B). Usuwa U1, U2, U3 i większość pasywnych, ale wymaga patcha SSB o niejasnej licencji, a T08 dyrygent świadomie pominął.
  2. Przeprojektowanie toru analogowego (np. JFET we wspólnym źródle zamiast U1 i mieszacz jednostronny), dziś niesprawdzone w eterze.
- Żadnej z tych dróg nie zlecam przed pierwszym uruchomieniem na żywym sygnale. Jedynym elementem do usunięcia na rzecz gotowego modułu jest D5/R34 (Z08).
- Stabilizatora U4 nie usuwam. Zasilanie analogu z 3V3 DevKitu łamie regułę 2 z §5.9, a oszczędza 4 części.

---

## 6. Czerwone testy T03 (commit `bead1e6`)

Liczby wejściowe (T09, świeże):
- `demod_clean` 40/40, max \|t0\| 0,038 ms;
- `demod_real_wav` 40/46 i 3/4;
- 1 h audio przy 40 kS/s w około 2,1 s;
- LPF domyślnie 40 Hz;
- `demod_snr`: koherentny 15 dB 60/60, różnicowy 15 dB 16/60, koherentny 10 dB 2/60;
- `demod_offsets` przy 20 dB: rampa 1 ms 162/200, rampa 10 ms 130/200, `0x680C` 78/100, reszta ≥ 99 %;
- selftest DEFER: S2-diff 13/60, S3-coh 2/60, S10-ramp1 162/200, S10-ramp10 130/200, S11 78/100.

**Filtr czy detektor?** Mój pomiar demodulatora (CLI, seed 3, 180 s, 60 ramek):

| CNR | koherentny | różnicowy |
| ---: | ---: | ---: |
| 10 dB | 3/60 | 2/60 |
| 12 dB | 35/60 | 7/60 |
| 15 dB | 60/60 | 27/60 |
| 20 dB | 60/60 | 60/60 |

Ten sam demodulator przy seedzie 5 i 900 s daje przy 10 dB 59/300.

Granica teoretyczna: dla przejścia w najbliższą sekwencję (jeden bit odwrócony) różnica faz to trójkąt 0 → D → 0 o czasie 2 × 19 ms plus 1 ms płaskiego odcinka, więc E_d = C·D²·(2·19/3 + 1) ms = C·5,39·10⁻³ s. Przy definicji CNR z T02 (C / N₀ w 100 Hz) mamy P_b = Q(√(E_d / 2N₀)): przy 10 dB Q(1,64) ≈ 5 %, przy 15 dB ≈ 0,2 %. Monte Carlo idealnego detektora (genie: znana nośna, t0 i D, max-log-MAP na kratownicy dwustanowej, 1 kHz, 300 ramek na punkt, ±3 pp):

| CNR | BER genie | ramki, decyzje twarde, bez chase | ramki, chase jak w `demod.c` + RS t = 3 | ramki, budżet ≤ 4 korekcji (Z06) |
| ---: | ---: | ---: | ---: | ---: |
| 9 dB | — | — | 39 % | — |
| 10 dB | 5,7 % | 23 % | 68 % | 44 % |
| 11 dB | — | — | 91 % | — |
| 12 dB | 2,3 % | 60 % | 97 % | 91 % |
| 15 dB | 0,25 % | 94 % | 100 % | 100 % |

Wnioski:
- Liczby autora (oko 0,45 rad, szum różnicy 0,16 rad, oko około 1,1σ przy 10 dB) są poprawne dla tego detektora, ale to detektor jest słaby, nie filtr. Jedna próbka na bit po filtrze 40 Hz traci około 2 dB do detektora dopasowanego do trajektorii: 58 % przy 12 dB odpowiada idealnemu detektorowi przy około 9,8 dB. Propagacja błędu nie gra roli w trybie koherentnym (referencja z idle plus śledzenie decision-directed z ograniczeniem).
- **Koherentny 80 % przy 10 dB jest nie do utrzymania fizycznie:** idealny detektor z tym formatem ramki ma 68 % bez ograniczeń i 44 % przy budżecie, który trzyma fałszywe akceptacje w ryzach. Próg zmieniam (Z07): ≥ 80 % przy 12 dB (genie 91 %) i ≥ 20 % przy 10 dB (genie 44 %), oba z zapasem około 1 dB na realną implementację.
- **Różnicowy 95 % przy 15 dB:** detektor bez referencji absolutnej ma podwojoną wariancję (różnica dwóch szumiących faz), a każde złe przełączenie odwraca resztę ramki. 95 % przy 15 dB wymagałoby, żeby zapasowa ścieżka działała jak idealny detektor koherentny przy około 12 dB. W trybie BOTH ścieżka różnicowa jest tylko zapasem. Próg przenoszę na 20 dB (≥ 95 %, dziś 60/60), a przy 15 dB zostaje wydruk (Z07).
- **Rampy 1 ms i 10 ms oraz `0x680C`:** to wady korelatora (zaszyta rampa 19 ms, plateau 16-bitowego wzorca). Progi zostają, popraw demodulator (Z05).
- **Koherentny 15 dB ≥ 99 %:** zostaje i jest zielony.

Werdykt dla punktu 6: popraw demodulator do progów z planu dla ramp, `0x680C` i koherentnego 15 dB (Z05, Z07). Zmieniają się dwa progi: koherentny przy 10 dB (80 % → 80 % przy 12 dB oraz 20 % przy 10 dB) i różnicowy (95 % przy 15 dB → 95 % przy 20 dB), z uzasadnieniem wyżej. Detektor koherentny i tak trzeba poprawić, bo dziś nie trzyma nawet nowego progu przy 12 dB (58 %). Po Z07 `ci_host.sh` kończy się kodem 0.

---

## 7. Miękkie wiersze selftestu (NOTES T05)

| Wiersz | Ocena | Zlecenie |
| --- | --- | --- |
| S7 | Za miękki. Fałszywe `OK_RS` z ramki 4 to objaw ogólny: wyszukiwanie naprawy składa śmieci w słowo kodowe (punkt 2, Z06). Sprawdzanie jednej pozycji ukrywa wadę. | Z06: poślizg na ramkach 2…7, bity 30 i 48, każda ramka z poślizgiem bez OK\* |
| S8 | Za miękki. Odwrócony bajt CRC to jeden „poślizg” od bitu 88, więc `diff_repair` go odwraca i CRC przestaje chronić. Do tego demodulator nie emituje ramek nieudanych, więc `BAD_CRC` w FRM jest niemożliwe. | Z06: `FRM … BAD_CRC` w trybie BOTH, ramki nieudane emitowane |
| S9 | Za miękki. 4 błędne nible to para poślizgów plus RS t = 3. Taka „korekcja” nie wynika z wiarygodności bitów, tylko z przeszukiwania na ślepo. | Z06: 4–6 symboli bez OK\*, budżet korekcji ≤ 4 |
| S6 | Za miękki, i to najgroźniejszy z czterech: 24 s audio ukrywa wadę siatki, która na płytce z kwarcem ±10 ppm gubi ramki i przesuwa t0 o milisekundy. | Z02: 30 min ±50 ppm plus 1 h holdover przez pełny tor audio |
| `st` w `demod.c:820` | Usunąć (clang `-Werror`). | Z01 |

---

## 8. Firmware (zbudowane, nieuruchomione)

Liczby z T09: `pio run` SUCCESS na `espressif32@6.13.0` / ESP-IDF 5.5.3, RAM 113692 B, flash 263263 B, Wi-Fi i BT wyłączone. Nie budowałem ponownie.

- **`ledc_get_freq` 225989 zamiast 225988.** Dzielnik w rejestrze to 177,0 (`0xB100`), więc sprzęt robi 225 988,70 Hz i LO jest poprawne. Błędne jest kryterium z planu. Kontrolę trzeba przenieść na rejestr, a `EVT` wypisywać tylko przy prawdziwym błędzie: Z04.
- **`no_wifi_stub.h`.** Przyjmuję bez zlecenia. Obejście dotyczy jednej jednostki kompilacji IDF przy przypiętej wersji. Przy zmianie IDF build padnie głośno, nie po cichu. Nic nie woła `esp_wifi_init`, a radio nie jest inicjalizowane. Pozostaje sprawdzenie na płytce, że radio milczy (punkt 3.8).
- **Co jeszcze jest naprawdę złe:**
  - Wyścig między rdzeniami w aplikacji (Z03).
  - `adc_rms` z biasem 2048 (Z01).
- **Co jest dobre:**
  - ISR w IRAM, bez alokacji i UART.
  - Kotwice próbka → µs zapisywane 32-bitowo w ISR.
  - Regresja w zadaniu.
  - 1PPS przez alarm GPTimera.
  - Kopia opóźnień z `config.h` (poprawka z T09).
- **Ograniczenie, które zostaje świadomie:** zgubiona ramka DMA (przepełnienie kolejki) zostawia dziurę w strumieniu demodulatora. `EVT,adc fs … drops N` to zgłasza, a przy 16 slotach po 10 ms nie powinno się zdarzać.

---

## Załącznik: pomiary recenzenta

Wszystko w `/tmp`, nic nie trafiło do repo.

1. **Zegar próbkowania:**
   ```
   eczas-host synth --fs 8000 --duration 900 --cnr-db 25 --clock-ppm P --seed 3 -o ppmP.wav
   eczas-host decode -i ppmP.wav --fs 8000
   ```
   Kolumnę t0 z FRM porównałem z `t0_q16` z pliku prawdy po UTC.
2. **Przyczynowość:** mały program w C na `libeczas_core.a` podawał ten sam plik całym buforem albo porcjami po 80 próbek i porównywał t0 z prawdą. Przy 0 ppm max 0,058 ms dla całego bufora i 0,079 ms dla porcji. Przy CNR 20 dB 0,101 ms i 0,138 ms.
3. **Fałszywe czasy:** `synth --duration 900 --cnr-db {8,10,12} --seed 5`, potem `decode --mode {coherent,differential,both}`. Liczone ramki FRM, których UTC nie ma w pliku prawdy.
4. **SNR demodulatora:** `synth --duration 180 --cnr-db {10,12,15,20} --seed 3`, potem `decode --mode coherent|differential` i liczba linii `TIME`.
5. **Genie Monte Carlo** (numpy, własny skrypt, bez kodu zewnętrznego):
   - Model sygnału: faza według §3.2 (D = 36°, rampa 19 ms), zespolone pasmo podstawowe 1 kHz, AWGN o wariancji na składową σ² = 1000 / (200·CNR) (definicja CNR z T02).
   - Bity: 0x5555, 0x60, 101, reszta losowa.
   - Detektor: max-log-MAP na kratownicy dwustanowej z gałęziami e^{jφ} odcinków rampy, ze znaną nośną, t0 i D.
   - Ramka zaliczona, gdy bity 16–26 i 88–95 są poprawne i najwyżej 3 nible RS (c[0…14]) są błędne. Odwrócony bit 63 nie przeszkadza, bo naprawia go CRC (OK_SK1).
   - Chase: jak w `demod.c` (32 pojedyncze, pary z 12, trójki z 8 najsłabszych według \|LLR\|), w wersji z budżetem 8 najsłabszych i ≤ 3 odwrócenia, z warunkiem (odwrócenia + nible) ≤ 3 albo ≤ 4.
   - 300 ramek na punkt.
6. **Luty:** liczone z `ESP32/hardware/netlist_spec.csv` (liczba pinów na referencję, J3 i J4 po 19).
