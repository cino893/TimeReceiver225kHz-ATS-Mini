// ATS-Mini V4 interactive web simulator (browser UI). All LCD pixels and UI state
// transitions come from ./ats_sim.js — a 1:1 port of the firmware C code that CI
// verifies pixel-by-pixel against the real ats_mini_render.c.
import {
  ATS_LCD_W,
  ATS_LCD_H,
  ATS_ENC_LONG_PRESS_MS,
  SI4732_ECZAS_BFO_DEFAULT,
  SI4732_ECZAS_FIXED_VOL,
  MODE,
  VIEW,
  MENU,
  WIFI,
  BTN,
  ACT,
  createSimState,
  createDefaultTelemetry,
  createEncoder,
  encoderUpdateQuad,
  encoderUpdateBtn,
  uiRotate,
  uiButton,
  uiTakeActions,
  renderFrameRgb565,
  rgb565ToImageData,
  tunedFreqKhz,
  modeLabelPl,
  menuItemLabelPl,
  eczasTabLabelPl,
  batteryMvToPct,
  batteryPctToMv,
  polishLocalTime,
  formatTelemetryLine,
  createSyncSched,
  syncSchedStep,
  syncSchedAbort,
  SYNC_EV,
  ATS_DEFAULT_HOSTNAME,
  ATS_SYNC_FIX_AGE_NONE,
  USB_MODE,
  USB_REBOOT,
  ECZAS_USB_VID,
  usbModeInfo,
} from './ats_sim.js';

const $ = (id) => document.getElementById(id);

const VIEW_NAMES = ['ZEGAR ATOMOWY', 'PR JEDYNKA 225 kHz', 'STROJENIE ANTENY', 'MENU PROJEKTU', 'ZAKŁADKA PCSK-225'];
const WIFI_IP = '192.168.1.42';
/* Plug-and-Play driver each TinyUSB mode binds on the host (no INF / driver install). */
const USB_HOST_DRIVERS = [
  'Linux cdc_acm → /dev/ttyACM0 • Windows usbser.sys → COMx (Web Monitor)',
  'Linux cdc_acm → gpsd/chrony • Windows usbser.sys → COMx (Meinberg NTP / NMEATime2)',
  'Windows usbaudio.sys (WASAPI) • Linux snd-usb-audio (PipeWire/ALSA) • macOS • Android',
  'usbccgp (IAD) → usbaudio.sys + usbser.sys • Linux snd-usb-audio + cdc_acm',
];
/* Simulated esp_restart() after the LCD notice (firmware: 300–400 ms + re-enumeration). */
const USB_REBOOT_SIM_MS = 1800;
const DETENT_DEG = 18;
const CW = [[0, 1], [0, 0], [1, 0], [1, 1]];
const CCW = [[1, 0], [0, 0], [0, 1], [1, 1]];

/* ===================== State ===================== */

const ui = createSimState();
const tel = createDefaultTelemetry();
const enc = createEncoder(true, true, false);
enc.half_step = ui.enc_half_step;

const params = {
  cnr: 14, adc: 55, rssi: 48, snr: 22, bat: 76,
  patch: true, live: true, noise: true, usb: false, click: true,
};

const sim = {
  acq: 0,
  timeSet: false,
  wifiPhase: WIFI.OFF,
  wifiSince: 0,
  ntpNext: 0,
  clockOffsetS: 0,
  sched: createSyncSched(),
  fixSeq: 0,
  lastFixPosix: null,
  nextFrameMs: 0,
  nz: { cnr: 0, rssi: 0, snr: 0, adc: 0, fif: 0 },
  dirty: true,
  lastRender: 0,
  lastInspector: 0,
  angle: 0,
  zoom: '2',
};

/* ===================== DOM ===================== */

const canvas = $('lcd');
const g2d = canvas.getContext('2d');
const image = g2d.createImageData(ATS_LCD_W, ATS_LCD_H);
const frame = new Uint16Array(ATS_LCD_W * ATS_LCD_H);
const knob = $('knob');
const knobCap = $('knob-cap');
const ring = $('knob-ring');
const stage = $('device-stage');

/* ===================== Log ===================== */

const logEntries = [];

function hhmmss() {
  const d = new Date();
  const p = (n, w = 2) => String(n).padStart(w, '0');
  return `${p(d.getHours())}:${p(d.getMinutes())}:${p(d.getSeconds())}.${p(d.getMilliseconds(), 3)}`;
}

function log(kind, msg, key = null) {
  const top = logEntries[0];
  if (key && top && top.key === key && Date.now() - top.ts < 1500) {
    top.count += 1;
    top.ts = Date.now();
    top.t = hhmmss();
    top.msg = msg;
  } else {
    logEntries.unshift({ kind, msg, key, count: 1, ts: Date.now(), t: hhmmss() });
    if (logEntries.length > 80) logEntries.pop();
  }
  renderLog();
}

function renderLog() {
  const ol = $('insp-log');
  const frag = document.createDocumentFragment();
  for (const e of logEntries) {
    const li = document.createElement('li');
    li.className = e.kind;
    const time = document.createElement('time');
    time.textContent = e.t;
    li.append(time, e.count > 1 ? `${e.msg} ×${e.count}` : e.msg);
    frag.append(li);
  }
  ol.replaceChildren(frag);
}

/* ===================== Detent click feedback ===================== */

let audioCtx = null;

function ensureAudio() {
  if (audioCtx || !params.click) return;
  const Ctx = window.AudioContext || window.webkitAudioContext;
  if (Ctx) audioCtx = new Ctx();
}

function clickSound(strong = false) {
  if (!params.click) return;
  ensureAudio();
  if (!audioCtx) return;
  const len = Math.floor(audioCtx.sampleRate * 0.006);
  const buf = audioCtx.createBuffer(1, len, audioCtx.sampleRate);
  const d = buf.getChannelData(0);
  for (let i = 0; i < len; i++) d[i] = (Math.random() * 2 - 1) * Math.exp(-i / (len / 5));
  const src = audioCtx.createBufferSource();
  const gain = audioCtx.createGain();
  gain.gain.value = strong ? 0.18 : 0.08;
  src.buffer = buf;
  src.connect(gain).connect(audioCtx.destination);
  src.start();
}

/* ===================== UI + hardware actions ===================== */

function siModeText() {
  if (ui.mode === MODE.ECZAS_SSB) return tel.ssb_active ? 'SSB USB (patch)' : 'AM (fallback bez patcha)';
  return ui.mode === MODE.LW_TUNE ? 'AM (Fale Długie)' : 'AM';
}

function rxVolume() {
  return ui.mode === MODE.ECZAS_SSB && tel.ssb_active ? SI4732_ECZAS_FIXED_VOL : ui.volume;
}

function refreshDerivedRadio() {
  tel.patch_loaded = params.patch;
  tel.ssb_active = params.patch && tel.si4732_ok && ui.mode === MODE.ECZAS_SSB;
}

function startWifi() {
  sim.wifiPhase = WIFI.CONNECTING;
  sim.wifiSince = performance.now();
  log('net', 'Wi-Fi WŁ → STA łączy się, start serwera HTTP + NTP; ADC2 (IO11) wstrzymany');
}

function stopWifi() {
  sim.wifiPhase = WIFI.OFF;
  log('net', 'Wi-Fi WYŁ → serwer HTTP/NTP zatrzymany; ADC2 (IO11) wznowiony (8 kS/s)');
}

function processActions(fromRotate = false) {
  const acts = uiTakeActions(ui);
  if (!acts) return;
  refreshDerivedRadio();
  if (acts & ACT.MODE_CHANGED) {
    const fb = ui.mode === MODE.ECZAS_SSB && !tel.ssb_active ? ' — brak patcha SSB → uczciwy fallback 225 kHz AM' : '';
    log('hw', `Tryb pracy → ${modeLabelPl(ui.mode)}${fb}`);
  }
  if ((acts & ACT.RADIO_APPLY) && !fromRotate) {
    const bfo = tel.ssb_active ? `, BFO ${ui.bfo_hz > 0 ? '+' : ''}${ui.bfo_hz} Hz` : '';
    log('hw', `SI4732 ← ${siModeText()} ${tunedFreqKhz(ui, tel.ssb_active)} kHz${bfo}, RX_VOLUME=${rxVolume()}, AMP_EN=${ui.speaker_on ? 1 : 0}`, 'radio');
    ui.dirty_radio = false;
  }
  if (acts & ACT.SPEAKER_TOGGLE) log('hw', `Głośnik wewnętrzny (IO10 AMP_EN) → ${ui.speaker_on ? 'WŁ' : 'WYŁ'}`);
  if ((acts & ACT.BACKLIGHT_APPLY) && !fromRotate) {
    log('hw', `LEDC PWM 31,25 kHz → ${ui.backlight_pct}% (duty ${Math.floor((ui.backlight_pct * 255) / 100)}/255)`, 'bl');
    ui.dirty_backlight = false;
  }
  if (acts & ACT.ROTATION_APPLY) {
    log('hw', `ST7789 MADCTL (0x36) ← ${ui.rotate_180 ? '0xA0 → obrót 180°' : '0x60 → 0°'}`);
    ui.dirty_rotation = false;
  }
  if (acts & ACT.ENCODER_APPLY) {
    enc.half_step = ui.enc_half_step;
    log('hw', `Enkoder → ${ui.enc_half_step ? 'Półkrok (2 zbocza = krok)' : 'Pełny (4 zbocza = krok)'}`);
  }
  if (acts & ACT.WIFI_TOGGLE) {
    if (ui.wifi_on) {
      syncSchedAbort(sim.sched, monoS());
      startWifi();
    } else {
      stopWifi();
    }
  }
  if (acts & ACT.DNR_TOGGLE) log('hw', `Odszumianie DNR (USB/PCM) → ${ui.dnr_on ? 'WŁ' : 'WYŁ'}`);
  if (acts & ACT.USB_MODE_APPLY) {
    const mi = usbModeInfo(ui.usb_mode);
    log('hw', `Tryb USB → ${mi.label_pl}: NVS usb_mode=${mi.token}, restart → PID 0x${mi.pid.toString(16).toUpperCase()} ${mi.profile}`);
    simulateUsbReboot(USB_REBOOT.MODE);
  }
  if (acts & ACT.BOOTLOADER) {
    log('hw', 'Tryb wgrywania (BOOT) → RTC_CNTL_FORCE_DOWNLOAD_BOOT + esp_restart() → ROM USB-Serial/JTAG 303A:1001');
    simulateUsbReboot(USB_REBOOT.BOOTLOADER);
  }
}

function simulateUsbReboot(kind) {
  tel.usb_reboot = kind;
  setTimeout(() => {
    tel.usb_reboot = USB_REBOOT.NONE;
    if (kind === USB_REBOOT.BOOTLOADER) {
      log('hw', 'ROM download mode: wgraj firmware w Web Flasherze (symulacja wraca do aplikacji)');
    } else {
      const mi = usbModeInfo(ui.usb_mode);
      log('hw', `Ponowne wyliczenie USB: ${mi.product} (${ECZAS_USB_VID.toString(16).toUpperCase()}:${mi.pid.toString(16).toUpperCase()})`);
    }
  }, USB_REBOOT_SIM_MS);
}

function focusLabel() {
  if (ui.view === VIEW.MENU) return `„${menuItemLabelPl(ui.menu_cursor)}”`;
  if (ui.view === VIEW.ECZAS_TAB) return `„${eczasTabLabelPl(ui.eczas_cursor)}”`;
  return '';
}

function applyRotate(delta) {
  const act = uiRotate(ui, delta);
  const dir = delta > 0 ? 'prawo (+1)' : 'lewo (-1)';
  let what = '';
  if (ui.view === VIEW.MENU && !ui.menu_editing) what = ` → ${focusLabel()}`;
  else if (ui.view === VIEW.ECZAS_TAB) what = ` → ${focusLabel()}`;
  else if (act & ACT.BACKLIGHT_APPLY) {
    what = ` → LEDC PWM 31,25 kHz ${ui.backlight_pct}% (duty ${Math.floor((ui.backlight_pct * 255) / 100)}/255)`;
  } else if (act & ACT.RADIO_APPLY) {
    const lw = ui.mode === MODE.LW_TUNE && ui.view === VIEW.ANTENNA;
    if (lw || (ui.view === VIEW.MENU && ui.menu_cursor === MENU.LW_FREQ)) what = ` → SI4732 ${ui.lw_freq_khz} kHz`;
    else if (ui.view === VIEW.ANTENNA || (ui.view === VIEW.MENU && ui.menu_cursor === MENU.BFO)) what = ` → SI4732 BFO ${ui.bfo_hz} Hz`;
    else what = ` → głośność ${ui.volume}/63 (SI4732 RX_VOLUME=${rxVolume()})`;
  } else {
    what = ' (na granicy zakresu)';
  }
  log('ui', `Enkoder: ${dir}${what}`, `rot${delta > 0 ? '+' : '-'}`);
  processActions(true);
  sim.dirty = true;
}

function applyButton(ev, source = '') {
  const before = ui.view;
  const label = focusLabel();
  uiButton(ui, ev);
  const name = ev === BTN.LONG ? `Długi klik (≥ ${ATS_ENC_LONG_PRESS_MS} ms)` : 'Krótki klik';
  let msg = `${name}${source ? ` [${source}]` : ''}`;
  if (before !== ui.view) msg += ` → ekran ${VIEW_NAMES[ui.view]}`;
  else if (label && ev === BTN.SHORT) msg += ` → ${label}${ui.view === VIEW.MENU && ui.menu_editing ? ' (EDYCJA)' : ''}`;
  log('ui', msg);
  processActions();
  pressAnim();
  clickSound(true);
  sim.dirty = true;
}

/** One physical detent = one full quadrature cycle fed through the firmware encoder state machine. */
function detent(dir) {
  const seq = dir > 0 ? CW : CCW;
  for (const [a, b] of seq) {
    const step = encoderUpdateQuad(enc, a, b);
    if (step) applyRotate(step);
  }
  sim.angle += dir * DETENT_DEG;
  knobCap.style.transform = `rotate(${sim.angle}deg)`;
  knob.classList.add('tick');
  clearTimeout(detent.timer);
  detent.timer = setTimeout(() => knob.classList.remove('tick'), 90);
  clickSound(false);
  if (navigator.vibrate && detent.touch) navigator.vibrate(4);
}

function pressAnim() {
  knob.classList.add('pressed');
  clearTimeout(pressAnim.timer);
  pressAnim.timer = setTimeout(() => {
    if (!btn.down) knob.classList.remove('pressed');
  }, 120);
}

/* ===================== Encoder push button (real debounce + 650 ms long press) ===================== */

const btn = { down: false, suppressShort: false, doneUntil: 0 };

function nowMs() {
  return Math.floor(performance.now());
}

function pollButton() {
  const ev = encoderUpdateBtn(enc, btn.down, nowMs());
  if (ev === BTN.SHORT) {
    if (!btn.suppressShort) applyButton(BTN.SHORT, 'pokrętło');
    btn.suppressShort = false;
  } else if (ev === BTN.LONG) {
    applyButton(BTN.LONG, 'pokrętło');
    btn.doneUntil = performance.now() + 350;
  }
  let p = 0;
  if (btn.down && enc.btn_stable && !enc.long_fired) {
    p = Math.min(1, (nowMs() - enc.btn_press_start_ms) / ATS_ENC_LONG_PRESS_MS);
  }
  const done = performance.now() < btn.doneUntil || (btn.down && enc.long_fired);
  ring.style.strokeDasharray = done ? '100 100' : `${(p * 100).toFixed(1)} 100`;
  ring.classList.toggle('done', done);
}

/* ===================== Telemetry engine ===================== */

const FROZEN_TIME = polishLocalTime(Date.UTC(2026, 11, 1, 11, 34, 56) / 1000);

function walk(v, amp) {
  return params.noise ? v * 0.88 + (Math.random() - 0.5) * amp : 0;
}

const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

const monoS = () => Math.floor(performance.now() / 1000);
const nowPosix = () => Date.now() / 1000 + sim.clockOffsetS;
const mmss = (s) => `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;

/** One verified PCSK-225 frame (CRC OK) — exactly what ends the xx:57 listen window. */
function verifiedFrame(manual = false) {
  sim.fixSeq = (sim.fixSeq + 1) >>> 0;
  sim.lastFixPosix = nowPosix();
  if (!sim.timeSet) {
    sim.timeSet = true;
    log('hw', 'Dekoder PCSK-225: ramka OK → zegar ustawiony (SYNCHR.)');
  } else if (manual) {
    log('hw', 'Dekoder PCSK-225: zweryfikowana ramka (CRC OK) → zegar dosynchronizowany');
  }
}

/** Port of ats_sync_poll() (main.c): hourly xx:57 time-listen window on ATS-Mini V4. */
function runSyncScheduler(t) {
  const posix = nowPosix();
  const s = sim.sched;
  const ev = syncSchedStep(s, {
    wifi_user_on: ui.wifi_on,
    has_time: tel.has_time,
    minute: t.minute,
    second: t.second,
    mono_s: monoS(),
    fix_seq: sim.fixSeq,
    fix_age_s: sim.lastFixPosix === null ? ATS_SYNC_FIX_AGE_NONE : Math.max(0, Math.floor(posix - sim.lastFixPosix)),
  });
  if (ev === SYNC_EV.ENTER) {
    sim.wifiPhase = WIFI.OFF;
    sim.acq = 0;
    log('net', `NASŁUCH CZASU (xx:57): Wi-Fi + HTTP/NTP wstrzymane, ADC2 (IO11) nasłuchuje 225 kHz — Wi-Fi za ${mmss(s.rem_s)}`);
  } else if (ev === SYNC_EV.EXIT_FIX || ev === SYNC_EV.EXIT_TIMEOUT) {
    log('net', ev === SYNC_EV.EXIT_FIX
      ? 'Okno nasłuchu: nowa ramka PCSK-225 (CRC OK) → Wi-Fi + HTTP/NTP wznowione (Stratum 1)'
      : 'Okno nasłuchu: pełna godzina (xx:00:00) → Wi-Fi + HTTP/NTP wznowione');
    startWifi();
  } else if (ev === SYNC_EV.CANCEL) {
    log('net', 'Okno nasłuchu anulowane: Wi-Fi WYŁ przez użytkownika (ADC2 pracuje dalej)');
  }
  tel.wifi_sync_window = s.active;
  tel.wifi_sync_rem_s = s.active ? s.rem_s : 0;
  tel.wifi_sync_auto = ui.wifi_on;
}

function updateTelemetry(dtS) {
  const nz = sim.nz;
  nz.cnr = walk(nz.cnr, 0.5);
  nz.rssi = walk(nz.rssi, 1.6);
  nz.snr = walk(nz.snr, 1.4);
  nz.adc = walk(nz.adc, 2.5);
  nz.fif = walk(nz.fif, 0.25);

  tel.si4732_ok = true;
  refreshDerivedRadio();
  tel.panel_name = 'ST7789';
  tel.wifi_ssid = ATS_DEFAULT_HOSTNAME;

  tel.has_time = sim.timeSet;
  const t = params.live ? polishLocalTime(nowPosix()) : FROZEN_TIME;
  Object.assign(tel, {
    year: t.year, month: t.month, day: t.day, hour: t.hour, minute: t.minute, second: t.second, is_cest: t.is_cest,
  });

  // Hourly xx:57 listen window: Wi-Fi paused, ADC2 (IO11) listens; resumes on a fix or at xx:00:00
  runSyncScheduler(t);
  const listening = tel.wifi_sync_window;

  // Wi-Fi: connecting -> connected; ADC2 is paused while Wi-Fi is on (ESP32-S3 ADC2/Wi-Fi arbitration)
  const now = performance.now();
  if (ui.wifi_on && !listening && sim.wifiPhase === WIFI.OFF) startWifi();
  if ((!ui.wifi_on || listening) && sim.wifiPhase !== WIFI.OFF) sim.wifiPhase = WIFI.OFF;
  if (sim.wifiPhase === WIFI.CONNECTING && now - sim.wifiSince > 2200) {
    sim.wifiPhase = WIFI.CONNECTED;
    sim.ntpNext = now + 1200;
    log('net', `Wi-Fi połączone: ${WIFI_IP} (${ATS_DEFAULT_HOSTNAME}) • HTTP :80 • NTP Stratum-1 :123`);
  }
  tel.wifi_state = sim.wifiPhase;
  tel.wifi_ip = sim.wifiPhase === WIFI.CONNECTED ? WIFI_IP : '';
  tel.ntp_active = sim.wifiPhase === WIFI.CONNECTED;
  tel.wifi_paused_adc = ui.wifi_on && !listening;
  if (tel.ntp_active && now >= sim.ntpNext) {
    tel.ntp_requests = (tel.ntp_requests + 1) >>> 0;
    sim.ntpNext = now + 1500 + Math.random() * 3500;
    log('net', `NTP: odpowiedź dla 192.168.1.${20 + Math.floor(Math.random() * 30)} (łącznie ${tel.ntp_requests})`, 'ntp');
  }

  tel.rssi_dbuv = clamp(Math.round(params.rssi + nz.rssi), 0, 75);
  tel.snr_db = clamp(Math.round(Math.min(params.snr, tel.rssi_dbuv) + nz.snr), 0, 40);
  tel.adc_rms_pct = params.adc > 0 ? clamp(Math.round(params.adc + nz.adc), 0, 100) : 0;

  // PCSK-225 decoder: needs SSB patch, IO11 audio and ADC2 running; BFO detuning costs CNR
  const decoding = tel.ssb_active && !tel.wifi_paused_adc && tel.adc_rms_pct >= 5;
  const bfoOff = ui.bfo_hz - SI4732_ECZAS_BFO_DEFAULT;
  let cnr;
  if (decoding) {
    cnr = params.cnr + nz.cnr;
    if (tel.adc_rms_pct < 15) cnr *= tel.adc_rms_pct / 15;
    if (Math.abs(bfoOff) > 30) cnr -= (Math.abs(bfoOff) - 30) * 0.15;
  } else {
    cnr = -1.5 + nz.cnr * 0.5;
  }
  cnr = Math.round(cnr * 100) / 100;
  tel.cnr_db = Math.fround(cnr);
  const good = decoding && cnr >= 8;
  const fair = decoding && cnr >= 3;
  sim.acq = clamp(sim.acq + (good ? dtS : fair ? 0 : -2 * dtS), 0, 8);
  tel.frame_sync = fair && sim.acq >= 2;
  tel.fix_ok = good && sim.acq >= 5;
  // PCSK-225 sends a verified frame every few seconds while the decoder holds FIX
  if (tel.fix_ok && now >= sim.nextFrameMs) {
    sim.nextFrameMs = now + 3000;
    verifiedFrame();
  }
  tel.f_if_hz = decoding && tel.frame_sync ? Math.fround(Math.round((988.7 + bfoOff + nz.fif) * 100) / 100) : 0;
  tel.has_time = sim.timeSet;

  tel.usb_power = params.usb;
  tel.vbat_mv = params.usb ? 4420 : batteryPctToMv(params.bat);
}
/* ===================== Rendering ===================== */

function renderLcd() {
  renderFrameRgb565(ui, tel, frame);
  // Perceived brightness of the PWM-dimmed backlight (10..100% duty)
  const perceived = 18 + 0.82 * ui.backlight_pct;
  rgb565ToImageData(frame, image.data, ui.rotate_180, perceived);
  g2d.putImageData(image, 0, 0);
}

function screenHint() {
  switch (ui.view) {
    case VIEW.CLOCK:
      return 'ZEGAR ATOMOWY • Obrót: głośność • Klik: Menu • Długi: następny ekran';
    case VIEW.RADIO:
      return 'PR JEDYNKA 225 kHz • Obrót: głośność • Klik: Menu • Długi: następny ekran';
    case VIEW.ANTENNA:
      return ui.mode === MODE.LW_TUNE
        ? 'STROJENIE ANTENY • Obrót: częstotliwość LW ±1 kHz • Klik: Menu • Długi: następny ekran'
        : 'STROJENIE ANTENY • Obrót: BFO ±5 Hz (±100 Hz) • Klik: Menu • Długi: następny ekran';
    case VIEW.MENU:
      return ui.menu_editing
        ? `MENU PROJEKTU • EDYCJA ${focusLabel()}: obrót zmienia wartość • Klik: OK`
        : `MENU PROJEKTU • ${focusLabel()} • Obrót: wybór • Klik: otwórz/zaznacz • Długi: powrót`;
    default:
      return `ZAKŁADKA PCSK-225 • ${focusLabel()} • Klik: zaznacz [✓]/[ ] lub otwórz • Długi: Menu`;
  }
}

function row(dt, dd, cls = '') {
  return `<dt>${dt}</dt><dd class="${cls}">${dd}</dd>`;
}

const lastHtml = { si: '', esp: '' };

function setHtml(id, key, html) {
  if (lastHtml[key] !== html) {
    lastHtml[key] = html;
    $(id).innerHTML = html;
  }
}

function updateInspector() {
  const ssb = tel.ssb_active;
  const freq = tunedFreqKhz(ui, ssb);
  const sign = (v) => (v > 0 ? `+${v}` : `${v}`);
  const modeCls = ui.mode === MODE.ECZAS_SSB ? (ssb ? 'ok' : 'warn') : '';
  setHtml('insp-si', 'si', [
    row('Tryb', `${siModeText()} • ${modeLabelPl(ui.mode)}`, modeCls),
    row('Częstotliwość', `${freq} kHz${ui.mode === MODE.ECZAS_SSB && ssb ? ' (USB, nośna 225 kHz)' : ''}`),
    row('BFO', ssb ? `${sign(ui.bfo_hz)} Hz → ton ${1000 + ui.bfo_hz} Hz` : `${sign(ui.bfo_hz)} Hz (nieaktywny w AM)`),
    row('RX_VOLUME', ui.mode === MODE.ECZAS_SSB && ssb ? `${SI4732_ECZAS_FIXED_VOL}/63 (stały poziom LOUT → IO11)` : `${ui.volume}/63`),
    row('Głośnik AMP_EN', ui.speaker_on ? 'WŁ (IO10 = 1)' : 'WYŁ (IO10 = 0)', ui.speaker_on ? 'ok' : ''),
    row('RSQ', `RSSI ${tel.rssi_dbuv} dBµV • SNR ${tel.snr_db} dB`, tel.rssi_dbuv >= 35 ? 'ok' : tel.rssi_dbuv >= 20 ? 'warn' : 'bad'),
    row('Patch SSB', tel.patch_loaded ? 'WGRANY (NVS)' : 'BRAK → fallback 225 kHz AM', tel.patch_loaded ? 'ok' : 'warn'),
  ].join(''));

  const pct = batteryMvToPct(tel.vbat_mv);
  const dec = tel.fix_ok ? ['SYNCHR.', 'ok'] : tel.frame_sync ? ['ODBIÓR', ''] : ['SZUKAM', 'warn'];
  const wifiTxt = tel.wifi_sync_window
    ? `NASŁUCH CZASU 225 kHz • Wi-Fi + HTTP/NTP za ${mmss(tel.wifi_sync_rem_s)}`
    : tel.wifi_state === WIFI.CONNECTED
      ? `STA ${WIFI_IP} • HTTP :80 • NTP :123 (${tel.ntp_requests} zapytań)`
      : tel.wifi_state === WIFI.CONNECTING ? 'Łączenie… (start serwera)' : 'WYŁ';
  let syncTxt = 'nieaktywny (Wi-Fi WYŁ)';
  if (tel.wifi_sync_window) syncTxt = `TRWA • ${mmss(tel.wifi_sync_rem_s)} do wznowienia Wi-Fi`;
  else if (ui.wifi_on && tel.has_time) {
    const p2 = (n) => String(n % 24).padStart(2, '0');
    const h0 = tel.hour + (tel.minute >= 57 ? 1 : 0);
    syncTxt = `co godzinę • następne ${p2(h0)}:57–${p2(h0 + 1)}:00 (maks. 3 min)`;
  } else if (ui.wifi_on) syncTxt = 'brak czasu → okno 3 min po 57 min pracy Wi-Fi';
  setHtml('insp-esp', 'esp', [
    row('ADC2 IO11', tel.wifi_sync_window ? `NASŁUCH CZASU • 8 kS/s • ${tel.adc_rms_pct}%`
      : tel.wifi_paused_adc ? 'WSTRZYMANY (Wi-Fi)' : `AKTYWNY • 8 kS/s • ${tel.adc_rms_pct}%`,
    tel.wifi_sync_window ? 'ok' : tel.wifi_paused_adc ? 'purple' : tel.adc_rms_pct >= 15 ? 'ok' : tel.adc_rms_pct >= 5 ? 'warn' : 'bad'),
    row('Dekoder PCSK-225', `${dec[0]} • CNR ${tel.cnr_db.toFixed(1)} dB${tel.f_if_hz > 100 ? ` • IF ${tel.f_if_hz.toFixed(1)} Hz` : ''}`, dec[1]),
    row('Wi-Fi / HTTP / NTP', wifiTxt, tel.wifi_sync_window ? 'warn' : tel.wifi_state === WIFI.CONNECTED ? 'purple' : ui.wifi_on ? 'warn' : ''),
    row('Nasłuch czasu xx:57', syncTxt, tel.wifi_sync_window ? 'ok' : ''),
    row('Nazwa w sieci', `${ATS_DEFAULT_HOSTNAME} (DHCP / SoftAP)`),
    row('DNR USB', ui.dnr_on ? 'WŁ' : 'WYŁ', ui.dnr_on ? 'ok' : ''),
    row('Audio Web Serial (AUD)', ui.usb_audio_on ? 'WŁ (µ-law 8 kS/s, tryb Monitor)' : 'WYŁ', ui.usb_audio_on ? 'ok' : ''),
    row('PWM podświetlenia 31,25 kHz', `${ui.backlight_pct}% (duty ${Math.floor((ui.backlight_pct * 255) / 100)}/255)`),
    row('MADCTL', ui.rotate_180 ? '0xA0 • 180°' : '0x60 • 0°'),
    row('Enkoder', ui.enc_half_step ? 'Półkrok (±2)' : 'Pełny (±4)'),
    row('Zasilanie', tel.usb_power ? 'USB-C (VBAT > 4,3 V)' : `Bateria ${(tel.vbat_mv / 1000).toFixed(2)} V • ${pct}%`,
      tel.usb_power ? 'ok' : pct >= 35 ? '' : pct >= 15 ? 'warn' : 'bad'),
  ].join(''));

  const umi = usbModeInfo(ui.usb_mode);
  const hex4 = (v) => v.toString(16).toUpperCase().padStart(4, '0');
  const usbState = tel.usb_reboot === USB_REBOOT.BOOTLOADER ? ['ROM bootloader • USB JTAG/serial 303A:1001', 'warn']
    : tel.usb_reboot === USB_REBOOT.MODE ? ['Restart → ponowne wyliczenie USB…', 'warn'] : ['Zamontowane (USB-OTG, Full-Speed)', 'ok'];
  setHtml('insp-usb', 'usb', [
    row('Tryb USB', `${umi.label_pl}${ui.usb_mode === USB_MODE.MONITOR ? ' (domyślny)' : ''}`, umi.has_uac ? 'ok' : ''),
    row('VID:PID', `${hex4(ECZAS_USB_VID)}:${hex4(umi.pid)} • bcdDevice 0x0220`),
    row('Produkt (iProduct)', umi.product),
    row('Profil', umi.profile === 'UAC1' ? 'UAC1 (mikrofon 16 kHz / 16 bit / mono)'
      : umi.profile === 'UAC1+CDC-IAD' ? 'Composite (IAD): UAC1 16 kHz + CDC NMEA'
        : umi.cdc_is_nmea ? 'CDC NMEA ($GPZDA + $GPRMC @ 1 Hz)' : 'CDC-ACM (CLI + telemetria)', umi.has_uac ? 'ok' : ''),
    row('Sterownik w PC', USB_HOST_DRIVERS[ui.usb_mode] || USB_HOST_DRIVERS[0]),
    row('Audio UAC1', umi.has_uac
      ? (ui.mode === MODE.ECZAS_SSB ? '8→16 kHz ×2 + notch 988,7 Hz (demod. dostaje surowe próbki)' : '8→16 kHz ×2 (AM z IO11)')
      : 'brak (tryb bez audio)', umi.has_uac ? 'ok' : ''),
    row('Stan', usbState[0], usbState[1]),
  ].join(''));

  $('tel-line').textContent = formatTelemetryLine(ui, tel);
  $('view-pill').textContent = `Ekran: ${VIEW_NAMES[ui.view]}`;
  const hint = screenHint();
  if ($('screen-hint').textContent !== hint) $('screen-hint').textContent = hint;

  const badge = $('ant-badge');
  badge.textContent = `Antena ferrytowa 225 kHz • RSSI ${tel.rssi_dbuv} dBµV`;
  badge.classList.toggle('weak', tel.rssi_dbuv >= 20 && tel.rssi_dbuv < 35);
  badge.classList.toggle('none', tel.rssi_dbuv < 20);
  const led = $('pwr-led');
  led.classList.toggle('usb', tel.usb_power);
  led.classList.toggle('low', !tel.usb_power && pct < 15);
  document.querySelectorAll('[data-view]').forEach((b) => b.classList.toggle('active', Number(b.dataset.view) === ui.view));
}

let lastTick = performance.now();
let telAccum = 0;

function loop(now) {
  const dt = Math.min(0.5, (now - lastTick) / 1000);
  lastTick = now;
  telAccum += dt;
  pollButton();
  if (telAccum >= 0.1) {
    updateTelemetry(telAccum);
    telAccum = 0;
    sim.dirty = true;
  }
  if (sim.dirty && now - sim.lastRender >= 16) {
    renderLcd();
    sim.dirty = false;
    sim.lastRender = now;
  }
  if (now - sim.lastInspector >= 200) {
    updateInspector();
    sim.lastInspector = now;
  }
  requestAnimationFrame(loop);
}

/* ===================== Presets ===================== */

const PRESETS = {
  sync: {
    name: 'PCSK-225 SYNCHR. (14 dB)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.CLOCK, wifi_on: false, speaker_on: false, bfo_hz: SI4732_ECZAS_BFO_DEFAULT },
    params: { cnr: 14.5, adc: 55, rssi: 48, snr: 22, patch: true, live: true },
    acq: 8, timeSet: true,
  },
  jedynka: {
    name: 'PR Jedynka 225 kHz AM',
    ui: { mode: MODE.JEDYNKA_AM, view: VIEW.RADIO, wifi_on: false, speaker_on: true },
    params: { cnr: 14, adc: 55, rssi: 52, snr: 26, patch: true, noise: true },
    acq: 0, timeSet: true,
  },
  antenna: {
    name: 'Strojenie anteny (słaby sygnał)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.ANTENNA, wifi_on: false, speaker_on: false, bfo_hz: SI4732_ECZAS_BFO_DEFAULT },
    params: { cnr: 5, adc: 12, rssi: 22, snr: 8, patch: true, noise: true },
    acq: 2, timeSet: true,
  },
  noio11: {
    name: 'Bez lutu IO11 (samo flashowanie)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.ANTENNA, wifi_on: false, speaker_on: false },
    params: { cnr: 14, adc: 0, rssi: 46, snr: 20, patch: true },
    acq: 0, timeSet: false,
    note: 'Jedynka AM gra bez lutowania; dekoder PCSK-225 nie widzi sygnału na IO11 (BRAK IO11)',
  },
  nopatch: {
    name: 'Brak patcha SSB (fallback 225 AM)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.CLOCK, wifi_on: false, speaker_on: false },
    params: { cnr: 14, adc: 40, rssi: 46, snr: 20, patch: false },
    acq: 0, timeSet: false,
    note: 'Tryb PCSK-225 bez patcha: SI4732 strojony na 225 kHz AM (nie 224 kHz) — wgraj patch w Web Monitorze',
  },
  wifi: {
    name: 'Wi-Fi WŁ (Serwer HTTP + NTP)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.CLOCK, wifi_on: true, speaker_on: false, bfo_hz: SI4732_ECZAS_BFO_DEFAULT },
    params: { cnr: 14.5, adc: 55, rssi: 48, snr: 22, patch: true },
    acq: 8, timeSet: true,
  },
  okno57: {
    name: 'Okno xx:57 (Nasłuch czasu)',
    ui: { mode: MODE.ECZAS_SSB, view: VIEW.CLOCK, wifi_on: true, speaker_on: false, bfo_hz: SI4732_ECZAS_BFO_DEFAULT },
    // CNR 4.5 dB: za słaby sygnał na pewny FIX — odliczanie biegnie do 15:00:00
    params: { cnr: 4.5, adc: 48, rssi: 44, snr: 18, patch: true, live: true },
    acq: 0, timeSet: true, clockLocal: [14, 57, 30], lastFixAgoS: 3500,
    note: 'Zegar 14:57:30 → okno nasłuchu do 15:00:00. Kliknij „Symuluj ramkę PCSK-225 (CRC OK)” lub podnieś CNR, aby Wi-Fi wróciło od razu.',
  },
};

function applyPreset(key) {
  const p = PRESETS[key];
  if (!p) return;
  const wasWifi = ui.wifi_on;
  Object.assign(ui, p.ui);
  ui.menu_editing = false;
  ui.prev_view = ui.view;
  Object.assign(params, p.params);
  sim.acq = p.acq;
  sim.timeSet = p.timeSet;
  sim.clockOffsetS = 0;
  sim.sched = createSyncSched();
  if (p.clockLocal) {
    const [h, m, s] = p.clockLocal;
    const t = polishLocalTime(Date.now() / 1000);
    sim.clockOffsetS = h * 3600 + m * 60 + s - (t.hour * 3600 + t.minute * 60 + t.second);
  }
  sim.lastFixPosix = p.timeSet ? nowPosix() - (p.lastFixAgoS ?? 0) : null;
  if (!ui.wifi_on) sim.wifiPhase = WIFI.OFF;
  log('ui', `Scenariusz: ${p.name}`);
  ui.pending_actions |= ACT.RADIO_APPLY;
  if (wasWifi !== ui.wifi_on) ui.pending_actions |= ACT.WIFI_TOGGLE;
  processActions();
  if (p.note) log('hw', p.note);
  document.querySelectorAll('[data-preset]').forEach((b) => b.classList.toggle('active', b.dataset.preset === key));
  syncControls();
  updateTelemetry(0);
  sim.dirty = true;
}

/* ===================== Controls ===================== */

const SLIDERS = [
  ['cnr', 'sl-cnr', 'out-cnr', (v) => `${v.toFixed(1)} dB`],
  ['adc', 'sl-adc', 'out-adc', (v) => `${v}%`],
  ['rssi', 'sl-rssi', 'out-rssi', (v) => `${v} dBµV`],
  ['snr', 'sl-snr', 'out-snr', (v) => `${v} dB`],
  ['bat', 'sl-bat', 'out-bat', (v) => `${v}% (${(batteryPctToMv(v) / 1000).toFixed(2)} V)`],
];
const TOGGLES = [
  ['patch', 'tg-patch'], ['live', 'tg-live'], ['noise', 'tg-noise'], ['usb', 'tg-usb'], ['click', 'tg-click'],
];

function syncControls() {
  for (const [k, id, out, fmt] of SLIDERS) {
    $(id).value = String(params[k]);
    $(out).textContent = fmt(Number(params[k]));
  }
  for (const [k, id] of TOGGLES) $(id).checked = !!params[k];
}

function bindControls() {
  for (const [k, id, out, fmt] of SLIDERS) {
    $(id).addEventListener('input', (e) => {
      params[k] = Number(e.target.value);
      $(out).textContent = fmt(params[k]);
      document.querySelectorAll('[data-preset]').forEach((b) => b.classList.remove('active'));
      sim.dirty = true;
    });
  }
  for (const [k, id] of TOGGLES) {
    $(id).addEventListener('change', (e) => {
      params[k] = e.target.checked;
      if (k === 'patch') {
        refreshDerivedRadio();
        log('hw', params.patch
          ? 'Patch SSB zapisany w NVS → SI4732 POWER_UP z patchem (224 kHz USB)'
          : 'Patch SSB usunięty z NVS → PCSK-225 działa jako 225 kHz AM (fallback)');
        ui.pending_actions |= ACT.RADIO_APPLY;
        processActions();
      } else if (k === 'click' && params.click) {
        ensureAudio();
      }
      sim.dirty = true;
    });
  }

  document.querySelectorAll('[data-preset]').forEach((b) => b.addEventListener('click', () => applyPreset(b.dataset.preset)));

  document.querySelectorAll('[data-view]').forEach((b) => b.addEventListener('click', () => {
    const v = Number(b.dataset.view);
    if (v < VIEW.LIVE_COUNT) ui.prev_view = v;
    ui.view = v;
    ui.menu_editing = false;
    log('ui', `Skok do ekranu ${VIEW_NAMES[v]}`);
    sim.dirty = true;
  }));

  $('btn-left').addEventListener('click', () => detent(-1));
  $('btn-right').addEventListener('click', () => detent(1));
  $('btn-fix').addEventListener('click', () => {
    verifiedFrame(true);
    updateTelemetry(0);
    sim.dirty = true;
  });
  $('btn-short').addEventListener('click', () => applyButton(BTN.SHORT, 'przycisk'));
  $('btn-long').addEventListener('click', () => applyButton(BTN.LONG, 'przycisk'));

  document.querySelectorAll('[data-zoom]').forEach((b) => b.addEventListener('click', () => setZoom(b.dataset.zoom)));
  window.addEventListener('resize', () => {
    if (sim.zoom === 'fit') setZoom('fit');
  });
}

/* ===================== Zoom ===================== */

const RADIO_UNITS = 10 + 8 + 320 + 8 + 10 + 70 + 10 + 2;
const RADIO_UNITS_NARROW = 10 + 8 + 320 + 8 + 10 + 2;

function setZoom(z) {
  sim.zoom = z;
  let factor;
  if (z === 'fit') {
    const narrow = window.matchMedia('(max-width: 620px)').matches;
    const avail = stage.clientWidth - (narrow ? 10 : 26);
    factor = clamp(avail / (narrow ? RADIO_UNITS_NARROW : RADIO_UNITS), 0.5, 4);
    if (factor >= 2) factor = Math.floor(factor);
  } else {
    factor = Number(z);
  }
  stage.style.setProperty('--z', String(factor));
  document.querySelectorAll('[data-zoom]').forEach((b) => {
    const on = b.dataset.zoom === z;
    b.classList.toggle('active', on);
    b.setAttribute('aria-pressed', on ? 'true' : 'false');
  });
}

/* ===================== Knob: wheel, drag, press ===================== */

let wheelAcc = 0;

function onWheel(e) {
  e.preventDefault();
  detent.touch = false;
  let dy = e.deltaY;
  if (e.deltaMode === 1) dy *= 40;
  else if (e.deltaMode === 2) dy *= 800;
  if (Math.abs(dy) >= 50) {
    wheelAcc = 0;
    detent(Math.sign(dy));
    return;
  }
  wheelAcc += dy;
  if (Math.abs(wheelAcc) >= 50) {
    detent(Math.sign(wheelAcc));
    wheelAcc = 0;
  }
}

let drag = null;

function angleOf(e) {
  const r = knob.getBoundingClientRect();
  const cx = r.left + r.width / 2;
  const cy = r.top + r.height / 2;
  return { a: (Math.atan2(e.clientY - cy, e.clientX - cx) * 180) / Math.PI, d: Math.hypot(e.clientX - cx, e.clientY - cy) };
}

function bindKnob() {
  knob.addEventListener('wheel', onWheel, { passive: false });
  canvas.addEventListener('wheel', onWheel, { passive: false });

  knob.addEventListener('pointerdown', (e) => {
    if (e.button !== 0) return;
    e.preventDefault();
    knob.setPointerCapture(e.pointerId);
    knob.focus({ preventScroll: true });
    detent.touch = e.pointerType === 'touch';
    const { a } = angleOf(e);
    drag = { id: e.pointerId, last: a, acc: 0, rotated: false };
    btn.suppressShort = false;
    btn.down = true;
    knob.classList.add('pressed');
    ensureAudio();
    pollButton();
  });

  knob.addEventListener('pointermove', (e) => {
    if (!drag || e.pointerId !== drag.id) return;
    const { a, d } = angleOf(e);
    let delta = a - drag.last;
    if (delta > 180) delta -= 360;
    if (delta < -180) delta += 360;
    drag.last = a;
    if (d < 6) return;
    drag.acc += delta;
    if (!drag.rotated && Math.abs(drag.acc) > 10 && !enc.long_fired) {
      drag.rotated = true;
      btn.suppressShort = true;
      btn.down = false;
    }
    if (!drag.rotated) return;
    while (drag.acc >= DETENT_DEG) {
      drag.acc -= DETENT_DEG;
      detent(1);
    }
    while (drag.acc <= -DETENT_DEG) {
      drag.acc += DETENT_DEG;
      detent(-1);
    }
  });

  const end = (e) => {
    if (!drag || e.pointerId !== drag.id) return;
    drag = null;
    btn.down = false;
    knob.classList.remove('pressed');
    pollButton();
  };
  knob.addEventListener('pointerup', end);
  knob.addEventListener('pointercancel', end);
  knob.addEventListener('lostpointercapture', end);
  knob.addEventListener('contextmenu', (e) => e.preventDefault());
}

/* ===================== Keyboard ===================== */

const CLICKABLE = new Set(['BUTTON', 'A', 'SUMMARY']);

function isTextEntry(t) {
  if (t.isContentEditable || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT') return true;
  return t.tagName === 'INPUT' && !['checkbox', 'radio', 'button'].includes(t.type);
}

function bindKeyboard() {
  document.addEventListener('keydown', (e) => {
    if (e.altKey || e.ctrlKey || e.metaKey) return;
    const t = e.target;
    const onKnob = t === knob;
    const onPage = t === document.body || t === document.documentElement || onKnob;
    const nativeActivate = !onKnob && (CLICKABLE.has(t.tagName) || (t.tagName === 'INPUT' && t.type === 'checkbox'));
    if (isTextEntry(t) && e.key !== 'Escape') return;
    if (nativeActivate && (e.key === 'Enter' || e.key === ' ')) return;
    detent.touch = false;
    switch (e.key) {
      case 'ArrowLeft':
      case 'ArrowUp':
        e.preventDefault();
        detent(-1);
        break;
      case 'ArrowRight':
      case 'ArrowDown':
        e.preventDefault();
        detent(1);
        break;
      case 'Enter':
        e.preventDefault();
        if (!e.repeat) applyButton(e.shiftKey ? BTN.LONG : BTN.SHORT, 'klawiatura');
        break;
      case ' ':
        e.preventDefault();
        if (!e.repeat) applyButton(BTN.SHORT, 'klawiatura');
        break;
      case 'Escape':
        if (!e.repeat) applyButton(BTN.LONG, 'klawiatura');
        break;
      case 'Tab':
        if (onPage && !e.shiftKey) {
          e.preventDefault();
          if (!e.repeat) applyButton(BTN.LONG, 'klawiatura');
        }
        break;
      default:
        break;
    }
  });
}

/* ===================== Boot ===================== */

function boot() {
  log('hw', 'ESP32-S3 boot: ats_ui_init() → Jedynka AM, głośność 45, BFO -11 Hz, jasność 80%');
  processActions();
  bindControls();
  bindKnob();
  bindKeyboard();
  setZoom(window.innerWidth < 980 ? 'fit' : '2');
  applyPreset('sync');
  renderLcd();
  updateInspector();
  requestAnimationFrame(loop);
}

boot();
