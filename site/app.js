import {
  parseSerialLine,
  buildDemoFrameHex,
  parseSsbPatchFile,
  diagnoseSsbPatchFile,
  buildUsbModeCommand,
  buildSsbPatchCommands,
  buildUsbAudioToggleCommands,
} from './parser.js';
import { createAudioMonitor } from './audio_denoiser.js';

const BOARDS = {
  'ats-mini': {
    manifest: './manifest-ats-mini.json',
    binUrl: 'https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest/download/eczas-ats-mini-v4-merged.bin',
    cliPs: '.\\tools\\flash.ps1',
    cliSh: './tools/flash.sh',
  },
  xiao: {
    manifest: './manifest.json',
    binUrl: 'https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest/download/eczas-xiao-esp32s3-merged.bin',
    cliPs: '.\\tools\\flash.ps1 -Board xiao',
    cliSh: './tools/flash.sh --board xiao',
  },
};

const I18N = {
  pl: {
    nav_flash: '⚡ Wgrywanie',
    nav_monitor: '📡 Monitor USB',
    nav_simulator: '🖥️ Symulator',
    nav_quickstart: 'Start w 10 min',
    nav_releases: 'Wydania',
    board_recommended: 'Polecana',
    board_diy: 'DIY',
    board_ats_desc: 'Gotowe radio + 1 kabelek',
    board_xiao_desc: 'Własna płytka HEAD + MAIN',
    flash_eyebrow: 'Bez instalacji • Chrome / Edge / Opera',
    flash_title: 'Zegar atomowy e‑CzasPL w 1 klik',
    hero_lead_ats: 'Zamień kieszonkowe radio ATS-Mini V4 w zegar synchronizowany sygnałem czasu PCSK-225 (225 kHz) z Solca Kujawskiego — Jedynka AM działa od razu.',
    hero_lead_xiao: 'Wgraj firmware na stacjonarny odbiornik XIAO ESP32-S3 dla sygnału czasu PCSK-225 (225 kHz) — z wyjściem 1PPS, NMEA i 4 diodami statusu.',
    flash_step1_ats: 'Podłącz <strong>ATS-Mini V4</strong> i wgraj firmware',
    flash_step1_xiao: 'Podłącz <strong>XIAO</strong> przez USB-C',
    flash_step2_ats: 'Wgraj <strong>Patch SSB</strong> poniżej (wymagany!)',
    flash_step2_xiao: 'Wybierz port <code>USB JTAG/serial</code>',
    flash_step3_ats: '<strong>Gotowe</strong> — zegar e-CzasPL działa',
    flash_step3_xiao: '<strong>Gotowe</strong> — otwórz Monitor USB',
    flash_btn: 'Wgraj firmware (1 klik)',
    flash_unsupported: 'Twoja przeglądarka nie obsługuje Web Serial (użyj Chrome, Edge, Opera lub Brave albo skryptu CLI poniżej).',
    flash_not_allowed: 'Wgrywanie przez przeglądarkę wymaga połączenia HTTPS (lub localhost).',
    flash_dl_bin: '↓ Pobierz .bin',
    flash_ats_guide: 'Przewodnik krok po kroku',
    flash_simulator: '🖥️ Symulator ekranu',
    show_ats_caption: 'Prawdziwy interfejs firmware — renderowany na żywo',
    show_ats_f1: 'Ekran 320×170 PL',
    show_ats_f2: 'Jedynka AM + e-CzasPL',
    show_ats_f3: 'Auto-synchr. :57',
    show_ats_sim: 'Otwórz symulator 320×170 →',
    show_ats_wiring: 'Schemat lutowania',
    show_xiao_caption: 'Stacjonarny odbiornik HEAD + MAIN (Rev 2.2)',
    show_xiao_f1: '1PPS + NMEA UART',
    show_xiao_f2: '4 diody LED',
    show_xiao_docs: 'Montaż i pliki produkcyjne ↓',
    ats_prev_title: 'Modyfikacja sprzętowa ATS-Mini V4 (1 kabelek do Pin 19 = IO11)',
    disc_tag_15min: '~15 min',
    ats_prev_desc: 'Polskie Radio Jedynka 225 kHz AM działa od razu bez lutowania. Aby odbierać czas atomowy e-CzasPL w ESP32-S3, podłącz audio z gniazda 3,5 mm (Wariant A — duże pady) lub z <strong>SI4732 Pin 1 (LOUT)</strong> przez 1 kΩ (Wariant B — 1 kabelek) do <strong>Pin 19 = IO11</strong> (5. pad od lewej na dolnej krawędzi ESP32-S3-WROOM-1). Kliknij rysunek, aby otworzyć go w pełnej rozdzielczości HD.',
    ats_open_hd: 'Otwórz schemat HD (PNG)',
    ats_open_pdf: 'Schemat KiCad 10 (PDF, 0/0 ERC)',
    hw_diy_title: 'Montaż odbiornika XIAO ESP32-S3 (HEAD + MAIN, 4 kroki)',
    step1_t: 'Cewka L1',
    step1_d: 'Przylutuj 2 wyprowadzenia anteny ferrytowej (~1,5 mH z modułu DCF77) do padów <code>L1</code> na płytce <code>HEAD</code>. Trymer <code>CT1</code> nie jest wymagany (DNP).',
    step2_t: 'Kabelek 3-pin HEAD↔MAIN',
    step2_d: 'Połącz złącza <code>J1</code> ↔ <code>J2</code> kablem 3-żyłowym w ekranie (0,5–2 m: <code>+5V_HEAD</code>, sygnał, <code>GND</code>), aby odsunąć antenę od zakłóceń komputera.',
    step3_t: 'XIAO ESP32-S3',
    step3_d: 'Wlutuj 2 listwy żeńskie 1×7 w miejsce <code>U5</code> na płytce <code>MAIN</code> i wepnij moduł <strong>Seeed Studio XIAO ESP32-S3</strong> portem USB-C w stronę górnej krawędzi.',
    step4_t: 'USB-C + 1 klik',
    step4_d: 'Podłącz przewód USB-C, kliknij <strong>„Wgraj firmware (1 klik)”</strong> u góry strony i obróć pręt ferrytowy na najlepszy CNR.',
    head_cap: 'Antena ferrytowa L1 + wtórnik JFET (9 SMD JLCPCB)',
    main_cap: 'Odbiornik RF/IF 15,6 kHz + wyjście audio J6 + 4 LED + XIAO ESP32-S3 (50 SMD JLCPCB)',
    dl_head_zip: 'Pakiet HEAD (JLCPCB PCBA)',
    dl_main_zip: 'Pakiet MAIN (JLCPCB PCBA)',
    hw_docs_link: 'Instrukcja JLCPCB i BOM',
    cli_title: 'Instrukcja bootloadera (BOOT) i wgrywanie z terminala (CLI)',
    cli_desc: 'Ten sam obraz <code>.bin</code> wgrasz jednym poleceniem z katalogu repozytorium:',
    fallback_title: 'Brak obsługi Web Serial w tej przeglądarce (np. Firefox / Safari)',
    fallback_desc: 'Otwórz stronę w Chrome/Edge lub wgraj firmware poleceniem CLI (rozwinięte poniżej).',
    flash_boot_tip_ats: '<strong>BOOT (ATS-Mini V4):</strong> gdyby port nie reagował, przytrzymaj wciśnięte pokrętło enkodera (lub przycisk BOOT / GPIO0) przy włączaniu zasilania lub podłączaniu USB-C.',
    flash_boot_tip_xiao: '<strong>BOOT (XIAO):</strong> gdyby port nie reagował, przytrzymaj przycisk <strong>BOOT (B)</strong> na XIAO, wciśnij i puść <strong>RESET (R)</strong>, a następnie puść <strong>BOOT</strong>.',
    mon_title: 'Monitor na żywo',
    mon_eyebrow: 'USB-C • 115200 baud • Web Serial',
    mon_connect: 'Połącz przez USB',
    mon_disconnect: 'Rozłącz',
    mon_demo: 'Tryb Demo',
    mon_demo_stop: 'Zatrzymaj Demo',
    conn_disconnected: 'Rozłączono',
    conn_connected: 'Połączono (USB)',
    conn_demo: 'Tryb Demo',
    clock_local_label: 'Czas lokalny (Polska)',
    clock_waiting: 'Oczekiwanie na sygnał 225 kHz…',
    clock_utc: 'UTC:',
    clock_age: 'Wiek ramki:',
    prog_title: 'Minuta • ramka e-CzasPL co 3 s',
    sig_title: 'Sygnał 225 kHz (CNR)',
    sig_hint: 'Obracaj pręt ferrytowy prostopadle do kierunku na Solec Kujawski, aby uzyskać maksymalny CNR i najmniejszy szum fazy.',
    sig_none: 'Brak danych',
    sig_weak: 'Słaby — obróć antenę',
    sig_fair: 'Dostateczny',
    sig_good: 'Dobry',
    sig_great: 'Świetny',
    met_phase: 'Szum fazy RMS',
    met_fif: 'IF (cel 988,70 Hz)',
    met_adc: 'ADC RMS (min..max)',
    met_last_frm: 'Ostatnia ramka',
    tab_ats: '📻 ATS-Mini V4',
    tab_audio: '🎧 Audio & Odszumianie',
    tab_wifi: '📶 Wi-Fi & Serwer NTP',
    tab_diag: '🛠️ Diagnostyka (LED & Konsola)',
    ats_card_title: 'Radio ATS-Mini V4 (SI4732)',
    ats_card_eyebrow: 'SI4732-A10 (I2C) • LCD 320×170 (ST7789/GC9307) • ADC2 IO11',
    ats_patch_none: 'Patch SSB: brak',
    ats_patch_ok: 'Patch SSB: wgrany (NVS)',
    ats_met_mode: 'Tryb / Częstotliwość',
    ats_met_rf: 'SI4732 RSSI / SNR',
    ats_met_bfo: 'BFO / Głośność / Głośnik',
    ats_met_adc: 'Audio na IO11 (Pin 19)',
    ats_btn_am: 'Jedynka 225 kHz AM',
    ats_btn_eczas: 'e-CzasPL 224 kHz USB',
    ats_btn_lw: 'Fale długie (LW)',
    ats_btn_spk: 'Głośnik',
    ats_patch_title: 'Patch SSB SI4732',
    ats_patch_required_badge: 'Wymagany do zegara',
    ats_patch_required_desc: '<strong>Bardzo ważne:</strong> bez tego patcha <strong>nie działa funkcja zegara e-CzasPL (225 kHz)</strong> — radio odbiera wtedy tylko zwykłe AM (Jedynka 225 kHz).',
    ats_patch_dl_btn: 'Pobierz patch_full.h',
    ats_patch_hint: 'Połącz ATS-Mini V4 przez USB, aby wgrać <code>patch_full.h</code>. Plik jest przetwarzany wyłącznie lokalnie w Twojej przeglądarce.',
    ats_patch_upload: 'Wybierz plik (.h / .bin)',
    ats_patch_clear: 'Usuń patch z NVS',
    ats_patch_s1_t: 'Pobierz <code>patch_full.h</code>',
    ats_patch_s1_d: 'Otwórz link i zapisz plik (<code>Ctrl+S</code> jako <code>patch_full.h</code>).',
    ats_patch_s2_t: 'Połącz radio przez USB',
    ats_patch_s2_d: 'Po wgraniu firmware kliknij poniżej i wybierz port radia.',
    ats_patch_s3_t: 'Upuść plik — gotowe',
    ats_patch_s3_d: 'Przeciągnij <code>patch_full.h</code> poniżej. Radio zapisze patch w pamięci i uruchomi zegar.',
    ats_patch_drop: 'Przeciągnij tutaj patch_full.h',
    ats_patch_drop_sub: 'lub kliknij, aby wybrać plik z dysku (.h / .bin)',
    ats_patch_drop_off: 'Najpierw kliknij „Połącz przez USB” w kroku 2 powyżej.',
    ats_patch_err_html: 'Wygląda na zapisaną stronę HTML! Pobierz plik bezpośrednio z linku <strong>Pobierz patch_full.h</strong> powyżej (<code>Ctrl+S</code>).',
    ats_patch_err_compressed: 'Wygląda na wersję skompresowaną lub zły plik. Użyj pliku <code>patch_full.h</code> z linku powyżej.',
    ats_patch_err_empty: 'Plik jest pusty — wybierz pobrany plik <code>patch_full.h</code> (lub <code>.bin</code>).',
    ats_patch_err_too_large: 'Plik jest za duży (ponad 16 KB danych patcha). Użyj <code>patch_full.h</code> z linku powyżej.',
    ats_patch_sending: 'Wysyłanie patcha SSB ({len} B, CRC {crc})… {pct}%',
    ats_patch_sent: 'Wysłano patch SSB ({len} B, CRC {crc}) — czekam na potwierdzenie zapisu w NVS…',
    ats_patch_saved: '✅ Patch SSB zapisany w NVS i aktywny (e-CzasPL 225 kHz).',
    ats_patch_auto_time: '✅ Patch SSB zapisany w NVS! ATS-Mini V4 uruchamia się ponownie w trybie Plug &amp; Play <strong>Czas (NMEA 0183)</strong> (USB 303A:4002) — Web Serial nie jest już potrzebny. Tryb USB możesz w każdej chwili zmienić z powrotem na <strong>Monitor</strong>, <strong>Radio</strong> lub <strong>Radio + Czas</strong> w menu LCD ATS-Mini („Tryb USB”) albo komendą <code>USB MODE ...</code>.',
    ats_patch_err_fw: 'Radio odrzuciło patch ({why}). Użyj pliku <code>patch_full.h</code> z linku powyżej.',
    ats_patch_moved_note: 'Patch SSB SI4732 (wymagany do działania zegara e-CzasPL) wgrywasz bezpośrednio w zakładce <strong>⚡ Wgrywanie</strong>.',
    ats_goto_flash_patch: '⚡ Wgraj Patch SSB →',
    tab_usb: '🔌 Tryb USB (Plug & Play)',
    usb_title: 'Tryb USB (Plug & Play Linux + Windows)',
    usb_eyebrow: 'ESP32-S3 USB-OTG • TinyUSB • bez sterowników',
    usb_m_monitor: 'Monitor (domyślny)',
    usb_m_monitor_d: 'Ta strona: CLI, telemetria, patch SSB, audio AUD.',
    usb_m_time: 'Czas (NMEA)',
    usb_m_time_d: 'Czyste $GPZDA + $GPRMC co 1 s: gpsd / chrony, Meinberg NTP, NMEATime2.',
    usb_m_radio: 'Radio (Audio UAC1)',
    usb_m_radio_d: 'Mikrofon USB 16 kHz / 16 bit / mono — bez portu COM.',
    usb_m_radio_time: 'Radio + Czas (Composite)',
    usb_m_radio_time_d: 'Jednocześnie mikrofon USB i port NMEA (IAD) jednym kablem.',
    usb_note: 'Po zmianie trybu radio zapisuje wybór w NVS i restartuje się — komputer wykryje nowe urządzenie USB (nowy PID). W trybach Czas i Radio+Czas ta strona nadal może wysłać <code>USB MODE MONITOR</code>.',
    usb_boot_btn: '⚙️ Tryb BOOT (wgrywanie)',
    usb_boot_hint: 'Wysyła <code>BOOTLOADER</code> → ROM ESP32-S3 (port „USB JTAG/serial”, 303A:1001). W Web Flasherze wybierz potem ten nowy port. Bez portu COM: menu ATS-Mini „Tryb wgrywania (BOOT)” lub przycisk BOOT.',
    usb_switching: '🔄 Przełączanie na „{mode}” — radio zapisuje NVS i restartuje USB. Port zniknie na chwilę; po ponownym wykryciu możesz połączyć się znowu (tryby z CDC) albo wybrać urządzenie audio „e-CzasPL 225kHz Radio”.',
    usb_already: 'Tryb „{mode}” jest już aktywny.',
    usb_boot_sent: '⚙️ Radio wchodzi w tryb BOOT (ROM). Otwórz zakładkę „Wgrywanie” i wybierz port „USB JTAG/serial debug unit” (303A:1001).',
    usb_reboot_disconnected: 'Urządzenie USB uruchamia się ponownie (zmiana trybu) — to normalne. Połącz ponownie, gdy pojawi się nowy port.',
    usb_pill_unknown: 'USB: —',
    show_ats_patch: '⚠️ Patch SSB — wymagany do zegara ↓',
    flash_boot_note: 'Radio ma już firmware v2.2+? Najpierw wejdź w <strong>Tryb BOOT</strong> (ATS-Mini: MENU PROJEKTU → „Tryb wgrywania (BOOT)”, albo Monitor USB → 🔌 Tryb USB → ⚙️ Tryb BOOT), potem kliknij „Wgraj” i wybierz port <code>USB JTAG/serial debug unit</code>.',
    audio_title: 'Polskie Radio Jedynka AM — odsłuch i odszumianie',
    audio_eyebrow: 'Zegar 225 kHz + Jedynka AM jednocześnie (Rev 2.2)',
    audio_demo_start: '▶ Testuj odsłuch (Demo)',
    audio_demo_stop: '■ Zatrzymaj test odsłuchu',
    rx_mode_label: 'Tryb odbioru (ESP32-S3)',
    rx_ctrl_disconnected: 'Połącz przez USB-C, aby przełączać tryb odbioru i wyjścia audio.',
    rx_ctrl_connected: 'Sterowanie na żywo przez komendy USB-Serial.',
    mode_time: 'Zegar 225 kHz (wąskie IF)',
    mode_radio: 'Zegar + Jedynka AM (szerokie IF)',
    grp_device: 'Na urządzeniu (ESP32-S3)',
    grp_browser: 'W przeglądarce (0% obciążenia ESP32)',
    sw_usb_label: 'Odsłuch na żywo przez USB',
    sw_usb_sub: '8 kHz G.711 µ-law → Web Audio. Domyślnie WYŁ.',
    sw_pin_label: 'Wyjście audio J6 AUDIO_OUT (D2 / GPIO3)',
    sw_pin_sub: 'Analogowe PWM 312,5 kHz + filtr RC na płytce MAIN Rev 2.2.',
    sw_esp_dnr_label: 'ESP32 Noise Blanker (DNR)',
    sw_esp_dnr_sub: 'Tłumi trzaski impulsowe na kanale AM 8 kHz. Domyślnie WYŁ.',
    sw_dsp_label: 'Odszumianie DSP (DNR)',
    sw_dsp_sub: 'Pasmo mowy 300–3100 Hz + Auto-Notch (100 Hz, 989 Hz, 4,2 kHz).',
    sw_ai_label: 'Odszumianie AI mowy',
    sw_ai_sub: 'Eksperymentalna widmowa bramka mowy w Web Audio API.',
    details_tech: 'Szczegóły techniczne',
    audio_honest_note: '<strong>Rev 2.2 na żywo:</strong> Jednoczesny odbiór <strong>Polskiego Radia Program I (Jedynka, AM na 225 kHz)</strong> i <strong>zegara atomowego e-CzasPL (PM na 225 kHz)</strong> działa na pojedynczym XIAO ESP32-S3. W trybie szerokopasmowym (LO = 215,05 kHz, IF = 9,95 kHz) DSP rozdziela kanał zegara (DDC → 988,7 Hz) oraz obwiednię AM 8 kHz (ortogonalną do modulacji fazy ±1 rad) na sprzętowe wyjście <code>J6 AUDIO_OUT (D2/GPIO3)</code> i opcjonalny strumień USB. Oba filtry Web Audio (DSP DNR i AI mowy) działają w 100% lokalnie w przeglądarce (domyślnie WYŁ, 0% obciążenia ESP32).',
    wifi_title: 'Serwer Wi-Fi, Web Radio i NTP',
    wifi_eyebrow: 'Opcjonalny • domyślnie WYŁ • HTTP + /radio.wav + NTP UDP:123',
    wifi_st_off: 'WYŁ',
    wifi_st_ap: 'AP',
    wifi_st_connecting: 'Łączenie…',
    wifi_st_connected: 'Połączono',
    wifi_sw_label: 'Włącz serwer Wi-Fi',
    wifi_sw_sub: 'Domyślnie WYŁ (cisza RF na 225 kHz). Bez zapisanej sieci startuje własny AP: <code>eczas-ats-mini-serwer</code> (XIAO: <code>eCzas-225kHz</code>).',
    wifi_sync_info: '⏱️ ATS-Mini V4 co godzinę o <strong>xx:57</strong> wstrzymuje Wi-Fi i nasłuchuje e-CzasPL, a po zweryfikowanej ramce (CRC OK, najpóźniej o xx:00) wznawia HTTP i NTP.',
    wifi_creds_title: 'Zapisz własną sieć Wi-Fi (SSID i hasło)',
    wifi_ssid_label: 'Nazwa sieci Wi-Fi (SSID)',
    wifi_pass_label: 'Hasło (puste = sieć otwarta)',
    wifi_save_btn: 'Zapisz sieć i połącz',
    wifi_link_dash: 'Panel WWW (zegar i status)',
    wifi_link_radio: 'Strumień audio (telefon / VLC)',
    wifi_link_ntp: 'Serwer czasu NTP Stratum 1',
    wifi_honest_note: '<strong>Cisza RF przede wszystkim:</strong> Wi-Fi jest <strong>domyślnie WYŁĄCZONE przy każdym starcie</strong>, a po włączeniu pracuje z obniżoną mocą <strong>11 dBm</strong> na rdzeniu Core 0 (bez konfliktu z <code>ADC1_CH0 / GPIO1</code>). Dla najwyższego CNR na falach długich 225 kHz trzymaj płytkę antenową <code>HEAD</code> w odległości <strong>1–2 m</strong> od płytki <code>MAIN</code> z XIAO ESP32-S3.',
    leds_title: 'Diody statusowe',
    leds_sub: 'D1–D4 płytki MAIN (odwzorowane z telemetrii)',
    led_frm_desc: 'Ramka (D1)',
    led_dcd_desc: 'Nośna (D2)',
    led_fix_desc: 'Zegar OK (D3)',
    led_pps_desc: 'Impuls 1 Hz (D4)',
    cmd_send: 'Wyślij',
    state_off: 'WYŁ',
    state_on: 'WŁ',
    chain_bypass: 'Tor: Surowy (bypass)',
    chain_dsp: 'Tor: DSP (DNR)',
    chain_ai: 'Tor: AI mowy',
    chain_both: 'Tor: DSP + AI mowy',
    log_all: 'Wszystkie',
    log_autoscroll: 'Autoprzewijanie',
    log_pause: 'Pauza',
    log_resume: 'Wznów',
    log_copy: 'Kopiuj',
    log_copied: 'Skopiowano!',
    log_clear: 'Wyczyść',
    hw_ats_link: 'Przewodnik ATS-Mini V4',
    footer_hw: 'Sprzęt DIY (XIAO)',
    footer_left: 'Odbiornik czasu e-CzasPL 225 kHz (PCSK-225, GUM / Solec Kujawski) • Open Source',
    tz_winter: 'CET (zimowy UTC+1)',
    tz_summer: 'CEST (letni UTC+2)',
    clip_warn: 'PRZESTEROWANIE!',
    a_home: 'e-CzasPL 225 kHz — strona główna',
    a_fw_version: 'Wersja firmware (manifest ESP Web Tools)',
    a_board_select: 'Wybór płytki / odbiornika',
    a_steps: '3 kroki',
    a_board_preview: 'Podgląd wybranej płytki',
    a_open_sim: 'Otwórz symulator ekranu ATS-Mini V4',
    a_img_main_xiao: 'Płytka główna MAIN 94x56 mm z XIAO ESP32-S3 (widok od góry)',
    a_open_wiring: 'Otwórz pełny schemat lutowania ATS-Mini V4 (2400×1500)',
    a_img_wiring: 'Schemat podłączenia modyfikacji e-CzasPL na płycie ATS-Mini V4 (Pin 19 IO11)',
    a_img_head: 'Płytka antenowa HEAD 45x28 mm (widok od góry)',
    a_img_main: 'Płytka główna MAIN 94x56 mm (widok od góry)',
    a_cnr_meter: 'Poziom CNR w dB',
    a_mon_panels: 'Panele monitora',
    a_ats_mode: 'Tryb radia ATS-Mini V4',
    a_ats_bfo_vol: 'BFO i głośność ATS-Mini V4',
    a_rx_mode: 'Tryb odbioru',
    a_led_d1: 'D1 (GPIO2) — odebrana ramka czasu (500 ms)',
    a_led_d2: 'D2 (GPIO4) — wykryta nośna 225 kHz',
    a_led_d3: 'D3 (GPIO5) — synchronizacja czasu (FIX)',
    a_led_d4: 'D4 (GPIO6) — impuls sekundowy 1PPS (100 ms)',
    a_log_filter: 'Filtr logów',
    a_docs: 'Dokumentacja',
  },
  en: {
    nav_flash: '⚡ Flash',
    nav_monitor: '📡 USB Monitor',
    nav_simulator: '🖥️ Simulator',
    nav_quickstart: '10-Min Start',
    nav_releases: 'Releases',
    board_recommended: 'Recommended',
    board_diy: 'DIY',
    board_ats_desc: 'Off-the-shelf radio + 1 wire',
    board_xiao_desc: 'Custom HEAD + MAIN boards',
    flash_eyebrow: 'Zero install • Chrome / Edge / Opera',
    flash_title: 'e‑CzasPL atomic clock in 1 click',
    hero_lead_ats: 'Turn the ATS-Mini V4 pocket radio into a clock disciplined by the PCSK-225 time signal (225 kHz) from Solec Kujawski — Jedynka AM works out of the box.',
    hero_lead_xiao: 'Flash the stationary XIAO ESP32-S3 receiver for the PCSK-225 time signal (225 kHz) — with 1PPS, NMEA output and 4 status LEDs.',
    flash_step1_ats: 'Connect <strong>ATS-Mini V4</strong> &amp; flash firmware',
    flash_step1_xiao: 'Plug in <strong>XIAO</strong> via USB-C',
    flash_step2_ats: 'Upload <strong>SSB Patch</strong> below (required!)',
    flash_step2_xiao: 'Pick the <code>USB JTAG/serial</code> port',
    flash_step3_ats: '<strong>Done</strong> — e-CzasPL clock works',
    flash_step3_xiao: '<strong>Done</strong> — open USB Monitor',
    flash_btn: 'Flash firmware (1 click)',
    flash_unsupported: 'Your browser does not support Web Serial (use Chrome, Edge, Opera, or Brave, or the CLI scripts below).',
    flash_not_allowed: 'Browser flashing requires HTTPS (or localhost).',
    flash_dl_bin: '↓ Download .bin',
    flash_ats_guide: 'Step-by-step guide',
    flash_simulator: '🖥️ LCD Simulator',
    show_ats_caption: 'The real firmware UI — rendered live',
    show_ats_f1: '320×170 Polish LCD',
    show_ats_f2: 'Jedynka AM + e-CzasPL',
    show_ats_f3: 'Auto-sync :57',
    show_ats_sim: 'Open 320×170 simulator →',
    show_ats_wiring: 'Wiring diagram',
    show_xiao_caption: 'Stationary HEAD + MAIN receiver (Rev 2.2)',
    show_xiao_f1: '1PPS + NMEA UART',
    show_xiao_f2: '4 status LEDs',
    show_xiao_docs: 'Assembly & production files ↓',
    ats_prev_title: 'ATS-Mini V4 hardware mod (1 wire to Pin 19 = IO11)',
    disc_tag_15min: '~15 min',
    ats_prev_desc: 'Polskie Radio Jedynka 225 kHz AM works out-of-the-box without soldering. To decode e-CzasPL atomic time inside ESP32-S3, wire audio from the 3.5 mm jack (Variant A — large pads) or <strong>SI4732 Pin 1 (LOUT)</strong> via 1 kΩ (Variant B — 1 wire) to <strong>Pin 19 = IO11</strong> (5th bottom-edge pad from the left on ESP32-S3-WROOM-1). Click the diagram for full HD.',
    ats_open_hd: 'Open HD diagram (PNG)',
    ats_open_pdf: 'KiCad 10 schematic (PDF, 0/0 ERC)',
    hw_diy_title: 'Assemble the XIAO ESP32-S3 receiver (HEAD + MAIN, 4 steps)',
    step1_t: 'L1 Ferrite Coil',
    step1_d: 'Solder the 2 leads of the ~1.5 mH ferrite rod coil (e.g. from a DCF77 module) to <code>L1</code> on <code>HEAD</code>. Trimmer <code>CT1</code> is optional (DNP).',
    step2_t: '3-pin HEAD↔MAIN Cable',
    step2_d: 'Connect <code>J1</code> ↔ <code>J2</code> with a shielded 3-wire cable (0.5–2 m: <code>+5V_HEAD</code>, signal, <code>GND</code>) to keep the antenna away from PC noise.',
    step3_t: 'XIAO ESP32-S3',
    step3_d: 'Solder two 1×7 female headers into <code>U5</code> on <code>MAIN</code> and plug in <strong>Seeed Studio XIAO ESP32-S3</strong> with USB-C facing the top edge.',
    step4_t: 'USB-C + 1 click',
    step4_d: 'Plug in USB-C, click <strong>“Flash firmware (1 click)”</strong> at the top, and rotate the ferrite rod for peak CNR.',
    head_cap: 'L1 ferrite tank + JFET follower (9 JLCPCB SMDs)',
    main_cap: '15.6 kHz RF/IF frontend + J6 audio out + 4 LEDs + XIAO ESP32-S3 (50 JLCPCB SMDs)',
    dl_head_zip: 'HEAD bundle (JLCPCB PCBA)',
    dl_main_zip: 'MAIN bundle (JLCPCB PCBA)',
    hw_docs_link: 'JLCPCB guide & BOM',
    cli_title: 'Bootloader (BOOT) tips & flashing from the terminal (CLI)',
    cli_desc: 'Flash the exact same <code>.bin</code> image with one command from the repository root:',
    fallback_title: 'Web Serial is unavailable in this browser (e.g. Firefox / Safari)',
    fallback_desc: 'Open this page in Chrome/Edge, or flash with the CLI command (expanded below).',
    flash_boot_tip_ats: '<strong>BOOT (ATS-Mini V4):</strong> if the port does not respond, hold the rotary encoder push-button (or BOOT / GPIO0) while powering on or plugging in USB-C.',
    flash_boot_tip_xiao: '<strong>BOOT (XIAO):</strong> if the port does not respond, hold <strong>BOOT (B)</strong> on XIAO, press & release <strong>RESET (R)</strong>, then release <strong>BOOT</strong>.',
    mon_title: 'Live Monitor',
    mon_eyebrow: 'USB-C • 115200 baud • Web Serial',
    mon_connect: 'Connect USB',
    mon_disconnect: 'Disconnect',
    mon_demo: 'Demo Mode',
    mon_demo_stop: 'Stop Demo',
    conn_disconnected: 'Disconnected',
    conn_connected: 'Connected (USB)',
    conn_demo: 'Demo Mode',
    clock_local_label: 'Local time (Poland)',
    clock_waiting: 'Waiting for 225 kHz signal…',
    clock_utc: 'UTC:',
    clock_age: 'Frame age:',
    prog_title: 'Minute • e-CzasPL frame every 3 s',
    sig_title: '225 kHz Signal (CNR)',
    sig_hint: 'Rotate the ferrite rod perpendicular to Solec Kujawski to maximize CNR and minimize phase noise.',
    sig_none: 'No data',
    sig_weak: 'Weak — rotate antenna',
    sig_fair: 'Fair',
    sig_good: 'Good',
    sig_great: 'Excellent',
    met_phase: 'Phase RMS noise',
    met_fif: 'IF (target 988.70 Hz)',
    met_adc: 'ADC RMS (min..max)',
    met_last_frm: 'Last frame',
    tab_ats: '📻 ATS-Mini V4',
    tab_audio: '🎧 Audio & Denoising',
    tab_wifi: '📶 Wi-Fi & NTP Server',
    tab_diag: '🛠️ Diagnostics (LEDs & Console)',
    ats_card_title: 'ATS-Mini V4 Radio (SI4732)',
    ats_card_eyebrow: 'SI4732-A10 (I2C) • 320×170 LCD (ST7789/GC9307) • ADC2 IO11',
    ats_patch_none: 'SSB Patch: none',
    ats_patch_ok: 'SSB Patch: loaded (NVS)',
    ats_met_mode: 'Mode / Frequency',
    ats_met_rf: 'SI4732 RSSI / SNR',
    ats_met_bfo: 'BFO / Volume / Speaker',
    ats_met_adc: 'IO11 (Pin 19) Audio Level',
    ats_btn_am: 'Jedynka 225 kHz AM',
    ats_btn_eczas: 'e-CzasPL 224 kHz USB',
    ats_btn_lw: 'Long Wave (LW)',
    ats_btn_spk: 'Speaker',
    ats_patch_title: 'SI4732 SSB Patch',
    ats_patch_required_badge: 'Required for clock',
    ats_patch_required_desc: '<strong>Very important:</strong> without this patch, the <strong>e-CzasPL (225 kHz) atomic clock will NOT work</strong> — the radio can only receive regular AM (Jedynka 225 kHz).',
    ats_patch_dl_btn: 'Download patch_full.h',
    ats_patch_hint: 'Connect your ATS-Mini V4 over USB to upload <code>patch_full.h</code>. The file is processed locally inside your browser.',
    ats_patch_upload: 'Choose file (.h / .bin)',
    ats_patch_clear: 'Clear patch from NVS',
    ats_patch_s1_t: 'Download <code>patch_full.h</code>',
    ats_patch_s1_d: 'Open the link and save the file (<code>Ctrl+S</code> as <code>patch_full.h</code>).',
    ats_patch_s2_t: 'Connect radio via USB',
    ats_patch_s2_d: 'After flashing firmware, click below and select the radio port.',
    ats_patch_s3_t: 'Drop the file — done',
    ats_patch_s3_d: 'Drag <code>patch_full.h</code> below. The radio saves it to NVS and starts the clock.',
    ats_patch_drop: 'Drop patch_full.h here',
    ats_patch_drop_sub: 'or click to choose a file from disk (.h / .bin)',
    ats_patch_drop_off: 'Click “Connect USB” in step 2 above first.',
    ats_patch_err_html: 'This looks like a saved HTML page! Download the file directly from the <strong>Download patch_full.h</strong> link above (<code>Ctrl+S</code>).',
    ats_patch_err_compressed: 'This looks like a compressed version or wrong file. Use <code>patch_full.h</code> from the link above.',
    ats_patch_err_empty: 'The file is empty — choose the downloaded <code>patch_full.h</code> file (or raw <code>.bin</code>).',
    ats_patch_err_too_large: 'The file is too large (more than 16 KB of patch data). Use <code>patch_full.h</code> from the link above.',
    ats_patch_sending: 'Uploading SSB patch ({len} B, CRC {crc})… {pct}%',
    ats_patch_sent: 'SSB patch sent ({len} B, CRC {crc}) — waiting for the NVS save confirmation…',
    ats_patch_saved: '✅ SSB patch saved to NVS and active (e-CzasPL 225 kHz).',
    ats_patch_auto_time: '✅ SSB patch saved to NVS! The ATS-Mini V4 is rebooting into Plug &amp; Play <strong>Time (NMEA 0183)</strong> mode (USB 303A:4002) — Web Serial is no longer needed. You can switch the USB mode back to <strong>Monitor</strong>, <strong>Radio</strong> or <strong>Radio + Time</strong> anytime in the ATS-Mini LCD menu (“Tryb USB”) or with <code>USB MODE ...</code>.',
    ats_patch_err_fw: 'The radio rejected the patch ({why}). Use <code>patch_full.h</code> from the link above.',
    ats_patch_moved_note: 'Upload the SI4732 SSB patch (required for the e-CzasPL clock) directly in the <strong>⚡ Flash</strong> tab.',
    ats_goto_flash_patch: '⚡ Upload SSB Patch →',
    tab_usb: '🔌 USB Mode (Plug & Play)',
    usb_title: 'USB Mode (Plug & Play Linux + Windows)',
    usb_eyebrow: 'ESP32-S3 USB-OTG • TinyUSB • no drivers',
    usb_m_monitor: 'Monitor (default)',
    usb_m_monitor_d: 'This page: CLI, telemetry, SSB patch, AUD audio.',
    usb_m_time: 'Time (NMEA)',
    usb_m_time_d: 'Pure $GPZDA + $GPRMC every second: gpsd / chrony, Meinberg NTP, NMEATime2.',
    usb_m_radio: 'Radio (Audio UAC1)',
    usb_m_radio_d: 'USB microphone 16 kHz / 16-bit / mono — no COM port.',
    usb_m_radio_time: 'Radio + Time (Composite)',
    usb_m_radio_time_d: 'USB microphone and NMEA port (IAD) at the same time, one cable.',
    usb_note: 'After a mode change the radio stores it in NVS and reboots — your computer detects a new USB device (new PID). In Time and Radio+Time modes this page can still send <code>USB MODE MONITOR</code>.',
    usb_boot_btn: '⚙️ BOOT mode (flashing)',
    usb_boot_hint: 'Sends <code>BOOTLOADER</code> → ESP32-S3 ROM (port “USB JTAG/serial”, 303A:1001). Then pick that new port in the Web Flasher. Without a COM port: ATS-Mini menu “Tryb wgrywania (BOOT)” or the BOOT button.',
    usb_switching: '🔄 Switching to “{mode}” — the radio stores NVS and restarts USB. The port disappears for a moment; reconnect once it shows up again (CDC modes) or pick the “e-CzasPL 225kHz Radio” audio device.',
    usb_already: '“{mode}” mode is already active.',
    usb_boot_sent: '⚙️ The radio is entering BOOT (ROM) mode. Open the “Flash” tab and pick the “USB JTAG/serial debug unit” port (303A:1001).',
    usb_reboot_disconnected: 'The USB device is rebooting (mode change) — this is expected. Reconnect once the new port appears.',
    usb_pill_unknown: 'USB: —',
    show_ats_patch: '⚠️ SSB Patch — required for clock ↓',
    flash_boot_note: 'Radio already runs firmware v2.2+? Enter <strong>BOOT mode</strong> first (ATS-Mini: MENU PROJEKTU → “Tryb wgrywania (BOOT)”, or USB Monitor → 🔌 USB Mode → ⚙️ BOOT mode), then click “Flash” and pick the <code>USB JTAG/serial debug unit</code> port.',
    audio_title: 'Polskie Radio Jedynka AM — Live Audio & Denoising',
    audio_eyebrow: '225 kHz clock + Jedynka AM simultaneously (Rev 2.2)',
    audio_demo_start: '▶ Test audio (Demo)',
    audio_demo_stop: '■ Stop audio test',
    rx_mode_label: 'Receiver mode (ESP32-S3)',
    rx_ctrl_disconnected: 'Connect over USB-C to switch receiver mode and audio outputs.',
    rx_ctrl_connected: 'Live control via USB-Serial commands.',
    mode_time: '225 kHz Clock (narrow IF)',
    mode_radio: 'Clock + Jedynka AM (wide IF)',
    grp_device: 'On the device (ESP32-S3)',
    grp_browser: 'In the browser (0% ESP32 load)',
    sw_usb_label: 'Live USB audio',
    sw_usb_sub: '8 kHz G.711 µ-law → Web Audio. OFF by default.',
    sw_pin_label: 'J6 AUDIO_OUT (D2 / GPIO3)',
    sw_pin_sub: 'Analog 312.5 kHz PWM + RC filter on MAIN Rev 2.2.',
    sw_esp_dnr_label: 'ESP32 Noise Blanker (DNR)',
    sw_esp_dnr_sub: 'Suppresses impulse crackle on the 8 kHz AM channel. OFF by default.',
    sw_dsp_label: 'DSP Denoising (DNR)',
    sw_dsp_sub: '300–3100 Hz speech band + Auto-Notch (100 Hz, 989 Hz, 4.2 kHz).',
    sw_ai_label: 'AI Speech Denoising',
    sw_ai_sub: 'Experimental spectral voice gate in Web Audio API.',
    details_tech: 'Technical details',
    audio_honest_note: '<strong>Live in Rev 2.2:</strong> Simultaneous reception of <strong>Polskie Radio Program I (Jedynka, AM on 225 kHz)</strong> and the <strong>e-CzasPL atomic clock (PM on 225 kHz)</strong> runs on a single XIAO ESP32-S3. In wideband mode (LO = 215.05 kHz, IF = 9.95 kHz), the DSP separates the clock channel (DDC → 988.7 Hz) and the 8 kHz AM envelope (orthogonal to ±1 rad PM) to both hardware <code>J6 AUDIO_OUT (D2/GPIO3)</code> and opt-in USB audio. Both browser Web Audio filters (DSP DNR & AI speech) remain OFF by default with 0% ESP32 CPU load.',
    wifi_title: 'Wi-Fi, Web Radio & NTP Server',
    wifi_eyebrow: 'Opt-in • OFF by default • HTTP + /radio.wav + NTP UDP:123',
    wifi_st_off: 'OFF',
    wifi_st_ap: 'AP',
    wifi_st_connecting: 'Connecting…',
    wifi_st_connected: 'Connected',
    wifi_sw_label: 'Enable Wi-Fi server',
    wifi_sw_sub: 'OFF by default (225 kHz RF silence). Without a saved network it starts its own AP: <code>eczas-ats-mini-serwer</code> (XIAO: <code>eCzas-225kHz</code>).',
    wifi_sync_info: '⏱️ Every hour at <strong>xx:57</strong> the ATS-Mini V4 pauses Wi-Fi to listen for e-CzasPL, then resumes HTTP and NTP after a verified frame (CRC OK, at the latest by xx:00).',
    wifi_creds_title: 'Save your own Wi-Fi network (SSID & password)',
    wifi_ssid_label: 'Wi-Fi network name (SSID)',
    wifi_pass_label: 'Password (blank = open network)',
    wifi_save_btn: 'Save network & connect',
    wifi_link_dash: 'Web Dashboard (clock & status)',
    wifi_link_radio: 'Audio stream (phone / VLC)',
    wifi_link_ntp: 'Stratum-1 NTP Time Server',
    wifi_honest_note: '<strong>RF silence first:</strong> Wi-Fi is <strong>OFF by default on every boot</strong>, and runs at reduced <strong>11 dBm</strong> TX power on Core 0 when enabled (zero conflict with <code>ADC1_CH0 / GPIO1</code>). For best 225 kHz long-wave CNR, keep the <code>HEAD</code> ferrite antenna <strong>1–2 m</strong> away from the <code>MAIN</code> board.',
    leds_title: 'Status LEDs',
    leds_sub: 'MAIN board D1–D4 (mirrored from telemetry)',
    led_frm_desc: 'Frame (D1)',
    led_dcd_desc: 'Carrier (D2)',
    led_fix_desc: 'Time Lock (D3)',
    led_pps_desc: '1 Hz Pulse (D4)',
    cmd_send: 'Send',
    state_off: 'OFF',
    state_on: 'ON',
    chain_bypass: 'Chain: Raw (bypass)',
    chain_dsp: 'Chain: DSP (DNR)',
    chain_ai: 'Chain: AI Speech',
    chain_both: 'Chain: DSP + AI Speech',
    log_all: 'All',
    log_autoscroll: 'Autoscroll',
    log_pause: 'Pause',
    log_resume: 'Resume',
    log_copy: 'Copy',
    log_copied: 'Copied!',
    log_clear: 'Clear',
    hw_ats_link: 'ATS-Mini V4 Guide',
    footer_hw: 'DIY hardware (XIAO)',
    footer_left: 'e-CzasPL 225 kHz Time Receiver (PCSK-225, GUM / Solec Kujawski) • Open Source',
    tz_winter: 'CET (winter UTC+1)',
    tz_summer: 'CEST (summer UTC+2)',
    clip_warn: 'CLIPPING!',
    a_home: 'e-CzasPL 225 kHz — home page',
    a_fw_version: 'Firmware version (ESP Web Tools manifest)',
    a_board_select: 'Board / receiver selection',
    a_steps: '3 steps',
    a_board_preview: 'Selected board preview',
    a_open_sim: 'Open the ATS-Mini V4 screen simulator',
    a_img_main_xiao: 'MAIN board 94x56 mm with XIAO ESP32-S3 (top view)',
    a_open_wiring: 'Open the full ATS-Mini V4 soldering diagram (2400×1500)',
    a_img_wiring: 'e-CzasPL mod wiring diagram on the ATS-Mini V4 board (Pin 19 IO11)',
    a_img_head: 'HEAD antenna board 45x28 mm (top view)',
    a_img_main: 'MAIN board 94x56 mm (top view)',
    a_cnr_meter: 'CNR level in dB',
    a_mon_panels: 'Monitor panels',
    a_ats_mode: 'ATS-Mini V4 radio mode',
    a_ats_bfo_vol: 'ATS-Mini V4 BFO and volume',
    a_rx_mode: 'Receive mode',
    a_led_d1: 'D1 (GPIO2) — time frame received (500 ms)',
    a_led_d2: 'D2 (GPIO4) — 225 kHz carrier detected',
    a_led_d3: 'D3 (GPIO5) — time sync (FIX)',
    a_led_d4: 'D4 (GPIO6) — 1PPS second pulse (100 ms)',
    a_log_filter: 'Log filter',
    a_docs: 'Documentation',
  },
};

const MAX_LOG_ENTRIES = 500;

const state = {
  lang: localStorage.getItem('eczas_lang') === 'en' ? 'en' : 'pl',
  board: 'ats-mini', // Domyślnie główna polecana płytka: ATS-Mini V4
  view: 'flash',
  monTab: 'ats',
  serialPort: null,
  serialReader: null,
  serialWriter: null,
  serialWritePipe: null,
  serialClosing: false,
  demoTimer: null,
  demoTick: 0,
  logPaused: false,
  logFilter: 'all',
  logs: [],
  counts: { ok: 0, rs: 0, bad: 0 },
  lastUtcMs: null,
  lastTzHours: null,
  lastFlags: { tzc: 0, ls: 0, lss: 0 },
  lastFix: false,
  ledTimers: { frm: null, pps: null },
  ats: null,
  patchUploading: false,
  usbMode: null,
  usbRebootExpected: false,
  rxConfig: {
    mode: 'time',
    audioPin: true,
    audioUsb: false,
    dnr: false,
    loHz: 225989,
  },
  net: {
    state: 'off',
    ip: '0.0.0.0',
    rssi: 0,
    txDbm: 11,
    ntp: false,
    ssid: '',
  },
};

const $ = (id) => document.getElementById(id);

function t(key) {
  return (I18N[state.lang] && I18N[state.lang][key]) || I18N.pl[key] || key;
}

function applyTranslations() {
  document.documentElement.lang = state.lang;
  document.querySelectorAll('[data-i18n]').forEach((el) => {
    const key = el.getAttribute('data-i18n');
    const val = t(key);
    if (val.includes('<')) {
      el.innerHTML = val;
    } else {
      el.textContent = val;
    }
  });
  // data-i18n-attr="title:key;aria-label:key2" — translates tooltips / aria-labels / alt texts
  document.querySelectorAll('[data-i18n-attr]').forEach((el) => {
    el.getAttribute('data-i18n-attr').split(';').forEach((pair) => {
      const [attr, key] = pair.split(':').map((s) => s.trim());
      if (attr && key) el.setAttribute(attr, t(key));
    });
  });
  applyBoardSelection(false);
  updateConnectionUi();
  updateAudioUi();
  updateRadioControlsUi();
  updateWifiUi();
  updateAtsUi();
  $('btn-log-pause').textContent = state.logPaused ? t('log_resume') : t('log_pause');
  if (state.lastUtcMs !== null) {
    renderClock(state.lastUtcMs);
  }
}

function applyBoardSelection(reloadVersion = true) {
  const isAts = state.board !== 'xiao';
  const cfg = isAts ? BOARDS['ats-mini'] : BOARDS.xiao;

  const btnAts = $('btn-board-ats');
  const btnXiao = $('btn-board-xiao');
  if (btnAts) {
    btnAts.classList.toggle('active', isAts);
    btnAts.setAttribute('aria-pressed', isAts ? 'true' : 'false');
  }
  if (btnXiao) {
    btnXiao.classList.toggle('active', !isAts);
    btnXiao.setAttribute('aria-pressed', !isAts ? 'true' : 'false');
  }

  const installBtn = $('esp-install-btn');
  if (installBtn && installBtn.getAttribute('manifest') !== cfg.manifest) {
    installBtn.setAttribute('manifest', cfg.manifest);
  }
  const dlBtn = $('btn-dl-bin');
  if (dlBtn) dlBtn.href = cfg.binUrl;

  const step1 = $('flash-step1');
  if (step1) step1.innerHTML = t(isAts ? 'flash_step1_ats' : 'flash_step1_xiao');
  const step2 = $('flash-step2');
  if (step2) step2.innerHTML = t(isAts ? 'flash_step2_ats' : 'flash_step2_xiao');
  const step3 = $('flash-step3');
  if (step3) step3.innerHTML = t(isAts ? 'flash_step3_ats' : 'flash_step3_xiao');
  const tip = $('flash-boot-tip');
  if (tip) tip.innerHTML = t(isAts ? 'flash_boot_tip_ats' : 'flash_boot_tip_xiao');
  const lead = $('hero-lead');
  if (lead) lead.textContent = t(isAts ? 'hero_lead_ats' : 'hero_lead_xiao');

  $('ats-patch-flow')?.classList.toggle('hidden', !isAts);
  $('ats-patch-shortcut')?.classList.toggle('hidden', !isAts && !state.ats);
  const preview = $('ats-wiring-preview');
  if (preview) preview.classList.toggle('hidden', !isAts);
  const guideBtn = $('btn-ats-guide');
  if (guideBtn) guideBtn.classList.toggle('hidden', !isAts);
  $('xiao-hw-details')?.classList.toggle('hidden', isAts);
  $('showcase-ats')?.classList.toggle('hidden', !isAts);
  $('showcase-xiao')?.classList.toggle('hidden', isAts);
  syncLcdPreview();

  const cliPs = $('cli-ps-cmd');
  if (cliPs) cliPs.textContent = cfg.cliPs;
  const cliSh = $('cli-sh-cmd');
  if (cliSh) cliSh.textContent = cfg.cliSh;

  if (reloadVersion) {
    loadManifestVersion();
  }
  updateRadioControlsUi();
}

function initMinuteSlots() {
  const host = $('minute-slots');
  host.innerHTML = '';
  for (let i = 0; i < 20; i += 1) {
    const slot = document.createElement('div');
    slot.className = 'minute-slot';
    host.appendChild(slot);
  }
}

function initImageFallbacks() {
  document.querySelectorAll('img[data-fallback]').forEach((img) => {
    img.addEventListener('error', () => {
      const fb = img.getAttribute('data-fallback');
      if (fb && img.src !== fb) {
        img.src = fb;
      }
    });
  });
}

async function loadManifestVersion() {
  try {
    const cfg = state.board === 'xiao' ? BOARDS.xiao : BOARDS['ats-mini'];
    const res = await fetch(cfg.manifest, { cache: 'no-store' });
    if (!res.ok) return;
    const data = await res.json();
    if (data && data.version) {
      const v = String(data.version);
      $('fw-version-pill').textContent = /^\d/.test(v) ? `v${v}` : v;
    }
  } catch {
    // Lokalny podgląd file:// lub brak manifestu
  }
}

function setLed(id, on) {
  const el = $(id);
  if (!el) return;
  el.classList.toggle('on', Boolean(on));
}

function pulseLed(key, id, durationMs) {
  setLed(id, true);
  if (state.ledTimers[key]) {
    window.clearTimeout(state.ledTimers[key]);
  }
  state.ledTimers[key] = window.setTimeout(() => {
    setLed(id, false);
    state.ledTimers[key] = null;
  }, durationMs);
}

function renderClock(utcMs, leap60 = false) {
  state.lastUtcMs = utcMs;
  const date = new Date(utcMs);

  // Czas lokalny Polski (Europe/Warsaw)
  const locale = state.lang === 'pl' ? 'pl-PL' : 'en-GB';
  const timeFmt = new Intl.DateTimeFormat(locale, {
    timeZone: 'Europe/Warsaw',
    hour: '2-digit',
    minute: '2-digit',
    second: '2-digit',
    hour12: false,
  });
  const dateFmt = new Intl.DateTimeFormat(locale, {
    timeZone: 'Europe/Warsaw',
    weekday: 'long',
    day: 'numeric',
    month: 'long',
    year: 'numeric',
  });

  let localStr = timeFmt.format(date);
  if (leap60) {
    localStr = localStr.replace(/:\d{2}$/, ':60');
  }
  $('clock-local').textContent = localStr;
  const dateStr = dateFmt.format(date);
  $('clock-date').textContent = dateStr.charAt(0).toUpperCase() + dateStr.slice(1);

  const p2 = (v) => String(v).padStart(2, '0');
  const secVal = leap60 ? 60 : date.getUTCSeconds();
  $('clock-utc').textContent =
    `${date.getUTCFullYear()}-${p2(date.getUTCMonth() + 1)}-${p2(date.getUTCDate())} ` +
    `${p2(date.getUTCHours())}:${p2(date.getUTCMinutes())}:${p2(secVal)}`;

  // Strefa czasowa z pola TZ ramki e-CzasPL albo z Europe/Warsaw
  let tzHours = state.lastTzHours;
  if (tzHours === null) {
    const tzName = new Intl.DateTimeFormat('en-GB', {
      timeZone: 'Europe/Warsaw',
      timeZoneName: 'shortOffset',
    })
      .formatToParts(date)
      .find((p) => p.type === 'timeZoneName')?.value || 'GMT+1';
    tzHours = tzName.includes('+2') ? 2 : 1;
  }
  const tzBadge = $('tz-badge');
  tzBadge.textContent = tzHours === 2 ? t('tz_summer') : t('tz_winter');
  tzBadge.className = 'pill pill-accent';

  // Pasek postępu minuty (0..59 s)
  const sec = date.getUTCSeconds();
  const pct = ((sec + 1) / 60) * 100;
  $('minute-bar').style.width = `${pct.toFixed(1)}%`;
  const slotIdx = Math.floor(sec / 3) + 1;
  $('minute-sec-label').textContent = `${p2(sec)} / 60 s (slot ${slotIdx}/20)`;

  // Flagi TZC / LS z ramki
  const flagParts = [];
  if (state.lastFlags.tzc) flagParts.push('TZC (zmiana czasu)');
  if (state.lastFlags.ls) flagParts.push(state.lastFlags.lss ? 'LS (-1s)' : 'LS (+1s)');
  const flagEl = $('clock-flags');
  if (flagParts.length > 0) {
    flagEl.textContent = flagParts.join(' • ');
    flagEl.classList.remove('hidden');
  } else {
    flagEl.classList.add('hidden');
  }
}

function renderCnr(cnrDb) {
  const clamped = Math.max(0, Math.min(40, cnrDb));
  $('cnr-value').textContent = `${cnrDb.toFixed(1)} dB`;
  $('cnr-bar').style.width = `${(clamped / 40) * 100}%`;

  const badge = $('cnr-quality');
  if (cnrDb < 10) {
    badge.textContent = t('sig_weak');
    badge.className = 'pill pill-bad';
  } else if (cnrDb < 18) {
    badge.textContent = t('sig_fair');
    badge.className = 'pill pill-warn';
  } else if (cnrDb < 26) {
    badge.textContent = t('sig_good');
    badge.className = 'pill pill-ok';
  } else {
    badge.textContent = t('sig_great');
    badge.className = 'pill pill-ok';
  }
}

function renderFrameCounters() {
  const { ok, rs, bad } = state.counts;
  $('frame-counter').textContent =
    state.lang === 'pl'
      ? `OK: ${ok} • RS: ${rs} • Błędy: ${bad}`
      : `OK: ${ok} • RS: ${rs} • Err: ${bad}`;
}

function appendLog(entry) {
  state.logs.push(entry);
  if (state.logs.length > MAX_LOG_ENTRIES) {
    state.logs.shift();
  }
  if (!state.logPaused) {
    renderLogLineIfMatches(entry);
  }
}

function entryMatchesFilter(entry) {
  if (state.logFilter === 'all') return true;
  if (state.logFilter === 'sts') return entry.type === 'STS';
  if (state.logFilter === 'frm_evt') {
    return entry.type === 'FRM' || entry.type === 'EVT' || entry.type === 'NET' || entry.type === 'NMEA_RMC' || entry.type === 'NMEA_ZDA';
  }
  return true;
}

function cssClassForEntry(entry) {
  if (entry.type === 'STS') return 'log-sts';
  if (entry.type === 'FRM') return entry.accepted ? 'log-frm-ok' : 'log-frm-bad';
  if (entry.type === 'EVT') return entry.kind === 'warn' ? 'log-evt-warn' : 'log-evt';
  if (entry.type === 'NET') return 'log-evt';
  if (entry.type === 'NMEA_RMC' || entry.type === 'NMEA_ZDA') return 'log-nmea';
  if (entry.type === 'TX') return 'log-tx';
  return 'log-esp';
}

function renderLogLineIfMatches(entry) {
  if (!entryMatchesFilter(entry)) return;
  const term = $('serial-log');
  const span = document.createElement('span');
  span.className = `log-line ${cssClassForEntry(entry)}`;
  span.textContent = `${entry.raw}\n`;
  term.appendChild(span);
  while (term.childNodes.length > MAX_LOG_ENTRIES) {
    term.removeChild(term.firstChild);
  }
  if ($('chk-autoscroll').checked) {
    term.scrollTop = term.scrollHeight;
  }
}

function rerenderAllLogs() {
  const term = $('serial-log');
  term.innerHTML = '';
  for (const entry of state.logs) {
    renderLogLineIfMatches(entry);
  }
}

function handleParsedLine(parsed) {
  if (!parsed) return;

  // Ramki audio 50 Hz (AUD <base64>) kierujemy prosto do Web Audio bez zaśmiecania terminala
  if (parsed.type === 'AUD') {
    if (audioMonitor.getState().liveRunning) {
      audioMonitor.pushLivePcm(parsed.pcm, parsed.sampleRate);
    }
    return;
  }

  appendLog(parsed);

  if (parsed.type === 'ATS') {
    state.ats = parsed;
    if (parsed.usbMode) state.usbMode = parsed.usbMode;
    updateAtsUi();
    updateRadioControlsUi();
    updateUsbUi();
    return;
  }

  if (parsed.type === 'USB') {
    state.usbMode = parsed.mode;
    updateUsbUi();
    return;
  }

  if (parsed.type === 'USB_SWITCH') {
    if (parsed.rebooting) state.usbRebootExpected = true;
    if (parsed.autoAfterPatch) {
      setPatchStatus(t('ats_patch_auto_time'), 'ok');
      setUsbStatus(fmt(t('usb_switching'), { mode: usbModeLabel(parsed.mode) }), 'ok');
    } else if (parsed.already) {
      state.usbMode = parsed.mode;
      setUsbStatus(fmt(t('usb_already'), { mode: usbModeLabel(parsed.mode) }), '');
    } else if (parsed.rebooting) {
      setUsbStatus(fmt(t('usb_switching'), { mode: usbModeLabel(parsed.mode) }), 'ok');
    }
    updateUsbUi();
    return;
  }

  if (parsed.type === 'USB_BOOT') {
    state.usbRebootExpected = true;
    setUsbStatus(t('usb_boot_sent'), 'warn');
    return;
  }

  if (parsed.type === 'RAW' && parsed.raw.startsWith('PATCH ')) {
    if (parsed.raw.startsWith('PATCH ok saved_and_active')) {
      setPatchStatus(t('ats_patch_saved'), 'ok');
    } else if (parsed.raw.startsWith('PATCH err')) {
      setPatchStatus(fmt(t('ats_patch_err_fw'), { why: parsed.raw.slice(10).trim() || '?' }), 'err');
    }
    return;
  }

  if (parsed.type === 'NET') {
    state.net = {
      state: parsed.state,
      ip: parsed.ip,
      rssi: parsed.rssi,
      txDbm: parsed.txDbm,
      ntp: parsed.ntp,
      ssid: parsed.ssid,
      host: parsed.host,
    };
    updateWifiUi();
    return;
  }

  if (parsed.type === 'CFG') {
    if (parsed.usbMode) {
      state.usbMode = parsed.usbMode;
      updateUsbUi();
    }
    state.rxConfig.mode = parsed.mode;
    state.rxConfig.audioPin = parsed.audioPin;
    state.rxConfig.audioUsb = parsed.audioUsb;
    state.rxConfig.dnr = parsed.dnr;
    if (parsed.loHz > 0) {
      state.rxConfig.loHz = parsed.loHz;
    }
    if (parsed.audioUsb && state.serialPort && !audioMonitor.getState().liveRunning) {
      audioMonitor.startLive().catch(() => {});
    } else if (!parsed.audioUsb && audioMonitor.getState().liveRunning) {
      audioMonitor.stopLive().catch(() => {});
    }
    updateRadioControlsUi();
    return;
  }

  if (parsed.type === 'STS') {
    state.lastFix = parsed.fix;
    setLed('led-fix', parsed.fix);
    // DCD na 1 Hz statystykach: obecność czystej nośnej w pasmie IF
    const carrierPresent =
      parsed.cnrDb >= 10 && parsed.phaseRmsDeg < 45 && Math.abs(parsed.fIfHz - 988.7) < 40;
    setLed('led-dcd', carrierPresent);
    pulseLed('pps', 'led-pps', 120);

    if (parsed.utcMs !== null) {
      renderClock(parsed.utcMs);
    }
    $('clock-age').textContent = parsed.ageSec === null ? '—' : `${parsed.ageSec} s`;

    renderCnr(parsed.cnrDb);
    $('met-phase').textContent = `${parsed.phaseRmsDeg.toFixed(1)} °`;
    $('met-fif').textContent = `${parsed.fIfHz.toFixed(2)} Hz`;

    const clipped = parsed.adcMin <= 20 || parsed.adcMax >= 4075;
    $('met-adc').textContent =
      `${parsed.adcRms.toFixed(1)} (${parsed.adcMin}..${parsed.adcMax})` +
      (clipped ? ` ${t('clip_warn')}` : '');
    return;
  }

  if (parsed.type === 'FRM') {
    if (parsed.accepted) {
      pulseLed('frm', 'led-frm', 500);
      setLed('led-dcd', true);
      if (parsed.status === 'OK') state.counts.ok += 1;
      else state.counts.rs += 1;
      if (parsed.fields) {
        if (parsed.fields.tz === 1 || parsed.fields.tz === 2) {
          state.lastTzHours = parsed.fields.tz;
        }
        state.lastFlags = {
          tzc: parsed.fields.tzc,
          ls: parsed.fields.ls,
          lss: parsed.fields.lss,
        };
      }
      if (parsed.utcMs !== null) {
        renderClock(parsed.utcMs);
      }
    } else if (parsed.status !== 'OTHER1F') {
      state.counts.bad += 1;
    }
    renderFrameCounters();
    const rsTxt = parsed.rsNerr >= 0 ? `RS:${parsed.rsNerr}` : 'RS:fail';
    $('met-last-frm').textContent = `${parsed.status} • ${rsTxt} • D:${parsed.dDeg.toFixed(1)}° (${parsed.detector})`;
    return;
  }

  if (parsed.type === 'EVT') {
    if (parsed.kind === 'fix_on') {
      state.lastFix = true;
      setLed('led-fix', true);
    } else if (parsed.kind === 'fix_off') {
      state.lastFix = false;
      setLed('led-fix', false);
    }
    return;
  }

  if (parsed.type === 'NMEA_RMC' || parsed.type === 'NMEA_ZDA') {
    pulseLed('pps', 'led-pps', 120);
    if (parsed.type === 'NMEA_RMC') {
      state.lastFix = parsed.valid;
      setLed('led-fix', parsed.valid);
    }
    if (parsed.utcMs !== null) {
      renderClock(parsed.utcMs, parsed.leap60);
    }
  }
}

function updateConnectionUi() {
  const badge = $('conn-badge');
  const flashBadge = $('flash-conn-badge');
  const btnConnect = $('btn-connect');
  const btnPatchConnect = $('btn-patch-connect');
  const btnDemo = $('btn-demo');

  if (state.serialPort) {
    badge.textContent = t('conn_connected');
    badge.className = 'pill pill-ok';
    btnConnect.textContent = t('mon_disconnect');
    if (flashBadge) {
      flashBadge.textContent = t('conn_connected');
      flashBadge.className = 'pill pill-ok';
    }
    if (btnPatchConnect) btnPatchConnect.textContent = t('mon_disconnect');
  } else if (state.demoTimer !== null) {
    badge.textContent = t('conn_demo');
    badge.className = 'pill pill-accent';
    btnConnect.textContent = t('mon_connect');
    if (flashBadge) {
      flashBadge.textContent = t('conn_demo');
      flashBadge.className = 'pill pill-accent';
    }
    if (btnPatchConnect) btnPatchConnect.textContent = t('mon_connect');
  } else {
    badge.textContent = t('conn_disconnected');
    badge.className = 'pill pill-muted';
    btnConnect.textContent = t('mon_connect');
    if (flashBadge) {
      flashBadge.textContent = t('conn_disconnected');
      flashBadge.className = 'pill pill-muted';
    }
    if (btnPatchConnect) btnPatchConnect.textContent = t('mon_connect');
  }

  btnDemo.textContent = state.demoTimer !== null ? t('mon_demo_stop') : t('mon_demo');

  const liveDot = $('nav-live-dot');
  if (liveDot) {
    liveDot.classList.toggle('live', Boolean(state.serialPort));
    liveDot.classList.toggle('demo', !state.serialPort && state.demoTimer !== null);
  }
  const cmdInput = $('inp-serial-cmd');
  if (cmdInput) cmdInput.disabled = !state.serialPort;
  const cmdSend = $('btn-serial-send');
  if (cmdSend) cmdSend.disabled = !state.serialPort;

  updateRadioControlsUi();
  updateWifiUi();
  updateAtsUi();
  updateUsbUi();
}

function updateAtsUi() {
  const connected = Boolean(state.serialPort);
  const a = state.ats;
  const ctrlDisabled = !connected || state.patchUploading;

  $('ats-patch-shortcut')?.classList.toggle('hidden', state.board === 'xiao' && !a);

  ['btn-ats-am', 'btn-ats-eczas', 'btn-ats-lw', 'btn-ats-bfo-dn', 'btn-ats-bfo-up',
    'btn-ats-vol-dn', 'btn-ats-vol-up', 'btn-ats-spk', 'btn-patch-pick', 'btn-patch-clear']
    .forEach((id) => {
      const el = $(id);
      if (el) el.disabled = ctrlDisabled;
    });

  const panelPill = $('ats-panel-pill');
  const battPill = $('ats-batt-pill');
  const patchPills = [$('ats-patch-pill'), $('flash-patch-pill')].filter(Boolean);

  if (!a) {
    if (panelPill) panelPill.textContent = 'LCD: —';
    if (battPill) battPill.textContent = 'BAT: —';
    patchPills.forEach((pill) => {
      pill.textContent = t('ats_patch_none');
      pill.className = 'pill pill-muted';
    });
    return;
  }

  if (panelPill) {
    panelPill.textContent = `LCD: ${a.panel}`;
    panelPill.className = 'pill pill-accent';
  }
  if (battPill) {
    const vStr = (a.vbatMv / 1000).toFixed(2);
    battPill.textContent = a.vbatMv >= 4300 ? `USB (${vStr} V)` : `BAT: ${a.battPct}% (${vStr} V)`;
    battPill.className = a.battPct > 25 || a.vbatMv >= 4300 ? 'pill pill-ok' : 'pill pill-warn';
  }
  patchPills.forEach((pill) => {
    pill.textContent = a.patchLoaded ? t('ats_patch_ok') : t('ats_patch_none');
    pill.className = a.patchLoaded ? 'pill pill-ok' : 'pill pill-warn';
  });

  const modeLabel = a.mode === 'eczas' ? 'e-CzasPL USB' : a.mode === 'am' ? 'Jedynka AM' : 'LW';
  if ($('ats-met-mode')) $('ats-met-mode').textContent = `${modeLabel} • ${a.freqKhz} kHz`;
  if ($('ats-met-rf')) $('ats-met-rf').textContent = `${a.rssi} dBµV / ${a.snr} dB`;
  if ($('ats-met-bfo')) {
    const bfoSign = a.bfoHz >= 0 ? '+' : '';
    $('ats-met-bfo').textContent = `${bfoSign}${a.bfoHz} Hz • VOL ${a.vol} • ${a.spk ? t('state_on') : t('state_off')}`;
  }
  if ($('ats-met-adc')) {
    const rem = a.syncRemS || 0;
    $('ats-met-adc').textContent = a.syncWindow
      ? `NASŁUCH CZASU ${a.adcRmsPct}% (Wi-Fi za ${Math.floor(rem / 60)}:${String(rem % 60).padStart(2, '0')})`
      : a.wifiPaused ? 'Wi-Fi ON (ADC2 wstrz.)' : `${a.adcRmsPct}%`;
  }

  if ($('btn-ats-am')) $('btn-ats-am').classList.toggle('active', a.mode === 'am');
  if ($('btn-ats-eczas')) $('btn-ats-eczas').classList.toggle('active', a.mode === 'eczas');
  if ($('btn-ats-lw')) $('btn-ats-lw').classList.toggle('active', a.mode === 'lw');
  if ($('btn-ats-spk')) $('btn-ats-spk').classList.toggle('active', a.spk);
}

function fmt(template, vars) {
  return String(template).replace(/\{(\w+)\}/g, (m, k) => (vars && vars[k] !== undefined ? String(vars[k]) : m));
}

function setStatusEl(el, html, kind) {
  if (!el) return;
  el.innerHTML = html;
  el.removeAttribute('data-i18n');
  el.classList.toggle('status-ok', kind === 'ok');
  el.classList.toggle('status-err', kind === 'err');
  el.classList.toggle('status-warn', kind === 'warn');
}

function setPatchStatus(html, kind = '') {
  setStatusEl($('ats-patch-status'), html, kind);
}

function setUsbStatus(html, kind = '') {
  setStatusEl($('usb-status'), html, kind);
}

const USB_MODE_I18N = { monitor: 'usb_m_monitor', time: 'usb_m_time', radio: 'usb_m_radio', radio_time: 'usb_m_radio_time' };
const USB_MODE_PID = { monitor: '303A:4001', time: '303A:4002', radio: '303A:4003', radio_time: '303A:4004' };

function usbModeLabel(mode) {
  return USB_MODE_I18N[mode] ? t(USB_MODE_I18N[mode]) : mode;
}

function updateUsbUi() {
  const connected = Boolean(state.serialPort);
  document.querySelectorAll('[data-usb-mode]').forEach((btn) => {
    const mode = btn.getAttribute('data-usb-mode');
    const on = state.usbMode === mode;
    btn.disabled = !connected || state.patchUploading;
    btn.classList.toggle('active', on);
    btn.setAttribute('aria-checked', on ? 'true' : 'false');
  });
  const boot = $('btn-usb-boot');
  if (boot) boot.disabled = !connected || state.patchUploading;
  const pill = $('usb-mode-pill');
  if (pill) {
    if (state.usbMode) {
      pill.textContent = `USB: ${usbModeLabel(state.usbMode)} • ${USB_MODE_PID[state.usbMode]}`;
      pill.className = 'pill pill-ok';
    } else {
      pill.textContent = t('usb_pill_unknown');
      pill.className = 'pill pill-muted';
    }
  }
  const dz = $('patch-dropzone');
  if (dz) {
    const ready = connected && !state.patchUploading;
    dz.classList.toggle('disabled', !ready);
    dz.setAttribute('aria-disabled', ready ? 'false' : 'true');
  }
}

async function requestUsbMode(mode) {
  const cmd = buildUsbModeCommand(mode);
  if (!cmd || !state.serialWriter) return;
  if (state.usbMode === mode) {
    setUsbStatus(fmt(t('usb_already'), { mode: usbModeLabel(mode) }), '');
    return;
  }
  await sendSerialCommand(cmd);
}

async function readPatchFile(file) {
  const isBin = file.name.toLowerCase().endsWith('.bin');
  return isBin ? new Uint8Array(await file.arrayBuffer()) : file.text();
}

async function uploadSsbPatchFile(file) {
  if (!file) return;
  if (!state.serialWriter) {
    setPatchStatus(t('ats_patch_drop_off'), 'warn');
    return;
  }
  state.patchUploading = true;
  updateAtsUi();
  updateUsbUi();
  try {
    const diag = diagnoseSsbPatchFile(await readPatchFile(file), file.name);
    if (!diag.ok) {
      setPatchStatus(t(`ats_patch_err_${diag.code}`), 'err');
      return;
    }
    const parsed = diag.info;
    const vars = { len: parsed.length, crc: parsed.crc32Hex };
    const cmds = buildSsbPatchCommands(parsed, 64);
    for (let i = 0; i < cmds.length; i += 1) {
      await sendSerialCommand(cmds[i]);
      if (i === 0 || i === cmds.length - 1 || i % 10 === 0) {
        setPatchStatus(fmt(t('ats_patch_sending'), { ...vars, pct: Math.round(((i + 1) / cmds.length) * 100) }));
      }
      await new Promise((r) => window.setTimeout(r, 25));
    }
    setPatchStatus(fmt(t('ats_patch_sent'), vars));
    await sendSerialCommand('ATS');
  } catch (err) {
    setPatchStatus(`Błąd / Error: ${err.message || err}`, 'err');
  } finally {
    state.patchUploading = false;
    updateAtsUi();
    updateUsbUi();
  }
}

function bindPatchDropzone() {
  const dz = $('patch-dropzone');
  if (!dz) return;
  const pick = () => {
    if (!state.serialWriter) {
      setPatchStatus(t('ats_patch_drop_off'), 'warn');
      return;
    }
    $('inp-ssb-patch')?.click();
  };
  dz.addEventListener('click', pick);
  dz.addEventListener('keydown', (ev) => {
    if (ev.key === 'Enter' || ev.key === ' ') {
      ev.preventDefault();
      pick();
    }
  });
  ['dragenter', 'dragover'].forEach((type) => dz.addEventListener(type, (ev) => {
    ev.preventDefault();
    dz.classList.add('dragover');
  }));
  ['dragleave', 'dragend'].forEach((type) => dz.addEventListener(type, () => dz.classList.remove('dragover')));
  dz.addEventListener('drop', (ev) => {
    ev.preventDefault();
    dz.classList.remove('dragover');
    const file = ev.dataTransfer && ev.dataTransfer.files && ev.dataTransfer.files[0];
    if (file) uploadSsbPatchFile(file);
  });
}

function updateWifiUi() {
  const connected = Boolean(state.serialPort);
  const net = state.net;
  const isOn = net.state !== 'off';

  const sw = $('sw-wifi-on');
  const stTxt = $('sw-wifi-state');
  const inpSsid = $('inp-wifi-ssid');
  const inpPass = $('inp-wifi-pass');
  const btnSave = $('btn-wifi-save');
  const badge = $('wifi-state-badge');
  const rssiPill = $('wifi-rssi-pill');
  const txPill = $('wifi-tx-pill');
  const linksBox = $('wifi-links-box');

  if (sw) {
    sw.disabled = !connected;
    sw.checked = isOn;
  }
  if (stTxt) {
    stTxt.textContent = isOn ? t('state_on') : t('state_off');
    stTxt.classList.toggle('on', isOn);
  }
  if (inpSsid) inpSsid.disabled = !connected;
  if (inpPass) inpPass.disabled = !connected;
  if (btnSave) btnSave.disabled = !connected;

  if (badge) {
    const host = net.host ? ` • ${net.host}` : '';
    if (net.state === 'connected') {
      badge.textContent = (net.ssid ? `${t('wifi_st_connected')}: ${net.ssid}` : t('wifi_st_connected')) + host;
      badge.className = 'pill pill-ok';
    } else if (net.state === 'ap') {
      badge.textContent = net.ssid ? `${t('wifi_st_ap')}: ${net.ssid}` : t('wifi_st_ap');
      badge.className = 'pill pill-accent';
    } else if (net.state === 'connecting') {
      badge.textContent = t('wifi_st_connecting');
      badge.className = 'pill pill-warn';
    } else if (state.ats && state.ats.syncWindow) {
      badge.textContent = 'NASŁUCH CZASU (xx:57)';
      badge.className = 'pill pill-accent';
    } else {
      badge.textContent = t('wifi_st_off');
      badge.className = 'pill pill-muted';
    }
  }

  if (rssiPill) {
    rssiPill.textContent = net.state === 'connected' && net.rssi < 0 ? `RSSI: ${net.rssi} dBm` : 'RSSI: —';
  }
  if (txPill) {
    txPill.textContent = `TX: ${net.txDbm} dBm`;
  }

  const hasIp = isOn && net.ip && net.ip !== '0.0.0.0';
  if (linksBox) {
    linksBox.classList.toggle('hidden', !hasIp);
    if (hasIp) {
      const rootUrl = `http://${net.ip}/`;
      const wavUrl = `http://${net.ip}/radio.wav`;
      const linkRoot = $('wifi-link-root');
      const linkWav = $('wifi-link-wav');
      const ntpAddr = $('wifi-ntp-addr');
      if (linkRoot) {
        linkRoot.href = rootUrl;
        linkRoot.textContent = rootUrl;
      }
      if (linkWav) {
        linkWav.href = wavUrl;
        linkWav.textContent = wavUrl;
      }
      if (ntpAddr) {
        ntpAddr.innerHTML = `<code>${net.ip}:123</code>${net.ntp ? ' (UDP)' : ''}`;
      }
    }
  }
}

function isAtsMiniBoard() {
  return state.board === 'ats-mini' || Boolean(state.ats);
}

function updateRadioControlsUi() {
  const connected = Boolean(state.serialPort);
  const cfg = state.rxConfig;
  const atsBoard = isAtsMiniBoard();

  const btnTime = $('btn-mode-time');
  const btnRadio = $('btn-mode-radio');
  const swUsb = $('sw-audio-usb');
  const swPin = $('sw-audio-pin');
  const swEspDnr = $('sw-esp-dnr');
  const hint = $('rx-ctrl-hint');
  const loPill = $('rx-lo-pill');

  if (btnTime) {
    btnTime.disabled = !connected;
    btnTime.classList.toggle('active', atsBoard || cfg.mode === 'time');
  }
  if (btnRadio) {
    /* H1: Wideband MODE RADIO is XIAO-only; ATS-Mini uses SI4732 hardware AM/SSB modes */
    btnRadio.classList.toggle('hidden', atsBoard);
    btnRadio.disabled = !connected || atsBoard;
    btnRadio.classList.toggle('active', !atsBoard && cfg.mode === 'radio');
  }
  if (swUsb) {
    swUsb.disabled = !connected;
    swUsb.checked = Boolean(cfg.audioUsb);
  }
  if (swPin) {
    swPin.disabled = !connected;
    swPin.checked = Boolean(cfg.audioPin);
  }
  if (swEspDnr) {
    swEspDnr.disabled = !connected;
    swEspDnr.checked = Boolean(cfg.dnr);
  }

  const setSt = (id, on) => {
    const el = $(id);
    if (!el) return;
    el.textContent = on ? t('state_on') : t('state_off');
    el.classList.toggle('on', Boolean(on));
  };
  setSt('sw-usb-state', cfg.audioUsb);
  setSt('sw-pin-state', cfg.audioPin);
  setSt('sw-esp-dnr-state', cfg.dnr);

  if (hint) {
    hint.textContent = connected ? t('rx_ctrl_connected') : t('rx_ctrl_disconnected');
  }
  if (loPill) {
    const khz = (cfg.loHz / 1000).toFixed(2).replace('.', state.lang === 'pl' ? ',' : '.');
    loPill.textContent = `LO: ${khz} kHz`;
    loPill.className = cfg.mode === 'radio' ? 'pill pill-accent' : 'pill pill-muted';
  }
}

async function sendSerialCommand(cmd) {
  if (!state.serialWriter) return;
  try {
    await state.serialWriter.write(`${cmd}\n`);
  } catch (err) {
    appendLog({ type: 'EVT', kind: 'warn', raw: `EVT,TX: ${err.message || err}` });
  }
}

async function disconnectSerial() {
  state.serialClosing = true;
  try {
    await audioMonitor.stopLive().catch(() => {});
    if (state.serialWriter) {
      await state.serialWriter.close().catch(() => {});
      state.serialWriter.releaseLock();
      state.serialWriter = null;
    }
    if (state.serialWritePipe) {
      await state.serialWritePipe.catch(() => {});
      state.serialWritePipe = null;
    }
    if (state.serialReader) {
      await state.serialReader.cancel();
      state.serialReader.releaseLock();
      state.serialReader = null;
    }
    if (state.serialPort) {
      await state.serialPort.close();
      state.serialPort = null;
    }
  } catch {
    state.serialWriter = null;
    state.serialWritePipe = null;
    state.serialReader = null;
    state.serialPort = null;
  } finally {
    state.serialClosing = false;
    state.rxConfig.audioUsb = false;
    state.ats = null;
    state.usbMode = null;
    state.net = { state: 'off', ip: '0.0.0.0', rssi: 0, txDbm: 11, ntp: false, ssid: '' };
    updateConnectionUi();
  }
}

async function connectSerial() {
  if (!('serial' in navigator)) {
    showNoWebSerial(true);
    return;
  }
  stopDemo();

  try {
    const port = await navigator.serial.requestPort();
    await port.open({
      baudRate: 115200,
      dataBits: 8,
      stopBits: 1,
      parity: 'none',
    });
    state.serialPort = port;

    if (port.writable) {
      const encoder = new TextEncoderStream();
      state.serialWritePipe = encoder.readable.pipeTo(port.writable).catch(() => {});
      state.serialWriter = encoder.writable.getWriter();
    }

    state.usbRebootExpected = false;
    updateConnectionUi();
    await sendSerialCommand('STATUS');
    await sendSerialCommand('USB STATUS');
    await sendSerialCommand('ATS');

    const decoder = new TextDecoderStream();
    const pipeDone = port.readable.pipeTo(decoder.writable).catch(() => {});
    const reader = decoder.readable.getReader();
    state.serialReader = reader;

    let buffer = '';
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      if (value) {
        buffer += value;
        const lines = buffer.split(/\r?\n/);
        buffer = lines.pop() || '';
        for (const line of lines) {
          handleParsedLine(parseSerialLine(line));
        }
      }
    }
    await pipeDone;
  } catch (err) {
    if (state.usbRebootExpected) {
      setUsbStatus(t('usb_reboot_disconnected'), 'warn');
    } else if (!state.serialClosing && err && err.name !== 'NotFoundError') {
      appendLog({ type: 'EVT', kind: 'warn', raw: `EVT,WebSerial: ${err.message || err}` });
    }
  } finally {
    if (!state.serialClosing) {
      await disconnectSerial();
    }
  }
}

function stopDemo() {
  if (state.demoTimer !== null) {
    window.clearInterval(state.demoTimer);
    state.demoTimer = null;
    updateConnectionUi();
  }
}

function startDemo() {
  if (state.serialPort) {
    disconnectSerial();
  }
  state.demoTick = 0;
  handleParsedLine(parseSerialLine('I (312) eczas: ADC1 ch0 GPIO1 40 kHz frame 400'));
  handleParsedLine(parseSerialLine('EVT,adc fs 40000.0 Hz'));
  handleParsedLine(parseSerialLine('EVT,FIX on'));

  const emitDemoSecond = () => {
    state.demoTick += 1;
    const nowMs = Math.floor(Date.now() / 1000) * 1000;
    const iso = new Date(nowMs).toISOString().replace(/\.\d{3}Z$/, 'Z');
    const sec = new Date(nowMs).getUTCSeconds();

    // Delikatna realistyczna fluktuacja CNR i fazy
    const cnr = 24.8 + Math.sin(state.demoTick * 0.35) * 2.4;
    const phase = 5.8 + Math.cos(state.demoTick * 0.4) * 1.1;
    const fif = 988.70 + Math.sin(state.demoTick * 0.2) * 0.04;
    const age = sec % 3;
    const adcRms = 148.5 + Math.sin(state.demoTick * 0.5) * 4.2;

    const stsLine = `STS,${iso},1,${age},1790,2310,${adcRms.toFixed(1)},${fif.toFixed(2)},${cnr.toFixed(1)},${phase.toFixed(1)}`;
    handleParsedLine(parseSerialLine(stsLine));
    if (state.board === 'ats-mini' && (state.demoTick === 1 || state.demoTick % 2 === 0)) {
      const rssi = Math.round(42 + Math.sin(state.demoTick * 0.25) * 3);
      const snr = Math.round(19 + Math.cos(state.demoTick * 0.3) * 2);
      handleParsedLine(parseSerialLine(
        `ATS mode=eczas freq=224 bfo=-11 rssi=${rssi} snr=${snr} vol=42 spk=0 vbat=4080 pct=89 patch=1 panel=ST7789 adc=34 wifi_pause=0`
      ));
    }

    if (age === 0) {
      const unixSec = Math.floor(nowMs / 1000);
      const tzName = new Intl.DateTimeFormat('en-GB', {
        timeZone: 'Europe/Warsaw',
        timeZoneName: 'shortOffset',
      })
        .formatToParts(new Date(nowMs))
        .find((p) => p.type === 'timeZoneName')?.value || 'GMT+1';
      const tz = tzName.includes('+2') ? 2 : 1;
      const hex = buildDemoFrameHex(unixSec, { tz, ls: 0, lss: 0, tzc: 0, sk: 0 });
      const rsErr = state.demoTick % 12 === 0 ? 1 : 0;
      const status = rsErr > 0 ? 'OK_RS' : 'OK';
      const frmLine = `FRM,${state.demoTick * 1000000},${hex},${status},${rsErr},-22.4,C,${iso}`;
      handleParsedLine(parseSerialLine(frmLine));
    }
  };

  emitDemoSecond();
  state.demoTimer = window.setInterval(emitDemoSecond, 1000);
  updateConnectionUi();
}

// --- Eksperymentalny tor Web Audio (oba przełączniki WYŁ domyślnie) ---
const audioMonitor = createAudioMonitor({
  onStateChange: () => updateAudioUi(),
});

function updateAudioUi() {
  const { running, dspEnabled, aiEnabled } = audioMonitor.getState();

  const swDsp = $('sw-dsp-dnr');
  const swAi = $('sw-ai-speech');
  if (swDsp) swDsp.checked = dspEnabled;
  if (swAi) swAi.checked = aiEnabled;

  const stDsp = $('sw-dsp-state');
  const stAi = $('sw-ai-state');
  if (stDsp) {
    stDsp.textContent = dspEnabled ? t('state_on') : t('state_off');
    stDsp.classList.toggle('on', dspEnabled);
  }
  if (stAi) {
    stAi.textContent = aiEnabled ? t('state_on') : t('state_off');
    stAi.classList.toggle('on', aiEnabled);
  }

  const pill = $('audio-chain-pill');
  if (pill) {
    if (dspEnabled && aiEnabled) {
      pill.textContent = t('chain_both');
      pill.className = 'pill pill-ok';
    } else if (dspEnabled) {
      pill.textContent = t('chain_dsp');
      pill.className = 'pill pill-accent';
    } else if (aiEnabled) {
      pill.textContent = t('chain_ai');
      pill.className = 'pill pill-warn';
    } else {
      pill.textContent = t('chain_bypass');
      pill.className = 'pill pill-muted';
    }
  }

  const btnAudio = $('btn-audio-demo');
  if (btnAudio) {
    const demoRunning = Boolean(audioMonitor.getState().demoRunning);
    btnAudio.textContent = demoRunning ? t('audio_demo_stop') : t('audio_demo_start');
  }
}

// --- Widoki (Wgrywanie / Monitor USB), podzakładki monitora i rozwijane sekcje ---
const VIEWS = ['flash', 'monitor'];
const MON_TABS = ['ats', 'audio', 'wifi', 'usb', 'diag'];

function setView(view, { updateHash = true } = {}) {
  const next = VIEWS.includes(view) ? view : 'flash';
  state.view = next;
  VIEWS.forEach((v) => {
    const panel = $(`view-${v}`);
    if (panel) panel.hidden = v !== next;
    const tab = $(`nav-tab-${v}`);
    if (tab) {
      tab.classList.toggle('active', v === next);
      tab.setAttribute('aria-selected', v === next ? 'true' : 'false');
      tab.tabIndex = v === next ? 0 : -1;
    }
  });
  if (updateHash) {
    const hash = next === 'flash' ? '' : `#${next}`;
    if (window.location.hash !== hash) {
      window.history.replaceState(null, '', `${window.location.pathname}${window.location.search}${hash}`);
    }
  }
  syncLcdPreview();
}

function setMonitorTab(tab, focus = false) {
  const next = MON_TABS.includes(tab) ? tab : 'ats';
  state.monTab = next;
  try {
    localStorage.setItem('eczas_mon_tab', next);
  } catch {
    // Prywatny tryb przeglądarki bez localStorage
  }
  MON_TABS.forEach((k) => {
    const btn = $(`mon-tab-${k}`);
    const panel = $(`mon-panel-${k}`);
    const on = k === next;
    if (panel) panel.hidden = !on;
    if (btn) {
      btn.classList.toggle('active', on);
      btn.setAttribute('aria-selected', on ? 'true' : 'false');
      btn.tabIndex = on ? 0 : -1;
      if (on && focus) btn.focus();
    }
  });
}

function viewFromHash() {
  const h = window.location.hash.replace('#', '');
  return VIEWS.includes(h) ? h : 'flash';
}

function openDetails(id, scroll = true) {
  const el = $(id);
  if (!el) return;
  el.open = true;
  if (scroll) el.scrollIntoView({ behavior: 'smooth', block: 'start' });
}

function showNoWebSerial(reveal = false) {
  $('no-webserial-box')?.classList.remove('hidden');
  const cli = $('cli-details');
  if (cli) cli.open = true;
  if (reveal) {
    setView('flash');
    $('no-webserial-box')?.scrollIntoView({ behavior: 'smooth', block: 'center' });
  }
}

// Strzałki ←/→ przełączają zakładki (wzorzec WAI-ARIA tabs)
function bindArrowKeys(selector, activate) {
  const tabs = () => Array.from(document.querySelectorAll(selector));
  tabs().forEach((tab) => {
    tab.addEventListener('keydown', (ev) => {
      if (ev.key !== 'ArrowRight' && ev.key !== 'ArrowLeft') return;
      const list = tabs();
      const idx = list.indexOf(tab);
      const nextIdx = (idx + (ev.key === 'ArrowRight' ? 1 : -1) + list.length) % list.length;
      ev.preventDefault();
      activate(list[nextIdx]);
    });
  });
}

// --- Podgląd ekranu ATS-Mini V4 na żywo (ten sam renderer co symulator / firmware) ---
const lcd = { mod: null, ui: null, tel: null, frame: null, image: null, ctx: null, timer: null, loading: false };

function lcdPreviewWanted() {
  return state.board !== 'xiao' && state.view === 'flash' && Boolean($('lcd-preview'));
}

function drawLcdPreview(force = false) {
  if (document.hidden && !force) return;
  const m = lcd.mod;
  const tm = m.polishLocalTime(Date.now() / 1000);
  Object.assign(lcd.tel, tm);
  m.renderFrameRgb565(lcd.ui, lcd.tel, lcd.frame);
  m.rgb565ToImageData(lcd.frame, lcd.image.data, false, 100);
  lcd.ctx.putImageData(lcd.image, 0, 0);
  $('lcd-preview').classList.add('ready');
}

function syncLcdPreview() {
  if (!lcdPreviewWanted()) {
    if (lcd.timer !== null) {
      window.clearInterval(lcd.timer);
      lcd.timer = null;
    }
    return;
  }
  if (lcd.timer !== null) return;
  if (!lcd.mod) {
    if (lcd.loading) return;
    lcd.loading = true;
    import('./ats_sim.js')
      .then((m) => {
        const canvas = $('lcd-preview');
        lcd.ctx = canvas.getContext('2d');
        lcd.image = lcd.ctx.createImageData(m.ATS_LCD_W, m.ATS_LCD_H);
        lcd.frame = new Uint16Array(m.ATS_LCD_W * m.ATS_LCD_H);
        lcd.ui = m.createSimState();
        lcd.tel = Object.assign(m.createDefaultTelemetry(), {
          has_time: true,
          fix_ok: true,
          frame_sync: true,
          cnr_db: Math.fround(24.6),
          f_if_hz: Math.fround(988.7),
          rssi_dbuv: 44,
          snr_db: 21,
          adc_rms_pct: 34,
          vbat_mv: 4080,
          patch_loaded: true,
        });
        lcd.mod = m;
        lcd.loading = false;
        syncLcdPreview();
      })
      .catch(() => {
        // Bez renderera zostaje statyczny podgląd CSS
        lcd.loading = false;
      });
    return;
  }
  drawLcdPreview(true);
  lcd.timer = window.setInterval(drawLcdPreview, 1000);
}

function initLayout() {
  document.querySelectorAll('[data-nav-view]').forEach((btn) => {
    btn.addEventListener('click', () => setView(btn.getAttribute('data-nav-view')));
  });
  bindArrowKeys('[data-nav-view]', (tab) => {
    setView(tab.getAttribute('data-nav-view'));
    tab.focus();
  });

  document.querySelectorAll('[data-mon-tab]').forEach((btn) => {
    btn.addEventListener('click', () => setMonitorTab(btn.getAttribute('data-mon-tab')));
  });
  bindArrowKeys('[data-mon-tab]', (tab) => setMonitorTab(tab.getAttribute('data-mon-tab'), true));

  document.querySelectorAll('[data-open-details]').forEach((btn) => {
    btn.addEventListener('click', () => openDetails(btn.getAttribute('data-open-details')));
  });

  window.addEventListener('hashchange', () => setView(viewFromHash(), { updateHash: false }));
  document.addEventListener('visibilitychange', () => {
    if (lcd.timer !== null) drawLcdPreview();
  });

  let savedTab = 'ats';
  try {
    savedTab = localStorage.getItem('eczas_mon_tab') || 'ats';
  } catch {
    // brak localStorage
  }
  setMonitorTab(savedTab);
  setView(viewFromHash(), { updateHash: false });
}

function initEvents() {
  // Przełącznik języka PL / EN
  $('lang-toggle').addEventListener('click', () => {
    state.lang = state.lang === 'pl' ? 'en' : 'pl';
    localStorage.setItem('eczas_lang', state.lang);
    applyTranslations();
    renderFrameCounters();
  });

  // Wybór płytki (ATS-Mini V4 domyślnie vs XIAO ESP32-S3)
  document.querySelectorAll('[data-board]').forEach((btn) => {
    btn.addEventListener('click', () => {
      state.board = btn.getAttribute('data-board') === 'xiao' ? 'xiao' : 'ats-mini';
      applyBoardSelection(true);
    });
  });

  // Sterowanie ATS-Mini V4 przez Web Serial
  $('btn-ats-am')?.addEventListener('click', () => sendSerialCommand('RADIO AM'));
  $('btn-ats-eczas')?.addEventListener('click', () => sendSerialCommand('RADIO ECZAS'));
  $('btn-ats-lw')?.addEventListener('click', () => sendSerialCommand('RADIO LW 225'));
  $('btn-ats-bfo-dn')?.addEventListener('click', () => {
    const next = ((state.ats && state.ats.bfoHz) || 0) - 10;
    sendSerialCommand(`BFO ${next}`);
  });
  $('btn-ats-bfo-up')?.addEventListener('click', () => {
    const next = ((state.ats && state.ats.bfoHz) || 0) + 10;
    sendSerialCommand(`BFO ${next}`);
  });
  $('btn-ats-vol-dn')?.addEventListener('click', () => {
    const next = Math.max(0, ((state.ats && state.ats.vol) ?? 42) - 4);
    sendSerialCommand(`VOL ${next}`);
  });
  $('btn-ats-vol-up')?.addEventListener('click', () => {
    const next = Math.min(63, ((state.ats && state.ats.vol) ?? 42) + 4);
    sendSerialCommand(`VOL ${next}`);
  });
  $('btn-ats-spk')?.addEventListener('click', () => {
    const on = !(state.ats && state.ats.spk);
    sendSerialCommand(on ? 'SPK ON' : 'SPK OFF');
  });

  // Wymagany lokalny uploader patcha SSB (w zakładce Wgrywanie)
  $('btn-patch-connect')?.addEventListener('click', () => {
    if (state.serialPort) {
      disconnectSerial();
    } else {
      connectSerial();
    }
  });
  $('btn-patch-pick')?.addEventListener('click', () => {
    const inp = $('inp-ssb-patch');
    if (inp) {
      inp.value = '';
      inp.click();
    }
  });
  $('inp-ssb-patch')?.addEventListener('change', (ev) => {
    const file = ev.target && ev.target.files && ev.target.files[0];
    if (file) uploadSsbPatchFile(file);
  });
  $('btn-patch-clear')?.addEventListener('click', () => sendSerialCommand('PATCH CLEAR'));
  bindPatchDropzone();
  document.querySelectorAll('[data-usb-mode]').forEach((btn) => {
    btn.addEventListener('click', () => requestUsbMode(btn.getAttribute('data-usb-mode')));
  });
  $('btn-usb-boot')?.addEventListener('click', () => sendSerialCommand('BOOTLOADER'));
  document.querySelectorAll('[data-goto-patch]').forEach((btn) => {
    btn.addEventListener('click', () => {
      if (state.board !== 'ats-mini') {
        state.board = 'ats-mini';
        applyBoardSelection(true);
      }
      setView('flash');
      $('ats-patch-flow')?.scrollIntoView({ behavior: 'smooth', block: 'start' });
    });
  });

  // Web Serial + Demo
  $('btn-connect').addEventListener('click', () => {
    if (state.serialPort) {
      disconnectSerial();
    } else {
      connectSerial();
    }
  });

  $('btn-demo').addEventListener('click', () => {
    if (state.demoTimer !== null) {
      stopDemo();
    } else {
      startDemo();
    }
  });

  // Filtry i kontrolki logów
  document.querySelectorAll('[data-log-filter]').forEach((btn) => {
    btn.addEventListener('click', () => {
      state.logFilter = btn.getAttribute('data-log-filter') || 'all';
      document.querySelectorAll('[data-log-filter]').forEach((b) => {
        b.classList.toggle('active', b === btn);
      });
      rerenderAllLogs();
    });
  });

  $('btn-log-pause').addEventListener('click', () => {
    state.logPaused = !state.logPaused;
    $('btn-log-pause').textContent = state.logPaused ? t('log_resume') : t('log_pause');
    if (!state.logPaused) {
      rerenderAllLogs();
    }
  });

  $('btn-log-copy').addEventListener('click', async () => {
    const text = state.logs.map((l) => l.raw).join('\n');
    try {
      await navigator.clipboard.writeText(text);
      const btn = $('btn-log-copy');
      btn.textContent = t('log_copied');
      window.setTimeout(() => {
        btn.textContent = t('log_copy');
      }, 1500);
    } catch {
      // Brak uprawnień schowka
    }
  });

  $('btn-log-clear').addEventListener('click', () => {
    state.logs = [];
    $('serial-log').innerHTML = '';
  });

  // Ręczna komenda USB-Serial (np. STATUS, ATS, WIFI ON)
  $('serial-cmd-form')?.addEventListener('submit', async (ev) => {
    ev.preventDefault();
    const inp = $('inp-serial-cmd');
    const cmd = (inp?.value || '').trim();
    if (!cmd || !state.serialWriter) return;
    appendLog({ type: 'TX', raw: `> ${cmd}` });
    inp.value = '';
    await sendSerialCommand(cmd);
  });

  // Przełączniki audio — ZAWSZE oba Web Audio + USB + ESP DNR WYŁĄCZONE przy załadowaniu strony
  const swDsp = $('sw-dsp-dnr');
  const swAi = $('sw-ai-speech');
  const swUsb = $('sw-audio-usb');
  const swPin = $('sw-audio-pin');
  const swEspDnr = $('sw-esp-dnr');

  swDsp.checked = false;
  swAi.checked = false;
  if (swUsb) swUsb.checked = false;
  if (swEspDnr) swEspDnr.checked = false;
  audioMonitor.setDspEnabled(false);
  audioMonitor.setAiEnabled(false);

  swDsp.addEventListener('change', () => {
    audioMonitor.setDspEnabled(swDsp.checked);
  });
  swAi.addEventListener('change', () => {
    audioMonitor.setAiEnabled(swAi.checked);
  });

  // Sterowanie odbiornikiem ESP32-S3 (Rev 2.2)
  $('btn-mode-time').addEventListener('click', async () => {
    state.rxConfig.mode = 'time';
    updateRadioControlsUi();
    await sendSerialCommand('MODE TIME');
  });

  $('btn-mode-radio').addEventListener('click', async () => {
    if (isAtsMiniBoard()) return;
    state.rxConfig.mode = 'radio';
    updateRadioControlsUi();
    await sendSerialCommand('MODE RADIO');
  });

  if (swUsb) {
    swUsb.addEventListener('change', async () => {
      const on = swUsb.checked;
      const atsBoard = isAtsMiniBoard();
      const cmds = buildUsbAudioToggleCommands(atsBoard, on, state.rxConfig.mode);
      state.rxConfig.audioUsb = on;
      if (cmds.includes('MODE RADIO')) {
        state.rxConfig.mode = 'radio';
      }
      updateRadioControlsUi();
      if (on) {
        try {
          await audioMonitor.startLive();
        } catch (err) {
          appendLog({ type: 'EVT', kind: 'warn', raw: `EVT,WebAudio: ${err.message || err}` });
        }
        for (const cmd of cmds) {
          await sendSerialCommand(cmd);
        }
      } else {
        for (const cmd of cmds) {
          await sendSerialCommand(cmd);
        }
        await audioMonitor.stopLive().catch(() => {});
      }
    });
  }

  if (swPin) {
    swPin.addEventListener('change', async () => {
      state.rxConfig.audioPin = swPin.checked;
      updateRadioControlsUi();
      await sendSerialCommand(swPin.checked ? 'AUDIO PIN ON' : 'AUDIO PIN OFF');
    });
  }

  if (swEspDnr) {
    swEspDnr.addEventListener('change', async () => {
      state.rxConfig.dnr = swEspDnr.checked;
      updateRadioControlsUi();
      await sendSerialCommand(swEspDnr.checked ? 'DNR ON' : 'DNR OFF');
    });
  }

  // Opcjonalny serwer Wi-Fi, Web Radio (/radio.wav) i NTP Stratum 1 (domyślnie WYŁ)
  const swWifi = $('sw-wifi-on');
  if (swWifi) {
    swWifi.checked = false;
    swWifi.addEventListener('change', async () => {
      const on = swWifi.checked;
      if (on) {
        state.net.state = 'connecting';
        updateWifiUi();
        await sendSerialCommand('WIFI ON');
      } else {
        state.net = { state: 'off', ip: '0.0.0.0', rssi: 0, txDbm: state.net.txDbm, ntp: false, ssid: '' };
        updateWifiUi();
        await sendSerialCommand('WIFI OFF');
      }
    });
  }

  const btnWifiSave = $('btn-wifi-save');
  if (btnWifiSave) {
    btnWifiSave.addEventListener('click', async () => {
      const ssid = ($('inp-wifi-ssid')?.value || '').trim();
      const pass = $('inp-wifi-pass')?.value || '';
      if (!ssid) return;
      const fmtSsid = /\s/.test(ssid) ? `"${ssid.replace(/"/g, '')}"` : ssid;
      const cmd = pass.length > 0 ? `WIFI SET ${fmtSsid} ${pass}` : `WIFI SET ${fmtSsid}`;
      state.net.state = 'connecting';
      state.net.ssid = ssid;
      updateWifiUi();
      await sendSerialCommand(cmd);
    });
  }

  $('btn-audio-demo').addEventListener('click', async () => {
    if (audioMonitor.getState().demoRunning) {
      await audioMonitor.stopDemo();
    } else {
      try {
        await audioMonitor.startDemo();
      } catch (err) {
        appendLog({ type: 'EVT', kind: 'warn', raw: `EVT,WebAudio: ${err.message || err}` });
      }
    }
  });
}

// Start
initMinuteSlots();
initImageFallbacks();
initLayout();
initEvents();
if (!('serial' in navigator)) {
  showNoWebSerial();
}
applyTranslations();
renderFrameCounters();
loadManifestVersion();
