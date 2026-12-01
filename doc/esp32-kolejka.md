# Kolejka zadań: odbiornik e-CzasPL na ESP32

Dokument nadrzędny: `doc/esp32-analiza-i-plan.md` (dalej „Plan”). Numery § odnoszą się do Planu.
Jedno zadanie to jedna sesja agenta. Zadania wykonuje się w kolejności id, chyba że zależności pozwalają na równoległość (T07 jest niezależne).
Egzekutor implementacji to Grok 4.7 z reasoning extra high (`grok-4.7-xhigh`). T03 wystartowało wcześniej na `grok-4.7-high` i dobija na tym ustawieniu. Od T04 wzwyż, łącznie z poprawkami po recenzji T10, obowiązuje extra high. T10 zostaje przy Opus 5.5 high.

## Zasady wspólne dla wszystkich zadań

- **Nie modyfikować** istniejących plików repo (`README.md`, `doc/*.pdf`, `KiCAD/1.0/**`, `Eagle/**`, `Firmware/**`, `img/**`, `LICENSE`).
  Wszystko nowe ląduje w `ESP32/**`. Dokumenty `doc/esp32-*.md` zmienia wyłącznie T09 (sekcja „Errata”).
- Język C11, `-std=c11 -Wall -Wextra -Werror`. W `ESP32/core` i `ESP32/app` **zakaz** nagłówków ESP-IDF i FreeRTOS (`esp_*`, `driver/*`, `freertos/*`, `soc/*`, `hal/*`).
  Sprawdza to `ESP32/tools/ci_host.sh` (grep, niezerowy kod wyjścia przy naruszeniu).
- DSP w `float`, czas w `int64_t`. `double` tylko poza ścieżką gorącą (Plan §4.2).
- Testy: własny harness `ESP32/tests/check.h` (makra `CHECK`, `CHECK_EQ_INT`, `CHECK_NEAR`), rejestrowany w `ctest`. Losowość wyłącznie z deterministycznego PRNG z jawnym ziarnem (np. xorshift64*).
- Testy nie korzystają z sieci. Wyjątek: `tools/fetch_samples.sh`. Testy oparte na nagraniach są pomijane (status SKIP, nie FAIL), gdy plików brak.
- Nie kopiować kodu z sp5wwp/e-Czas (GPL-3.0) ani sp6hfe/e-CzasPL (brak licencji). Implementować z opisu w Planie §3. Nagrań WAV nie commitować.
- Każda decyzja odbiegająca od Planu trafia do `ESP32/NOTES.md` (sekcja zadania: co, dlaczego, wpływ). Pytań nie zadaje się; decyzje domyślne są w Planie §8.
- Zakończenie zadania: wszystkie testy akceptacyjne zielone, commit z prefiksem `[Txx]`, raport z wynikami komend akceptacyjnych.

---

## T01: Szkielet projektu i biblioteka ramki z wektorami

- **Zależności:** brak.
- **Wolno dotykać:**
  - `ESP32/CMakeLists.txt`
  - `ESP32/core/**`
  - `ESP32/tests/**`
  - `ESP32/tools/ci_host.sh`
  - `ESP32/.gitignore`
  - `ESP32/NOTES.md`
  - `ESP32/README.md` (szkic)
- **Wynik:**
  1. Build hosta CMake: biblioteka `eczas_core` (statyczna) + testy w `ctest`.
     `ESP32/core/CMakeLists.txt` jest dwutrybowy (`if(ESP_PLATFORM) idf_component_register(...) else() add_library(...)`), Plan §4.2.
  2. `core/include/eczas/crc.h`: `uint8_t eczas_crc8(const uint8_t *p, size_t n)` (poly 0x07, init 0, bez odbić), Plan §3.5.
  3. `core/include/eczas/rs.h`: RS(15,9) nad GF(16), x⁴+x+1, kolejność eterowa c[0…14], definicja Σ c[k]·α^(ik) = 0 dla i = 1…6 (Plan §3.6, sformułowanie 1).
     API: `void eczas_rs_encode(const uint8_t data[9], uint8_t parity[6]); int eczas_rs_decode(uint8_t cw[15]);` (zwraca liczbę poprawionych symboli 0…3 albo −1).
  4. `core/include/eczas/frame.h`:
     - `eczas_time_fields_t {uint32_t n3; uint8_t tz, ls, lss, tzc, sk;}`;
     - `void eczas_frame_encode(const eczas_time_fields_t*, uint8_t out[12])`;
     - `eczas_frame_status_t eczas_frame_decode(const uint8_t in[12], uint8_t out[12], eczas_time_fields_t*, int *rs_nerr)`
       ze statusami OK, OK_RS, OK_SK1, NOT_TIME, BAD_STATIC, BAD_RS, BAD_CRC i kolejnością z Planu §3.4;
     - `int64_t eczas_fields_to_unix(const eczas_time_fields_t*)` (= 946684800 + 3·n3);
     - helpery scramble i pack/unpack.
  5. `tests/vectors/frames.h`: wszystkie wektory A, B, C z Planu §3.10, plus test RS z Planu §7 („Protokół (T01)”).
  6. `tools/ci_host.sh`: konfiguracja, build (Release + ASan/UBSan), `ctest --output-on-failure`, grep zakazanych nagłówków.
- **Test akceptacyjny:**
  ```
  cd ESP32 && tools/ci_host.sh        # kod wyjścia 0
  ```
  W `ctest` widać testy: `crc_check_value` (0xF4), `frame_encode_vectors` (A, C bajt w bajt), `frame_decode_vectors` (A = OK z poprawnym N; B = OK_RS, OK_SK1, BAD_STATIC ×2 z podanymi bajtami wyjściowymi),
  `rs_exhaustive_1_2`, `rs_random_3`, `rs_false_accept_4_6` (fałszywe akceptacje po CRC ≤ 0,3 % w 10 000 próbach; liczba wypisana w logu).

---

## T02: Syntezator sygnału i I/O audio (host)

- **Zależności:** T01.
- **Wolno dotykać:**
  - `ESP32/host/synth.{c,h}`
  - `ESP32/host/wavio.{c,h}`
  - `ESP32/host/prng.{c,h}`
  - `ESP32/host/truth.{c,h}`
  - `ESP32/tests/test_synth*.c`
  - `ESP32/CMakeLists.txt` (dopisanie celów)
  - `ESP32/NOTES.md`
- **Wynik:**
  1. Biblioteka `eczas_hostsim`. Generuje int16 PCM przy `fs` i IF według modelu z Planu §3.2 i §6 (`synth`).
     - Parametry modulacji: D, T_ramp, znak.
     - Rozkład slotów: ramki czasu + wabiki 0x1F + opcjonalnie 0x680C.
     - Zakłócenia: CNR (AWGN, definicja „moc nośnej / moc szumu w 100 Hz”), AM programu (szum kolorowy 100–4500 Hz, m_rms), DCC (wolne zmiany poziomu nośnej 0…−6,4 dB),
       lustro DSB (`--image-dbc`), offset i dryf IF, błąd zegara próbkowania (ppm), opóźnienie.
     - Błędy ramek: bit-slip, zły CRC, flip bitów, n błędnych symboli RS.
     - Przerwy nadajnika, sekunda przestępna.
     Ramki budowane wyłącznie przez `eczas_frame_encode` z T01.
  2. Plik prawdy (JSON lines). Dla każdej ramki: indeks próbki t0 (Q16), bajty, UTC, typ, wstrzyknięte błędy. Dla każdej sekundy UTC: indeks próbki (z uwzględnieniem ppm i opóźnienia).
  3. Odczyt i zapis WAV PCM16 mono oraz raw S16LE.
- **Test akceptacyjny:** `tools/ci_host.sh` zielone, w tym nowe testy:
  - `synth_phase_shape`: w teście referencyjny demodulator „idealny” (mieszanie z dokładnym IF, LPF 250 Hz, atan2). Faza w idle jest stała ±0,5°, w preambule trójkąt, D = 36 ± 0,5°.
    Rampa trwa 19 ± 1 ms i zaczyna się w t0 z prawdy ±0,1 ms. Znak przy `--invert-phase` jest odwrócony.
  - `synth_cnr`: zmierzony CNR (moc w ±50 Hz wokół IF vs szum w 100 Hz poza nośną) = zadany ± 1 dB dla 10, 20 i 30 dB.
  - `synth_frames_roundtrip`: bity odczytane idealnym demodulatorem (próbkowanie na końcu bitu) dla CNR 40 dB to dokładnie bajty z prawdy.
  - `wav_roundtrip`: zapis i odczyt identyczny bitowo.

---

## T03: Demodulator (rdzeń): NCO, decymacja, PLL/Costas, synchronizacja, t0

- **Zależności:** T01, T02.
- **Wolno dotykać:**
  - `ESP32/core/include/eczas/{demod.h,dsp.h,config.h}`
  - `ESP32/core/src/{demod.c,dsp.c,...}`
  - `ESP32/tests/test_demod*.c`
  - `ESP32/tools/fetch_samples.sh`
  - `ESP32/CMakeLists.txt`
  - `ESP32/.gitignore`
  - `ESP32/NOTES.md`
- **Wynik:**
  1. Strumieniowy demodulator według Planu §4.3:
     - DC-block, NCO, CIC4 do 1 kHz, FIR LPF (fc w konfiguracji, domyślnie 60 Hz);
     - FLL → PLL w idle;
     - detekcja preambuły niezależna od znaku, estymacja t0 (Q16 próbek wejściowych, z kompensacją opóźnień filtrów) i D;
     - decyzje koherentne (decision-directed) oraz różnicowe, tryb `both`;
     - zdarzenia `on_dcd`, `on_frame` (12 bajtów, t0, D, CNR, detektor), `on_stats` (co 1 s);
     - bez alokacji dynamicznej po `init`.
     API wejściowe: `eczas_demod_process(eczas_demod_t*, const int16_t *x, size_t n)`. Konfiguracja przez strukturę (fs_in = R·1000, f_IF, zakres akwizycji ±60 Hz, LPF, tryb).
  2. `tools/fetch_samples.sh` pobiera `samples/224k_1836.wav` i `samples/224k_2102.wav` z `https://raw.githubusercontent.com/sp5wwp/e-Czas/4f3d0564888c879e0e62872e7712ecbb9eea8502/samples/` do `ESP32/.samples/` (w `.gitignore`) i sprawdza sha256:
     - `224k_1836.wav`: 24 836 140 B, `a757b1208348005aec6ce11c9b1bb1b4d9e0af415db0b2b5f2ddcd84e21c2a16`;
     - `224k_2102.wav`: 19 341 868 B, `7a7ca51415cf3a0e83008680b6d64ce0bf730eba81390e0608ba3643bb1e18cb`.
  3. Strojenie LPF w {40, 50, 60, 80, 100} Hz na obu nagraniach i na S2/S3. Wynik (tabela) w `NOTES.md`, wybrana wartość domyślna w `config.h`.
- **Test akceptacyjny:** `tools/ci_host.sh` zielone, w tym:
  - `demod_clean`: synteza 20 min, CNR 30 dB, fs 8 k i 40 k, IF 988,7. 100 % ramek czasu zdekodowanych, \|t0 − t0_prawda\| ≤ 0,2 ms (max), wabiki 0x1F zgłoszone jako ramki obce.
  - `demod_snr`: CNR 15 dB → ≥ 99 % ramek bezbłędnych w trybie koherentnym i ≥ 95 % w różnicowym; CNR 10 dB → ≥ 80 % koherentnie. Wypisać tabelę BER i FER.
  - `demod_offsets`: IF ±30 Hz, dryf 0,1 Hz/s, D 32,4 i 39,6°, rampa 1, 10 i 19 ms, znak odwrócony, 0x680C, AM 0,3 + DCC → ≥ 99 % przy CNR 20 dB.
  - `demod_real_wav` (SKIP bez plików):
    - 224k_2102.wav (fs 8000, IF 1000, akwizycja ±60 Hz): ≥ 36 z 46 ramek czasu z wynikiem OK* po `eczas_frame_decode`;
    - 224k_1836.wav (fs 48000): ≥ 3 z 4;
    - dla wszystkich OK*: \|(3N − t0_s) − mediana\| ≤ 0,1 s.
  - Pomiar czasu: przetworzenie 1 h sygnału przy 40 kS/s na hoście < 10 s (wypisać czas). To pośredni dowód, że ESP32 wyrobi w czasie rzeczywistym.

---

## T04: Warstwa aplikacji (czyste C) + HAL hosta

- **Zależności:** T01, T03.
- **Wolno dotykać:**
  - `ESP32/app/**`
  - `ESP32/host/hal_host.{c,h}`
  - `ESP32/tests/test_app*.c`
  - `ESP32/CMakeLists.txt`
  - `ESP32/NOTES.md`
- **Wynik:**
  1. `app/include/eczas_app/hal.h`: struktura wskaźników na funkcje:
     - `now_us()` (64-bit), `sample_to_local_us()` (mapowanie z regresji);
     - `pps_schedule(local_us_rise, width_us)`, `led_set(id, on)`;
     - `uart_nmea_write(buf, n)`, `uart_diag_write(buf, n)`, `cfg_get/set` (opcjonalnie).
  2. `app`: konsumuje zdarzenia demodulatora i wynik `eczas_frame_decode`. Implementuje:
     - sanity-check i tryb FIX (Plan §4.4), w tym leap second i 24 h holdover;
     - timekeeper (regresja offset + rate, slew i step, kompensacje D_total i `ECZAS_T0_OFFSET_US`, Plan §4.5);
     - harmonogram 1PPS;
     - NMEA RMC (dokładny format z Planu §4.5, wektory D z §3.10);
     - linie `STS`, `FRM`, `EVT`;
     - logikę LED1–LED4.
  3. `hal_host`: zegar symulowany (sterowany indeksem próbek wejściowych). Wyjścia do buforów lub plików, zdarzenia `PPS,…` i `LED,…`.
- **Test akceptacyjny:** `tools/ci_host.sh` zielone, w tym:
  - `nmea_format`: wektory D (4 zdania) bajt w bajt, w tym `*09` dla zdania z oryginału.
  - `app_fix_logic`: sztuczne zdarzenia ramek. FIX dopiero po 2 spójnych ramkach. Ramka z czasem +1 h odrzucona (SANITY_REJECT). Dwie spójne „nowe” ramki dają step. Leap: 23:59:60 w RMC, brak odrzucenia.
  - `app_holdover`: zegar z błędem 30 ppm, 30 min ramek, potem cisza 1 h → błąd 1PPS ≤ 10 ms. Cisza 25 h → FIX gaśnie po 24 h ± 1 s, RMC `V`/`N`, 1PPS trwa.
  - `app_pps_nmea_timing`: `$` ≤ 2 ms po PPS. LED1 rośnie na zboczu sekundy po walidacji i trwa 500 ms. DCD od 0x60 do t0 + 1,92 s.

---

## T05: Narzędzie hosta `eczas-host` (synteza + dekoder + selftest + „board”)

- **Zależności:** T02, T03, T04.
- **Wolno dotykać:**
  - `ESP32/host/main.c`
  - `ESP32/host/cmd_*.c`
  - `ESP32/host/scenarios.{c,h}`
  - `ESP32/tests/test_cli*.sh`
  - `ESP32/CMakeLists.txt`
  - `ESP32/tools/ci_host.sh` (dopisanie selftestu)
  - `ESP32/README.md` (sekcja narzędzia)
  - `ESP32/NOTES.md`
- **Wynik:** binarka `eczas-host` z podkomendami `synth`, `decode`, `selftest`, `board` (Plan §6), w tym `--pty` (openpty) i `--realtime`.
  `selftest` realizuje macierz S1–S15 z Planu §7 z kryteriami liczbowymi, drukuje tabelę i zwraca kod wyjścia. `--quick` to skrócona wersja < 30 s.
- **Test akceptacyjny:**
  ```
  cd ESP32 && tools/ci_host.sh                                   # zawiera: build/eczas-host selftest  -> exit 0, wszystkie PASS (S15 SKIP bez plików)
  build/eczas-host synth --fs 40000 --start 2026-11-30T10:30:00Z --duration 300 --cnr-db 25 -o /tmp/t.wav
  build/eczas-host decode -i /tmp/t.wav --fs 40000 --if 988.7    # linie FRM ze statusem OK i TIME 2026-11-30T10:3x:xxZ zgodne z /tmp/t.wav.truth.jsonl
  build/eczas-host board --source wav:/tmp/t.wav --nmea-out /tmp/n.txt
  grep -c '^\$GPRMC' /tmp/n.txt                                  # ≈ 300 (±3), sumy kontrolne poprawne (skrypt testowy liczy XOR)
  ```
  Test `test_cli_pty.sh`: `eczas-host board --source synth:… --realtime --pty` wypisuje ścieżkę pty, a odczyt 3 s z tej ścieżki daje ≥ 2 zdania `$GPRMC` z poprawnym checksumem.

---

## T06: Aplikacja ESP32 (wyłącznie HAL) — PlatformIO + ESP-IDF

- **Zależności:** T04 (stabilne `hal.h`). Do pełnej funkcji potrzebne T03.
- **Wolno dotykać:**
  - `ESP32/firmware/**` (`platformio.ini`, `CMakeLists.txt`, `sdkconfig.defaults`, `src/*`)
  - `ESP32/README.md` (sekcja firmware)
  - `ESP32/NOTES.md`
- **Wynik:**
  1. `platformio.ini`: `[env:esp32dev]`, `framework = espidf`, przypięta wersja `platform = espressif32 @ <x.y.z>` (zapisać, dlaczego ta). `board = esp32dev`, monitor 115200.
     `firmware/CMakeLists.txt` z `EXTRA_COMPONENT_DIRS ../core ../app`.
  2. HAL według Planu §4.5 i §4.6:
     - ADC: `adc_continuous` ADC1_CH6 (GPIO34), `ADC_ATTEN_DB_12`, 12 bit, 40 kHz, ramki DMA po 400 próbek. Znacznik czasu GPTimer w callbacku ISR, regresja próbka → µs. Odrzucenie pierwszych buforów. Pomiar rzeczywistego fs (log w STS i EVT).
     - LO: LEDC high-speed, `LEDC_TIMER_1_BIT`, `LEDC_USE_APB_CLK`, `freq_hz = 225989`, GPIO18. Po konfiguracji asercja `ledc_get_freq() == 225988` i odczyt rejestru dzielnika (część ułamkowa 0), błąd do EVT.
     - 1PPS: GPTimer 1 MHz, alarmy w ISR (IRAM), GPIO23 + LED4 GPIO26, impuls 100 ms.
     - UART2 TX GPIO17 (NMEA, 115200 domyślnie, Kconfig/define na 9600/4800), UART0 diag 115200.
     - LED-y GPIO21, 22 i 19.
     - WiFi i BT **nie inicjalizowane** (sprawdzić w `sdkconfig.defaults`).
  3. Zadania FreeRTOS: `dsp_task` (rdzeń 1, wysoki priorytet, ADC → demod), `app_task` (rdzeń 0: zdarzenia, NMEA po notyfikacji z ISR PPS, diag). Kolejki bez alokacji w ISR.
  4. `ESP32/firmware/README.md`: pinout, flashowanie (`pio run -t upload`, `pio device monitor`), lista oczekiwanych linii po starcie.
- **Test akceptacyjny:**
  ```
  pip install -U platformio
  cd ESP32/firmware && pio run -e esp32dev          # SUCCESS; brak ostrzeżeń w plikach src/ (sprawdzić log, -Werror dla src)
  cd ESP32 && tools/ci_host.sh                      # nadal zielone (core/app nietknięte poza ewentualnymi poprawkami zgłoszonymi w NOTES)
  grep -RE '#include *[<"](esp_|driver/|freertos/|soc/|hal/)' ESP32/core ESP32/app   # brak wyników
  ```
  Raport zawiera wynik `pio run` (rozmiar flash i RAM) oraz listę miejsc niezweryfikowanych bez sprzętu (np. rzeczywiste fs ADC).

---

## T07: Schemat KiCad (wariant A: głowica + płyta główna)

- **Zależności:** brak (tylko Plan §5). Może iść równolegle z T01–T06.
- **Wolno dotykać:** `ESP32/hardware/**`:
  - `kicad/esp32_eczas_ferrite.kicad_pro`
  - `kicad/esp32_eczas_ferrite.kicad_sch` (+ podarkusze)
  - `gen_schematic.py`
  - `netlist_spec.csv`
  - `check_netlist.py`
  - `bom.csv`
  - `schematic.pdf`
  - `README.md`
  - `ESP32/NOTES.md`
- **Wynik:**
  1. Instalacja KiCad ≥ 8 z `kicad-cli` (np. `add-apt-repository ppa:kicad/kicad-8.0-releases && apt install kicad`; przy innej wersji zapisać, jakiej użyto).
     Plik w formacie KiCad 8 (`(version 20231120)`, jak `KiCAD/1.0`), symbole z bibliotek standardowych osadzone w `lib_symbols`.
  2. Schemat generowany skryptem `gen_schematic.py` (python + `kiutils` lub własny writer S-expr). Dozwolony styl „etykieta przy każdym pinie”, czytelnie pogrupowany w bloki: HEAD, RF, MIX, AF, PWR, MCU, OUT.
     Arkusze: `HEAD` i `MAIN` (hierarchicznie albo dwie strony).
     - Elementy, wartości i sieci dokładnie według tabeli Planu §5.8. Pinout 74HC4053 według CD4053B (symbol `Analog_Switch:CD4053B` lub odpowiednik, Value = `74HC4053`).
     - ESP32-DevKitC V4 jako dwa `Conn_01x19`. Kolejność pinów zweryfikować z dokumentacją Espressif (DevKitC V4 user guide, złącza J2/J3); źródło zapisać w README.
     - Footprinty: SMD 0805/SOT-23/SOIC (dopuszczalne THT; zapisać wybór).
     - Notatki tekstowe na schemacie: reguły 1–8 z Planu §5.9, tabela L → C z §5.2, poziomy z §5.7, „R11 = 0 Ω przy > 100 dBµV/m”.
  3. `netlist_spec.csv` (ref, pin, net) z Planu §5.8. `check_netlist.py` porównuje go z netlistą eksportowaną przez `kicad-cli`.
  4. `bom.csv` i `schematic.pdf` eksportowane z `kicad-cli`.
  5. `hardware/README.md`: montaż, pomiar L, dobór C2, strojenie CT1 według STS, ustawianie RV1 na 0,8 V p-p, checklista uruchomienia (pomiar fs ADC, porównanie 1PPS z GPS według Planu §8 R1).
- **Test akceptacyjny:**
  ```
  cd ESP32/hardware && python3 gen_schematic.py                         # deterministyczny: drugi przebieg nie zmienia pliku (git diff --exit-code)
  kicad-cli sch erc --severity-error --exit-code-violations kicad/esp32_eczas_ferrite.kicad_sch   # exit 0
  kicad-cli sch export netlist -o /tmp/n.net kicad/esp32_eczas_ferrite.kicad_sch
  python3 check_netlist.py /tmp/n.net netlist_spec.csv                  # "0 differences", exit 0
  kicad-cli sch export pdf -o schematic.pdf kicad/esp32_eczas_ferrite.kicad_sch
  ```
  Ostrzeżenia ERC (nie błędy) wypisane i uzasadnione w README.

---

## T08 (opcjonalne): Wariant B — blok SI4735 jako fallback

- **Zależności:** T06, T07.
- **Wolno dotykać:**
  - `ESP32/hardware/**` (nowy arkusz `SI4735` lub osobny plik)
  - `ESP32/firmware/src/hal_si4735.{c,h}`
  - `ESP32/firmware/platformio.ini` (nowe env `esp32dev_si4735`)
  - `ESP32/README.md`
  - `ESP32/NOTES.md`
- **Wynik:**
  - Arkusz z SI4735-D60 według `KiCAD/1.0` (Y1 32,768 kHz, C 22p, LOUT → C 4µ7 → U3B).
  - I2C GPIO32/33, RST GPIO25 (Plan §5.10).
  - Sterownik: reset, tryb AM/LW, ładowanie patcha SSB z pliku dostarczonego przez użytkownika (patch **nie** commitowany; ścieżka i instrukcja w README), USB, BFO tak, aby nośna wypadła na 1000 Hz, AVC.
  - Konfiguracja rdzenia IF = 1000 Hz.
- **Test akceptacyjny:**
  - `pio run -e esp32dev_si4735` SUCCESS, a ERC i `check_netlist.py` dla nowego arkusza dają 0 błędów i 0 różnic.
  - `eczas-host selftest` z `--rx-model ssb --if 1000` (S1–S5) PASS.

---

## T09: Przegląd całości i poprawki

- **Zależności:** T01–T07 (T08, jeśli wykonane).
- **Wolno dotykać:**
  - wszystko w `ESP32/**`
  - `doc/esp32-analiza-i-plan.md` i `doc/esp32-kolejka.md` **tylko** przez dopisanie sekcji „Errata / stan po realizacji” na końcu
- **Wynik:**
  1. Przegląd zgodności z Planem: §3 (każde pole i kolejność), §4.5 (formaty linii, piny), §5.8 (netlista), §7 (każde kryterium).
     Rozbieżności poprawione albo opisane w Errata z uzasadnieniem.
  2. Przegląd kodu: brak alokacji w ścieżce DSP, brak `double` w gorącej pętli, brak UB (ASan/UBSan), ISR w IRAM, brak blokujących wywołań w ISR,
     overflow liczników (int64 µs, Q16 próbek przez ≥ 1 rok pracy: policzyć i wpisać).
  3. `ESP32/README.md`, końcowa wersja:
     - architektura;
     - build hosta i firmware;
     - użycie `eczas-host`;
     - procedura kalibracji `ECZAS_T0_OFFSET_US` i opóźnienia analogowego z GPS PPS;
     - znane ograniczenia (lustro DSB, brak AGC, fs ADC);
     - odnośniki do źródeł z Planu.
  4. Raport końcowy: tabela S1–S15 z liczbami, wynik `pio run`, wynik ERC, lista otwartych kwestii (minimum R1 z Planu §8).
- **Test akceptacyjny:**
  ```
  cd ESP32 && tools/fetch_samples.sh && tools/ci_host.sh      # exit 0, S15 wykonany (nie SKIP) i PASS
  cd ESP32/firmware && pio run -e esp32dev                    # SUCCESS
  cd ESP32/hardware && kicad-cli sch erc --severity-error --exit-code-violations kicad/esp32_eczas_ferrite.kicad_sch && python3 check_netlist.py ...   # exit 0
  git status --porcelain -- README.md doc/*.pdf KiCAD Eagle Firmware img LICENSE   # pusto (nic istniejącego nie zmieniono)
  ```

---

## T10: Recenzja Opus 5.5 high (ostatni krok kolejki)

- **Zależności:** T09. T08, jeśli został wykonany. Nic po T10 nie startuje, dopóki ta recenzja się nie skończy.
- **Kto:** jednorazowo Claude Opus 5.5 high. Nie implementuje poprawek i nie commituje.
- **Wolno dotykać:** tylko nowy plik `doc/esp32-recenzja-opus.md`. Reszta repo jest do odczytu, łącznie ze starym KiCad/Eagle/HEX/PDF, które w tym momencie jeszcze są w drzewie.
- **Wynik:**
  1. Opinia o kodzie i o rozwiązaniu: protokół, demodulator, aplikacja, narzędzie hosta, firmware HAL, schemat głowicy ferrytowej. Werdykt wprost: przyjąć albo poprawić.
  2. Lista zleceń dla Groka. Każde zlecenie: plik, co jest nie tak, jaka zmiana, jaki test ma to złapać. Brak zleceń jest dopuszczalnym wynikiem i musi być napisany wprost.
  3. Osobno: rzeczy, których nie da się rozstrzygnąć bez sprzętu albo bez GPS 1PPS. Tych nie zleca się jako poprawki kodu.
  4. **Koszt i platforma.** Domyślna płytka to ESP32-DevKitC V4 (ESP32-WROOM-32, dwa rdzenie Xtensa). Zostaje, chyba że inna gotowa płytka realnie ucina luty, liczbę części albo rachunek bez utraty dekodowania fazy. ESP32-C3 SuperMini jest tańszy (rzędu 1–2 USD wobec 2–4 USD za klona DevKitC), ale nie ucina żadnego lutu na płytce antenowej. Port nie jest darmowy: jeden rdzeń RISC-V 160 MHz zamiast dwóch, ADC ciągły tylko do 83 kHz i tylko na GPIO0–4 (ADC2 na C3 jest wadliwy w trybie ciągłym), brak GPIO22/23/26/34, LEDC wyłącznie low-speed (APB 80 MHz jest, więc 226 kHz da się wyliczyć od nowa). Sam fakt niższej ceny modułu nie jest powodem do przenosin. Pico i STM32 wolno porównać na tej samej zasadzie. W recenzji: lista zakupowa i werdykt „zostajemy” albo „przenosimy”, z jednym zdaniem co dokładnie odpadło. Przeniesienie jest zleceniem dla Groka.
  5. **Obowiązkowy punkt: T03 weszło na `main` z czerwonym `tools/ci_host.sh`.** Dyrygent świadomie nie kazał tego poprawiać wcześniej. Recenzent ma to ocenić i zlecić Grokowi konkretną poprawkę albo zmianę progu, jeśli próg jest fizycznie nie do utrzymania. Asercje nie zostały poluzowane. Commit `bead1e6`, notatka w `ESP32/NOTES.md`.
     - Release ctest: 13/15 zaliczone, padają `demod_snr` i `demod_offsets`. `demod_clean` 40/40 ramek, max |t0| 0,038 ms. `demod_real_wav`: 40/46 i 3/4 (próg 36 i 3). Godzina audio 40 kS/s w 2,1 s. LPF domyślnie 40 Hz.
     - `demod_snr`: koherentny CNR 15 dB = 60/60 (próg 99 %). Różnicowy CNR 15 dB = 16/60, czyli 27 % (próg 95 %). Koherentny CNR 10 dB = 2/60, czyli 3 % (próg 80 %). Autor demodulatora twierdzi, że po filtrze 40 Hz oko fazowe ma ~0,45 rad przy szumie różnicy ~0,16 rad, a Monte Carlo niefiltrowanego oka 36° kończy się koło 92 %; przy CNR 10 dB oko ma ~1,1 σ. Recenzent sprawdza, czy to ograniczenie filtru, czy słaby detektor (jedna próbka na bit, propagacja błędu).
     - `demod_offsets` przy CNR 20 dB: rampa 1 ms = 81 %, rampa 10 ms = 65 %, preambuła `0x680C` = 78 % (próg 99 %). IF ±30 Hz, dryf 0,1 Hz/s, D 32,4° i 39,6°, rampa 19 ms, odwrócony znak oraz AM 0,3 z DCC są ≥ 99 %. Korelator jest zszyty ze wzorcem trójkąta 19 ms, a `0x680C` siada na tym samym plateau co `0x5555`.
     - W werdykcie ma paść wprost: poprawić demodulator do progów z planu, albo które progi zmienić i dlaczego. Jedno i drugie jest zleceniem dla Groka.
  6. **Montaż i części.** Recenzent ocenia schemat także pod budowę w domu, nie pod produkcję seryjną. Liczą się trzy rzeczy, w tej kolejności: liczba punktów lutowniczych, dostępność na AliExpress (gotowy moduł zamiast rzadkiego SMD) i cena. Idealny układ to dwie płytki:
     - płytka cyfrowa, której się nie lutuje: ESP32-DevKit programowany jednym kablem, z wyprowadzeniami goldpin. Inny moduł z punktu 4 tylko wtedy, gdy werdykt platformy naprawdę przenosi projekt;
     - płytka antenowa, mała, z samym torem 225 kHz (pręt ferrytowy z modułu DCF, kondensator rezonansowy, ewentualnie jeden wzmacniacz i mieszacz), połączona z cyfrową krótkim przewodem albo goldpinem.
     W recenzji ma być liczba punktów lutowniczych na płytce antenowej, lista tego, czego nie lutować wcale (bo jest na kupionym module), i werdykt, czy obecny schemat da się do tego uprościć. Jeśli da się wyciąć układ scalony, filtr albo stabilizator na rzecz gotowego modułu bez utraty dekodowania fazy, to jest zlecenie dla Groka.
  7. **Selftest T05 nie domyka kilku wierszy planu.** Progi DEFER z punktu 5 zostały zmierzone jeszcze raz i nie są poluzowane. Recenzent ma osobno ocenić te obejścia z `ESP32/NOTES.md` (sekcja T05) i zlecić poprawkę, jeśli wynik jest za miękki:
     - S7: slip na ramce 6 jest odrzucany, ale ten sam slip na ramce 4 składa się w fałszywy czas `OK_RS`. Test patrzy tylko na ramkę 6.
     - S8: zły CRC w kodeku to `BAD_CRC`, ale tryb BOTH przez naprawę różnicową wypisuje `OK_RS` z poprawną sekundą. Wiersz zalicza się, gdy zegar nie skoczy na złą sekundę, a nie gdy w logu jest `BAD_CRC`.
     - S9: 4–6 błędnych nibli RS jest naprawiane do prawdziwego czasu, zamiast być odrzucone. Warunek zaliczenia to „brak złego UTC”, nie „ramka odrzucona”.
     - S6: ±50 ppm nie idzie przez demodulator dłużej niż około 45 s, bo siatka korelacji gubi ramki. 1PPS i holdover są liczone z timekeepera na indeksach syntezatora, nie z pełnego toru audio.
     - W `demod.c` około linii 820 jest nieużywana zmienna `st`. GCC to łyka, clang z `-Werror` nie. Plik nie był ruszany.
  8. **Firmware T06 zbudowało się, ale nie było na płytce.** `pio run -e esp32dev` na `espressif32@6.13.0` / ESP-IDF 5.5.3: RAM 113692 B, flash 263263 B. WiFi i BT wyłączone w sdkconfig. Dwa miejsca do oceny, bez zlecenia „przepisz HAL”, chyba że recenzent widzi realny błąd:
     - `ledc_get_freq` zaokrągla 225988,70 Hz do 225989, więc normalny start wypisze `EVT,LO ledc_get_freq 225989 expected 225988`, mimo że dzielnik rejestru to 177,0 (`0xB100`). Oczekiwane 225988 z planu i odczyt API się rozmijają.
     - `src/no_wifi_stub.h` jest włączany tylko do `wifi_default_ap.c`, bo IDF 5.5.3 kompiluje ten plik także przy wyłączonym WiFi i na ESP32 wywala się na braku typu. Nic nie woła `esp_wifi_init`.
- **Test akceptacyjny:** plik recenzji istnieje, ma werdykt i listę zleceń (albo jawne „brak zleceń”). `tools/ci_host.sh` nie jest ruszany przez tego recenzenta.

Po T10 dyrygent oddaje zlecenia z recenzji Grokowi 4.7 extra high (`grok-4.7-xhigh`), pojedynczo i synchronicznie. Grok poprawia, testuje i commituje. Opus do poprawek nie wraca. Porządki w starym drzewie (KiCad, Eagle, HEX i reszta, która nie jest już potrzebna) są dopiero po tych poprawkach, żeby recenzja jeszcze widziała materiał źródłowy.

---

## Graf zależności

```
T01 ──> T02 ──> T03 ──> T04 ──> T05
                         └────> T06 ──> T08 (opc.)
T07 (niezależne) ───────────────────────^
T01..T07 ──> T09 ──> T10 (Opus 5.5 high, ostatni krok)
                 T10 zlecenia ──> Grok 4.7 extra high, potem porządki w starym drzewie
```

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

Zlecenia Z01–Z08 z recenzji są na `main`. `tools/ci_host.sh` i pełny `selftest` wychodzą 0. Szczegóły progów, budżetu naprawy, kolejki między rdzeniami i zdjętej diody D5 są w erracie planu pod tym samym tytułem. Ze starego drzewa wypadły `KiCAD/`, `Eagle/`, `Firmware/` i `img/`. Zostały cztery PDF-y opisu sygnału, na które powołuje się plan.
