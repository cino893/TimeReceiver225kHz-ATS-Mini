// Unit + C-vs-JS pixel parity tests for the ATS-Mini V4 web simulator (site/ats_sim.js).
//
//   node --test site/test_ats_sim.mjs
//
// Pure-JS tests always run. The pixel parity test compiles the REAL firmware
// ats_mini_{font,ui,render}.c + si4732_proto.c with ESP32/firmware/test/sim_dump_frames.c
// (or uses ATS_SIM_C_BIN) and compares every pixel of every scenario frame.
// Set ATS_SIM_REQUIRE_PARITY=1 (CI) to fail instead of skip when no C compiler exists.
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import test from 'node:test';
import assert from 'node:assert/strict';

import * as sim from './ats_sim.js';

const {
  ATS_LCD_W, ATS_LCD_H, MODE, VIEW, MENU, ECZAS, WIFI, BTN, ACT, COL,
  createSimState, createDefaultTelemetry, uiStep, uiRotate, uiButton, uiTakeActions,
  renderFrameRgb565, renderStripRgb565, rgb565ToImageData, snprintf,
} = sim;

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const SRC = path.join(ROOT, 'ESP32', 'firmware', 'src');
const readSrc = (f) => fs.readFileSync(path.join(SRC, f), 'utf8');
const N_PX = ATS_LCD_W * ATS_LCD_H;
const td = new TextDecoder();
const str = (bytes) => td.decode(bytes);

/* ------------------------------------------------------------------ font */

test('font tables match ats_mini_font.c byte-for-byte', () => {
  const src = readSrc('ats_mini_font.c');
  const ascii = src.split('FONT_ASCII[95] = {')[1].split('};')[0];
  const rows = [...ascii.matchAll(/\{\{([^}]*)\}\}/g)].map((m) => m[1].split(',').map((v) => parseInt(v, 16)));
  assert.equal(rows.length, 95);
  assert.deepEqual(sim.FONT_ASCII.map((g) => [...g]), rows);

  const ext = src.split('FONT_EXT[] = {')[1].split('};')[0];
  const extRows = [...ext.matchAll(/\{0x([0-9A-F]+)u, \{\{([^}]*)\}\}\}/g)]
    .map((m) => [parseInt(m[1], 16), m[2].split(',').map((v) => parseInt(v, 16))]);
  assert.equal(extRows.length, 24);
  assert.deepEqual(sim.FONT_EXT.map(([cp, g]) => [cp, [...g]]), extRows);
});

test('all Polish diacritics and symbols have dedicated glyphs (no "?" fallback)', () => {
  const qmark = sim.fontLookup(0x3f);
  for (const ch of 'ĄĆĘŁŃÓŚŹŻąćęłńóśźż°µ±→←•') {
    const g = sim.fontLookup(ch.codePointAt(0));
    assert.notEqual(g, qmark, `glyph for ${ch}`);
    assert.ok(g.some((r) => r !== 0), `non-empty glyph for ${ch}`);
  }
  assert.equal(sim.fontLookup(0x03bc), sim.fontLookup(0x00b5), 'Greek mu maps to micro sign');
  assert.equal(sim.fontLookup(0x2014), sim.fontLookup(0x2d), 'em dash maps to "-"');
  assert.equal(sim.fontLookup(0x4e00), qmark, 'unknown codepoint falls back to "?"');
});

test('UTF-8 decoder mirrors ats_utf8_next() incl. malformed input', () => {
  assert.deepEqual(sim.utf8Codepoints('Zażółć gęślą jaźń'), [...'Zażółć gęślą jaźń'].map((c) => c.codePointAt(0)));
  assert.deepEqual(sim.utf8Codepoints(new Uint8Array([0xc5])), [0x3f], 'truncated 2-byte sequence');
  assert.deepEqual(sim.utf8Codepoints(new Uint8Array([0xc0, 0x80, 0x41])), [0x3f, 0x41], 'overlong NUL');
  assert.deepEqual(sim.utf8Codepoints(new Uint8Array([0x80, 0x41])), [0x3f, 0x41], 'stray continuation');
  assert.deepEqual(sim.utf8Codepoints(new Uint8Array([0x41, 0x00, 0x42])), [0x41], 'stops at NUL');
  assert.equal(sim.fontMeasurePx('Wi-Fi WŁ', 1), 8 * 6 - 1);
  assert.equal(sim.fontMeasurePx('', 2), 0);
  assert.equal(sim.fontMeasurePx('12:00:00', 4), 8 * 24 - 4);
});

/* -------------------------------------------------- constants & labels */

test('constants, enums, palette and Polish labels match the C sources', () => {
  const hdr = readSrc('ats_mini_ui.h');
  const def = (name) => Number(hdr.match(new RegExp(`#define ${name}\\s+\\(?(-?\\d+)`))[1]);
  assert.equal(sim.ATS_ENC_LONG_PRESS_MS, def('ATS_ENC_LONG_PRESS_MS'));
  assert.equal(sim.ATS_ENC_DEBOUNCE_MS, def('ATS_ENC_DEBOUNCE_MS'));
  assert.equal(sim.ATS_BFO_UI_MIN_HZ, def('ATS_BFO_UI_MIN_HZ'));
  assert.equal(sim.ATS_BFO_UI_MAX_HZ, def('ATS_BFO_UI_MAX_HZ'));
  assert.equal(sim.ATS_BFO_ANT_MIN_HZ, def('ATS_BFO_ANT_MIN_HZ'));
  assert.equal(sim.ATS_BFO_ANT_MAX_HZ, def('ATS_BFO_ANT_MAX_HZ'));
  assert.equal(sim.ATS_BFO_UI_STEP_HZ, def('ATS_BFO_UI_STEP_HZ'));
  assert.equal(sim.ATS_MENU_VISIBLE_ROWS, def('ATS_MENU_VISIBLE_ROWS'));
  assert.equal(sim.ATS_ECZAS_VISIBLE_ROWS, def('ATS_ECZAS_VISIBLE_ROWS'));
  assert.equal(ATS_LCD_W, def('ATS_LCD_W'));
  assert.equal(ATS_LCD_H, def('ATS_LCD_H'));

  const enumVal = (name) => {
    const m = hdr.match(new RegExp(`\\b${name}\\s*=\\s*\\(?(\\d+)u?(?:\\s*<<\\s*(\\d+)\\))?`));
    return m[2] !== undefined ? Number(m[1]) << Number(m[2]) : Number(m[1]);
  };
  for (const [k, v] of Object.entries(MODE)) assert.equal(v, enumVal(`ATS_MODE_${k}`), k);
  for (const [k, v] of Object.entries(VIEW)) assert.equal(v, enumVal(`ATS_VIEW_${k}`), k);
  for (const [k, v] of Object.entries(MENU)) assert.equal(v, enumVal(`ATS_MENU_${k}`), k);
  for (const [k, v] of Object.entries(WIFI)) assert.equal(v, enumVal(`ATS_WIFI_${k}`), k);
  for (const [k, v] of Object.entries(BTN)) assert.equal(v, enumVal(`ATS_BTN_${k}`), k);
  for (const [k, v] of Object.entries(ACT)) assert.equal(v, enumVal(`ATS_ACT_${k}`), k);
  const ecz = { HTTP_WIFI: 'HTTP_WIFI', DNR: 'DNR', USB_MODE: 'USB_MODE', SPEAKER: 'SPEAKER', OPEN_CLOCK: 'OPEN_CLOCK', OPEN_ANTENNA: 'OPEN_ANTENNA', BACK: 'BACK', COUNT: 'TAB_COUNT' };
  for (const [k, c] of Object.entries(ecz)) assert.equal(ECZAS[k], enumVal(`ATS_ECZAS_${c}`), k);
  for (const [k, v] of Object.entries(sim.USB_REBOOT)) assert.equal(v, enumVal(`ATS_USB_REBOOT_${k}`), k);

  const uhdr = readSrc('usb_mode_proto.h');
  const usrc = readSrc('usb_mode_proto.c');
  const uenum = (name) => Number(uhdr.match(new RegExp(`\\b${name}\\s*=\\s*(\\d+)`))[1]);
  for (const [k, v] of Object.entries(sim.USB_MODE)) assert.equal(v, uenum(`USB_MODE_${k}`), `USB_MODE_${k}`);
  assert.equal(sim.ECZAS_USB_VID, Number(uhdr.match(/#define ECZAS_USB_VID\s+(0x[0-9A-Fa-f]+)u/)[1]));
  const rows = [...usrc.split('USB_MODES[USB_MODE_COUNT] = {')[1].split('};')[0]
    .matchAll(/\{\s*(USB_MODE_\w+),\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)",\s*(ECZAS_USB_PID_\w+),\s*(true|false),\s*(true|false),\s*(true|false)\s*\}/g)];
  assert.equal(rows.length, sim.USB_MODE.COUNT);
  rows.forEach((r, i) => {
    const js = sim.USB_MODES[i];
    const pid = Number(uhdr.match(new RegExp(`#define ${r[7]}\\s+(0x[0-9A-Fa-f]+)u`))[1]);
    assert.deepEqual([js.token, js.cmd, js.label_pl, js.product, js.profile, js.pid, js.has_cdc, js.has_uac, js.cdc_is_nmea],
      [r[2], r[3], r[4], r[5], r[6], pid, r[8] === 'true', r[9] === 'true', r[10] === 'true'], `USB mode row ${i}`);
  });

  const proto = readSrc('si4732_proto.h');
  const pdef = (name) => Number(proto.match(new RegExp(`#define ${name}\\s+\\(?(-?\\d+)`))[1]);
  assert.equal(sim.SI4732_ECZAS_AM_KHZ, pdef('SI4732_ECZAS_AM_KHZ'));
  assert.equal(sim.SI4732_ECZAS_SSB_KHZ, pdef('SI4732_ECZAS_SSB_KHZ'));
  assert.equal(sim.SI4732_ECZAS_BFO_DEFAULT, pdef('SI4732_ECZAS_BFO_DEFAULT'));
  assert.equal(sim.SI4732_VOL_MAX, pdef('SI4732_VOL_MAX'));

  const render = readSrc('ats_mini_render.c');
  const cols = [...render.matchAll(/#define COL_(\w+)\s+RGB565\((\d+), (\d+), (\d+)\)/g)];
  assert.equal(cols.length, Object.keys(COL).length);
  for (const [, name, r, g, b] of cols) assert.equal(COL[name], sim.rgb565(+r, +g, +b), `COL_${name}`);

  const ui = readSrc('ats_mini_ui.c');
  const strList = (marker) => [...ui.split(marker)[1].split('};')[0].matchAll(/"([^"]*)"/g)].map((m) => m[1]);
  assert.deepEqual([...sim.PL_MENU_LABELS], strList('PL_MENU_LABELS[ATS_MENU_COUNT] = {'));
  assert.deepEqual([...sim.PL_ECZAS_TAB_LABELS], strList('PL_ECZAS_TAB_LABELS[ATS_ECZAS_TAB_COUNT] = {'));
  assert.deepEqual(strList('PL_WEEKDAYS[7] = {'),
    ['Niedziela', 'Poniedziałek', 'Wtorek', 'Środa', 'Czwartek', 'Piątek', 'Sobota']);
});

test('helpers: weekday, battery curve, tuned frequency, Polish local time (CET/CEST)', () => {
  assert.equal(sim.polishWeekday(2026, 12, 1), 'Wtorek');
  assert.equal(sim.polishWeekday(2024, 2, 29), 'Czwartek');
  assert.equal(sim.batteryMvToPct(3200), 0);
  assert.equal(sim.batteryMvToPct(3950), 76);
  assert.equal(sim.batteryMvToPct(4180), 100);
  for (const pct of [0, 1, 15, 33, 50, 76, 99, 100]) {
    assert.equal(sim.batteryMvToPct(sim.batteryPctToMv(pct)), pct, `inverse ${pct}%`);
  }
  const ui = createSimState();
  ui.mode = MODE.ECZAS_SSB;
  assert.equal(sim.tunedFreqKhz(ui, true), 224);
  assert.equal(sim.tunedFreqKhz(ui, false), 225, 'honest 225 kHz AM fallback without SSB patch');
  ui.mode = MODE.LW_TUNE;
  ui.lw_freq_khz = 198;
  assert.equal(sim.tunedFreqKhz(ui, false), 198);

  // 2026-03-29 00:59:59 UTC = 01:59:59 CET; 01:00:00 UTC = 03:00:00 CEST
  const a = sim.polishLocalTime(Date.UTC(2026, 2, 29, 0, 59, 59) / 1000);
  assert.deepEqual([a.hour, a.minute, a.second, a.is_cest], [1, 59, 59, false]);
  const b = sim.polishLocalTime(Date.UTC(2026, 2, 29, 1, 0, 0) / 1000);
  assert.deepEqual([b.hour, b.is_cest], [3, true]);
  const c = sim.polishLocalTime(Date.UTC(2026, 9, 25, 1, 0, 0) / 1000);
  assert.deepEqual([c.hour, c.is_cest], [2, false]);
  const d = sim.polishLocalTime(Date.UTC(2026, 11, 31, 23, 30, 0) / 1000);
  assert.deepEqual([d.year, d.month, d.day, d.hour, d.minute], [2027, 1, 1, 0, 30]);
});

test('snprintf subset follows glibc (%+4.1f ties-to-even, -0.0, padding, truncation)', () => {
  assert.equal(str(snprintf(64, '%+4.1f dB', 14.2)), '+14.2 dB');
  assert.equal(str(snprintf(64, '%+4.1f', 0.25)), '+0.2');
  assert.equal(str(snprintf(64, '%+4.1f', 0.75)), '+0.8');
  assert.equal(str(snprintf(64, '%+5.1f', -0.04)), ' -0.0');
  assert.equal(str(snprintf(64, '%+4.1f', -0)), '-0.0');
  assert.equal(str(snprintf(64, '%.1f', 988.75)), '988.8');
  assert.equal(str(snprintf(64, '%.1f', Math.fround(988.7))), '988.7');
  assert.equal(str(snprintf(64, '%2u|%02u|%04u|%+d|%+d|%u%%', 5, 7, 2026, -11, 0, 80)), ' 5|07|2026|-11|+0|80%');
  assert.equal(str(snprintf(6, 'ŁŁŁ')), 'ŁŁ\uFFFD', 'byte truncation to cap-1 can split UTF-8');
  assert.equal(snprintf(6, 'ŁŁŁ').length, 5);
});

/* ------------------------------------------------------------ encoder */

function turn(enc, seq) {
  let sum = 0;
  for (const [a, b] of seq) sum += sim.encoderUpdateQuad(enc, a, b);
  return sum;
}
const CW = [[0, 1], [0, 0], [1, 0], [1, 1]];
const CCW = [[1, 0], [0, 0], [0, 1], [1, 1]];

test('rotary encoder quadrature: full-step (±4) and half-step (±2) detents', () => {
  const enc = sim.createEncoder(true, true, false);
  assert.equal(turn(enc, CW), 1);
  assert.equal(turn(enc, CCW), -1);
  assert.equal(turn(enc, CW.slice(0, 2)), 0, 'half a detent does not step in full-step mode');
  assert.equal(turn(enc, [[1, 1]]), 0, 'rest state (AB=11) resyncs accumulator');
  enc.half_step = true;
  assert.equal(turn(enc, CW), 2, 'half-step mode doubles resolution');
});

test('encoder button: 25 ms debounce, short < 650 ms, long >= 650 ms fires once', () => {
  const enc = sim.createEncoder(true, true, false);
  const events = [];
  const press = (from, to, pressed) => {
    for (let t = from; t <= to; t += 5) {
      const ev = sim.encoderUpdateBtn(enc, pressed, t);
      if (ev !== BTN.NONE) events.push([t, ev]);
    }
  };
  press(0, 300, true);
  press(305, 400, false);
  assert.deepEqual(events, [[330, BTN.SHORT]]);
  events.length = 0;
  press(1000, 2000, true);
  press(2005, 2100, false);
  assert.deepEqual(events, [[1025 + 650, BTN.LONG]], 'long fires exactly once, no short on release');
  events.length = 0;
  press(3000, 3015, true);
  press(3020, 3100, false);
  assert.deepEqual(events, [], 'glitch shorter than debounce is ignored');
  assert.equal(sim.classifyPress(649), BTN.SHORT);
  assert.equal(sim.classifyPress(650), BTN.LONG);
});

/* ---------------------------------------------------- UI state machine */

test('boot defaults match ats_ui_init()', () => {
  const ui = createSimState();
  assert.equal(ui.mode, MODE.JEDYNKA_AM);
  assert.equal(ui.view, VIEW.CLOCK);
  assert.equal(ui.bfo_hz, -11);
  assert.equal(ui.volume, 45);
  assert.equal(ui.backlight_pct, 80);
  assert.equal(ui.lw_freq_khz, 225);
  assert.equal(ui.speaker_on, true);
  assert.deepEqual([ui.wifi_on, ui.dnr_on, ui.usb_audio_on, ui.rotate_180, ui.enc_half_step], [false, false, false, false, false]);
  assert.deepEqual([ui.usb_mode, ui.usb_mode_sel, ui.eczas_editing], [sim.USB_MODE.MONITOR, sim.USB_MODE.MONITOR, false],
    'fresh flash boots in USB Monitor mode');
  assert.equal(uiTakeActions(ui), ACT.RADIO_APPLY | ACT.BACKLIGHT_APPLY | ACT.ROTATION_APPLY);
  assert.equal(uiTakeActions(ui), 0);
});

test('short press opens MENU PROJEKTU, long press cycles live screens / goes back', () => {
  const ui = createSimState();
  assert.equal(uiStep(ui, 0, BTN.LONG), 0);
  assert.equal(ui.view, VIEW.RADIO);
  uiStep(ui, 0, BTN.LONG);
  assert.equal(ui.view, VIEW.ANTENNA);
  uiStep(ui, 0, BTN.SHORT);
  assert.equal(ui.view, VIEW.MENU);
  assert.equal(ui.prev_view, VIEW.ANTENNA);
  uiStep(ui, 0, BTN.LONG);
  assert.equal(ui.view, VIEW.ANTENNA, 'long press in menu returns to previous live screen');
  uiStep(ui, 0, BTN.LONG);
  assert.equal(ui.view, VIEW.CLOCK, 'live screens wrap around');
  assert.equal(uiStep(ui, 3), ACT.RADIO_APPLY);
  assert.equal(ui.volume, 51, 'rotation on live screen = volume ±2');
});

test('menu scroll, numeric edit bounds and checkbox toggles', () => {
  const ui = createSimState();
  uiStep(ui, 0, BTN.SHORT);
  for (let i = 0; i < 20; i++) uiRotate(ui, 1);
  assert.equal(ui.menu_cursor, MENU.BACK);
  assert.equal(ui.menu_scroll, MENU.COUNT - sim.ATS_MENU_VISIBLE_ROWS);
  for (let i = 0; i < 20; i++) uiRotate(ui, -1);
  assert.deepEqual([ui.menu_cursor, ui.menu_scroll], [0, 0]);

  const goto = (item) => { while (ui.menu_cursor < item) uiRotate(ui, 1); while (ui.menu_cursor > item) uiRotate(ui, -1); };
  goto(MENU.VOLUME);
  uiButton(ui, BTN.SHORT);
  assert.equal(ui.menu_editing, true);
  for (let i = 0; i < 40; i++) uiRotate(ui, 1);
  assert.equal(ui.volume, 63);
  for (let i = 0; i < 40; i++) uiRotate(ui, -1);
  assert.equal(ui.volume, 0);
  uiButton(ui, BTN.SHORT);
  assert.equal(ui.menu_editing, false);

  goto(MENU.BFO);
  uiButton(ui, BTN.SHORT);
  for (let i = 0; i < 100; i++) uiRotate(ui, 1);
  assert.equal(ui.bfo_hz, 200);
  for (let i = 0; i < 100; i++) uiRotate(ui, -1);
  assert.equal(ui.bfo_hz, -200);
  uiButton(ui, BTN.SHORT);

  goto(MENU.LW_FREQ);
  uiButton(ui, BTN.SHORT);
  for (let i = 0; i < 100; i++) uiRotate(ui, -1);
  assert.equal(ui.lw_freq_khz, 153);
  for (let i = 0; i < 200; i++) uiRotate(ui, 1);
  assert.equal(ui.lw_freq_khz, 279);
  uiButton(ui, BTN.SHORT);

  goto(MENU.BACKLIGHT);
  uiButton(ui, BTN.SHORT);
  uiTakeActions(ui);
  for (let i = 0; i < 20; i++) uiRotate(ui, -1);
  assert.equal(ui.backlight_pct, 10);
  assert.equal(uiTakeActions(ui), ACT.BACKLIGHT_APPLY);
  uiButton(ui, BTN.SHORT);

  goto(MENU.ROTATION);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.ROTATION_APPLY);
  assert.equal(ui.rotate_180, true);
  goto(MENU.ENCODER);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.ENCODER_APPLY);
  assert.equal(ui.enc_half_step, true);

  goto(MENU.WIFI);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.WIFI_TOGGLE);
  goto(MENU.DNR);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.DNR_TOGGLE);
  goto(MENU.USB_MODE);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.NONE, '1st click: edit Tryb USB');
  assert.equal(ui.menu_editing, true);
  uiRotate(ui, -1);
  assert.equal(ui.menu_cursor, MENU.USB_MODE, 'rotation edits the value');
  assert.equal(ui.usb_mode_sel, sim.USB_MODE.RADIO_TIME, 'Monitor wraps back to Radio+Czas');
  assert.equal(uiButton(ui, BTN.SHORT), ACT.USB_MODE_APPLY, '2nd click: persist + reboot');
  assert.deepEqual([ui.usb_mode, ui.menu_editing], [sim.USB_MODE.RADIO_TIME, false]);
  uiButton(ui, BTN.SHORT);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.NONE, 'unchanged mode: no reboot');
  goto(MENU.BOOTLOADER);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.BOOTLOADER);
  assert.equal(ui.view, VIEW.MENU);
  goto(MENU.SPEAKER);
  assert.equal(uiButton(ui, BTN.SHORT), ACT.RADIO_APPLY | ACT.SPEAKER_TOGGLE);
  assert.deepEqual([ui.wifi_on, ui.dnr_on, ui.usb_audio_on, ui.speaker_on], [true, true, false, false]);

  ui.speaker_on = true;
  goto(MENU.MODE);
  ui.mode = MODE.LW_TUNE;
  assert.equal(uiButton(ui, BTN.SHORT), ACT.RADIO_APPLY | ACT.MODE_CHANGED);
  assert.equal(ui.mode, MODE.ECZAS_SSB);
  assert.equal(ui.speaker_on, false, 'entering e-CzasPL mode mutes the speaker (H2)');

  goto(MENU.BACK);
  uiButton(ui, BTN.SHORT);
  assert.equal(ui.view, VIEW.CLOCK);
});

test('antenna screen rotation tunes BFO ±100 Hz (or LW kHz in LW mode)', () => {
  const ui = createSimState();
  ui.view = VIEW.ANTENNA;
  for (let i = 0; i < 50; i++) uiRotate(ui, 1);
  assert.equal(ui.bfo_hz, 100);
  for (let i = 0; i < 50; i++) uiRotate(ui, -1);
  assert.equal(ui.bfo_hz, -100);
  ui.mode = MODE.LW_TUNE;
  uiRotate(ui, -1);
  assert.equal(ui.lw_freq_khz, 224);
});

test('Zakładka e-CzasPL: scroll, checkbox toggles, quick views and back', () => {
  const ui = createSimState();
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, 0, BTN.SHORT);
  assert.equal(ui.view, VIEW.ECZAS_TAB);
  assert.equal(uiStep(ui, 0, BTN.SHORT), ACT.WIFI_TOGGLE);
  assert.equal(uiStep(ui, 1, BTN.SHORT), ACT.DNR_TOGGLE);
  assert.equal(uiStep(ui, 1, BTN.SHORT), ACT.NONE, 'Tryb USB: start selection');
  assert.equal(ui.eczas_editing, true);
  assert.equal(uiStep(ui, 1, BTN.SHORT), ACT.USB_MODE_APPLY, 'Monitor -> Czas (NMEA)');
  assert.deepEqual([ui.eczas_cursor, ui.usb_mode, ui.eczas_editing], [ECZAS.USB_MODE, sim.USB_MODE.TIME_NMEA, false]);
  assert.equal(uiStep(ui, 1, BTN.SHORT), ACT.RADIO_APPLY | ACT.SPEAKER_TOGGLE);
  assert.deepEqual([ui.wifi_on, ui.dnr_on, ui.usb_audio_on, ui.speaker_on], [true, true, false, false]);
  for (let i = 0; i < 10; i++) uiRotate(ui, 1);
  assert.deepEqual([ui.eczas_cursor, ui.eczas_scroll], [ECZAS.BACK, ECZAS.COUNT - sim.ATS_ECZAS_VISIBLE_ROWS]);
  uiStep(ui, 0, BTN.SHORT);
  assert.equal(ui.view, VIEW.MENU);
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, -1, BTN.SHORT);
  assert.equal(ui.view, VIEW.ANTENNA, 'quick view: Strojenie Anteny');
  assert.equal(ui.prev_view, VIEW.ANTENNA);
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, -1, BTN.SHORT);
  assert.equal(ui.view, VIEW.CLOCK, 'quick view: Zegar Atomowy');
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, 0, BTN.SHORT);
  uiStep(ui, 0, BTN.LONG);
  assert.equal(ui.view, VIEW.MENU, 'long press in tab returns to menu');
});

/* ----------------------------------------------------------- renderer */

function syncTelemetry() {
  return {
    ...createDefaultTelemetry(),
    has_time: true, year: 2026, month: 12, day: 1, hour: 22, minute: 2, second: 24,
    is_cest: false, fix_ok: true, frame_sync: true, cnr_db: 14.2, f_if_hz: 988.7,
    rssi_dbuv: 48, snr_db: 22, adc_rms_pct: 55, vbat_mv: 3950, patch_loaded: true, ssb_active: true,
  };
}

test('all 5 screens render crisp non-empty frames; 17-row swapped strips == full frame', () => {
  const tel = syncTelemetry();
  const seen = new Set();
  for (let v = 0; v < VIEW.COUNT; v++) {
    const ui = createSimState();
    ui.mode = MODE.ECZAS_SSB;
    ui.view = v;
    const full = renderFrameRgb565(ui, tel);
    assert.equal(full.length, N_PX);
    const colors = new Set(full);
    assert.ok(colors.size >= 6, `view ${v} uses ${colors.size} colors`);
    for (const c of colors) assert.ok(Object.values(COL).includes(c), `view ${v}: palette-only color 0x${c.toString(16)}`);
    let transitions = 0;
    for (let i = 1; i < N_PX; i++) if (full[i] !== full[i - 1]) transitions++;
    assert.ok(transitions > 500, `view ${v} has detail (${transitions} transitions)`);

    const strips = new Uint16Array(N_PX);
    const buf = new Uint16Array(ATS_LCD_W * sim.ATS_LCD_STRIP_H);
    for (let y = 0; y < ATS_LCD_H; y += sim.ATS_LCD_STRIP_H) {
      const h = Math.min(sim.ATS_LCD_STRIP_H, ATS_LCD_H - y);
      renderStripRgb565(ui, tel, y, h, buf, true);
      for (let i = 0; i < ATS_LCD_W * h; i++) strips[y * ATS_LCD_W + i] = ((buf[i] >> 8) | (buf[i] << 8)) & 0xffff;
    }
    assert.deepEqual(strips, full, `view ${v} strip rendering`);
    seen.add(full.join(','));
  }
  assert.equal(seen.size, VIEW.COUNT, 'every view is visually distinct');
});

test('checkbox [✓]/[ ] pixels and header pill colours', () => {
  const ui = createSimState();
  ui.view = VIEW.ECZAS_TAB;
  ui.wifi_on = true;
  const tel = syncTelemetry();
  const f = renderFrameRgb565(ui, tel);
  const px = (x, y) => f[y * ATS_LCD_W + x];
  // Row 0 (Wi-Fi, selected, checked): box at (10, 64), green fill + white focus frame + dark tick
  assert.equal(px(10, 64), COL.TEXT);
  assert.equal(px(12, 66), COL.GREEN);
  assert.equal(px(14, 71), COL.BG, 'checkmark pixel');
  // Row 1 (DNR, unchecked, not focused): muted frame, BG inside
  assert.equal(px(10, 84), COL.MUTED);
  assert.equal(px(15, 89), COL.BG);
  // Header sync pill turns purple with Wi-Fi on
  assert.equal(px(119, 4), COL.PURPLE);
});

test('rgb565ToImageData: 5/6-bit expansion, 180° rotation and backlight dimming', () => {
  const ui = createSimState();
  const f = renderFrameRgb565(ui, createDefaultTelemetry());
  const a = rgb565ToImageData(f, null, false, 100);
  const r = rgb565ToImageData(f, null, true, 100);
  const d = rgb565ToImageData(f, null, false, 50);
  assert.equal(a.length, N_PX * 4);
  const white = new Uint16Array(N_PX).fill(0xffff);
  assert.deepEqual([...rgb565ToImageData(white).subarray(0, 4)], [255, 255, 255, 255]);
  for (const i of [0, 1234, 30000, N_PX - 1]) {
    const j = N_PX - 1 - i;
    assert.deepEqual([...r.subarray(j * 4, j * 4 + 4)], [...a.subarray(i * 4, i * 4 + 4)]);
    assert.equal(d[i * 4], Math.round(a[i * 4] * 0.5));
  }
});

/* ------------------------------- hourly xx:57 time-listen window scheduler */

const NONE_AGE = sim.ATS_SYNC_FIX_AGE_NONE;
const E = sim.SYNC_EV;
// [wifi_user_on, has_time, minute, second, mono_s, fix_seq, fix_age_s] -> [ev, active, rem_s]
const T0 = 1820;
const T1 = T0 + 3600;
const SCHED_SCRIPT = [
  'init',
  [[0, 1, 57, 0, 100, 1000, 9999], [E.NONE, 0, 0], 'Wi-Fi OFF: never fires'],
  [[1, 1, 30, 0, 200, 1000, 1800], [E.NONE, 0, 0], '14:30 Wi-Fi ON'],
  [[1, 1, 56, 59, 1819, 1000, 3419], [E.NONE, 0, 0], '14:56:59'],
  [[1, 1, 57, 0, T0, 1000, 3420], [E.ENTER, 1, 180], 'entry at 14:57:00'],
  [[1, 1, 57, 15, T0 + 15, 1000, 3435], [E.NONE, 1, 165], 'countdown 2:45'],
  [[1, 1, 59, 0, T0 + 120, 1000, 3540], [E.NONE, 1, 60], 'countdown 1:00'],
  [[1, 1, 59, 59, T0 + 179, 1000, 3599], [E.NONE, 1, 1], 'countdown 0:01'],
  [[1, 1, 0, 0, T0 + 180, 1000, 3600], [E.EXIT_TIMEOUT, 0, 0], 'timeout at 15:00:00'],
  [[1, 1, 0, 1, T0 + 181, 1000, 3601], [E.NONE, 0, 0], '15:00:01 Wi-Fi online'],
  [[1, 1, 57, 0, T1, 1000, 7020], [E.ENTER, 1, 180], 'entry at 15:57:00'],
  [[1, 1, 58, 20, T1 + 80, 8100, 0], [E.EXIT_FIX, 0, 0], 'fresh fix at 15:58:20 -> early exit'],
  [[1, 1, 58, 30, T1 + 90, 8100, 10], [E.NONE, 0, 0], 'no re-entry at 15:58:30'],
  [[1, 1, 59, 59, T1 + 179, 8100, 99], [E.NONE, 0, 0], 'no re-entry at 15:59:59'],
  [[1, 1, 57, 0, T1 + 3600, 8100, 3520], [E.ENTER, 1, 180], 'next hour 16:57:00'],
  [[0, 1, 57, 30, T1 + 3630, 8100, 3550], [E.CANCEL, 0, 0], 'manual Wi-Fi OFF cancels'],
  [[0, 1, 58, 0, T1 + 3660, 8100, 3580], [E.NONE, 0, 0], 'stays OFF'],
  'init',
  [[1, 1, 58, 10, 5000, 77, 40], [E.NONE, 0, 0], 'grace: Wi-Fi ON at 14:58:10 with 40 s old fix'],
  [[1, 1, 59, 30, 5080, 77, 120], [E.NONE, 0, 0], 'grace holds until the hour'],
  [[1, 1, 57, 0, 8330, 77, 3370], [E.ENTER, 1, 180], 'grace: next window 15:57:00'],
  'init',
  [[1, 1, 58, 10, 9000, 77, 600], [E.ENTER, 1, 110], 'Wi-Fi ON at 14:58:10 without fresh fix'],
  [[1, 1, 0, 0, 9110, 77, 710], [E.EXIT_TIMEOUT, 0, 0], 'exit at 15:00:00'],
  'init',
  [[1, 1, 59, 50, 9500, 77, 900], [E.NONE, 0, 0], '14:59:50: too short to decode a frame'],
  'init',
  [[1, 0, 0, 0, 10, 0, NONE_AGE], [E.NONE, 0, 0], 'no time: Wi-Fi ON'],
  [[1, 0, 0, 0, 3429, 0, NONE_AGE], [E.NONE, 0, 0], 'no time: 3419 s'],
  [[1, 0, 0, 0, 3430, 0, NONE_AGE], [E.ENTER, 1, 180], 'no time: 57 min fallback window'],
  [[1, 0, 0, 0, 3530, 0, NONE_AGE], [E.NONE, 1, 80], 'fallback countdown'],
  [[1, 0, 0, 0, 3610, 0, NONE_AGE], [E.EXIT_TIMEOUT, 0, 0], 'fallback 180 s budget'],
  [[1, 0, 0, 0, 7029, 0, NONE_AGE], [E.NONE, 0, 0], 'next fallback not yet'],
  [[1, 0, 0, 0, 7030, 0, NONE_AGE], [E.ENTER, 1, 180], 'next fallback after 57 min'],
  [[1, 1, 13, 7, 7060, 55, 1], [E.EXIT_FIX, 0, 0], 'first fix ends the fallback window'],
];

function runSchedJs(script) {
  let s = sim.createSyncSched();
  const out = [];
  for (const step of script) {
    if (step === 'init') {
      s = sim.createSyncSched();
      continue;
    }
    const [u, h, m, sec, mono, seq, age] = step[0];
    const ev = sim.syncSchedStep(s, {
      wifi_user_on: !!u, has_time: !!h, minute: m, second: sec, mono_s: mono, fix_seq: seq, fix_age_s: age,
    });
    out.push({ line: `sched ev=${ev} active=${s.active ? 1 : 0} rem=${s.rem_s} by_clock=${s.by_clock ? 1 : 0}`, ev, s: { ...s }, step });
  }
  return out;
}

test('xx:57 scheduler: entry, countdown, fix/timeout exit, grace, fallback, cancel', () => {
  for (const r of runSchedJs(SCHED_SCRIPT)) {
    const [ev, active, rem] = r.step[1];
    assert.deepEqual([r.ev, r.s.active ? 1 : 0, r.s.rem_s], [ev, active, rem], r.step[2]);
  }
  const hdr = readSrc('ats_mini_ui.h');
  const def = (name) => Number(hdr.match(new RegExp(`#define ${name}\\s+(\\d+)u`))[1]);
  assert.equal(sim.ATS_SYNC_WIN_START_MIN, def('ATS_SYNC_WIN_START_MIN'));
  assert.equal(sim.ATS_SYNC_WIN_DUR_S, def('ATS_SYNC_WIN_DUR_S'));
  assert.equal(sim.ATS_SYNC_UNSYNCED_RUN_S, def('ATS_SYNC_UNSYNCED_RUN_S'));
  assert.equal(sim.ATS_SYNC_FRESH_FIX_S, def('ATS_SYNC_FRESH_FIX_S'));
  assert.equal(sim.ATS_SYNC_MIN_ENTRY_S, def('ATS_SYNC_MIN_ENTRY_S'));
  assert.equal(hdr.match(/#define ATS_DEFAULT_HOSTNAME\s+"([^"]+)"/)[1], sim.ATS_DEFAULT_HOSTNAME);
  assert.equal(sim.ATS_DEFAULT_HOSTNAME, 'eczas-ats-mini-serwer');
  for (const [k, v] of Object.entries(E)) {
    assert.equal(v, Number(hdr.match(new RegExp(`ATS_SYNC_EV_${k}\\s*=\\s*(\\d+)`))[1]), `ATS_SYNC_EV_${k}`);
  }
});

test('sync window LCD texts fit 320×170 and telemetry line exposes sync_win/sync_rem', () => {
  const w = (s) => sim.fontMeasurePx(s, 1);
  assert.equal(w('NASŁUCH CZASU 225 kHz (Wi-Fi za 2:45)'), 221);
  assert.ok(12 + w('NASŁUCH CZASU 225 kHz (Wi-Fi za 3:00)') <= 306, 'Zegar Atomowy net line');
  assert.ok(10 + w('NASŁUCH CZASU (Wi-Fi za 3:00)') <= 310, 'Zakładka e-CzasPL header');
  assert.ok(169 + w('NASŁUCH CZASU') <= 312 && 169 + w('Wi-Fi za 3:00') <= 312, 'PR Jedynka tile');
  assert.ok(w('NASŁUCH') <= 66, 'header pill');
  assert.ok(185 + w('za 3:00') <= 237, 'header Wi-Fi pill');
  assert.ok(312 - w('NASŁUCH CZASU 100%') > 8 + w('Wejście ADC (IO11)'), 'antenna badge');
  assert.equal(w(`AP: ${sim.ATS_DEFAULT_HOSTNAME}  192.168.4.1`), 227);

  const ui = createSimState();
  ui.wifi_on = true;
  const tel = {
    ...syncTelemetry(), wifi_sync_window: true, wifi_sync_auto: true, wifi_sync_rem_s: 165, wifi_state: WIFI.OFF,
  };
  const line = sim.formatTelemetryLine(ui, tel);
  assert.match(line, / panel=ST7789 sync_win=1 sync_rem=165 usb_mode=monitor$/);
  ui.usb_mode = sim.USB_MODE.RADIO_UAC;
  assert.match(sim.formatTelemetryLine(ui, tel), / usb_mode=radio$/);
  ui.usb_mode = sim.USB_MODE.MONITOR;
  const f = renderFrameRgb565(ui, tel);
  assert.equal(f[3 * ATS_LCD_W + 93], COL.AMBER, 'NASŁUCH pill amber frame');
  assert.equal(f[5 * ATS_LCD_W + 95], COL.CYAN, 'NASŁUCH pill cyan body');
});

/* ------------------------------------------- C-vs-JS pixel parity proof */

const SYNC_TEL = syncTelemetry();
const SYNC_WIN = { wifi_sync_window: true, wifi_sync_auto: true, wifi_paused_adc: false, wifi_state: WIFI.OFF, wifi_ip: '', ntp_active: false };

function sc(name, { ui = {}, tel = {}, ops = [], base = SYNC_TEL } = {}) {
  return { name, ui, tel: { ...base, ...tel }, ops };
}

const SHORT = ['button', BTN.SHORT];
const LONG = ['button', BTN.LONG];
const rot = (n) => ['rotate', n];
const rots = (n, d = 1) => Array.from({ length: n }, () => rot(d));

const PARITY_SCENARIOS = [
  sc('clock_boot_default', { base: createDefaultTelemetry() }),
  sc('clock_eczas_sync', { ui: { mode: MODE.ECZAS_SSB, speaker_on: false } }),
  sc('clock_eczas_holdover_cest_usb', {
    ui: { mode: MODE.ECZAS_SSB },
    tel: { fix_ok: false, frame_sync: true, is_cest: true, month: 7, day: 14, hour: 9, minute: 5, second: 59, usb_power: true, vbat_mv: 4420, cnr_db: 7.35 },
  }),
  sc('clock_eczas_searching_second0', { ui: { mode: MODE.ECZAS_SSB }, tel: { fix_ok: false, frame_sync: false, second: 0, cnr_db: 2.25 } }),
  sc('clock_am_fallback_no_patch', {
    ui: { mode: MODE.ECZAS_SSB },
    tel: { has_time: false, fix_ok: false, frame_sync: false, patch_loaded: false, ssb_active: false, cnr_db: 0, rssi_dbuv: 44 },
  }),
  sc('clock_am_mode_no_time', { tel: { has_time: false, fix_ok: false, frame_sync: false, cnr_db: -0.04 } }),
  sc('clock_eczas_waiting_frame', { ui: { mode: MODE.ECZAS_SSB }, tel: { has_time: false, fix_ok: false, frame_sync: false, cnr_db: 0.25 } }),
  sc('clock_wifi_paused_no_time', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { has_time: false, fix_ok: false, wifi_paused_adc: true, wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.1.42', ntp_active: true, ntp_requests: 17 },
  }),
  sc('clock_wifi_connecting_holdover', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { fix_ok: false, wifi_paused_adc: true, wifi_state: WIFI.CONNECTING },
  }),
  sc('clock_wifi_ap_long_ssid', {
    tel: { wifi_state: WIFI.AP, wifi_ssid: 'Łódź-Żółć-Gęślą-Jaźń-225kHz-AP-XYZ', wifi_ip: '', vbat_mv: 3600 },
  }),
  sc('clock_lw_low_battery', { ui: { mode: MODE.LW_TUNE, lw_freq_khz: 198, volume: 7 }, tel: { vbat_mv: 3300, cnr_db: -5.5 } }),
  sc('radio_jedynka_am', { ui: { view: VIEW.RADIO }, tel: { rssi_dbuv: 52, snr_db: 26 } }),
  sc('radio_lw_dnr_usb_wifi', {
    ui: { view: VIEW.RADIO, mode: MODE.LW_TUNE, lw_freq_khz: 279, dnr_on: true, usb_audio_on: true, wifi_on: true, speaker_on: false },
    tel: { wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.1.42', rssi_dbuv: 19, snr_db: 3 },
  }),
  sc('radio_wifi_starting_weak', { ui: { view: VIEW.RADIO, wifi_on: true }, tel: { rssi_dbuv: 27, snr_db: 9 } }),
  sc('radio_ap_mode_rssi_max', { ui: { view: VIEW.RADIO }, tel: { wifi_state: WIFI.AP, wifi_ip: '', rssi_dbuv: 127, snr_db: 99 } }),
  sc('antenna_strong', { ui: { view: VIEW.ANTENNA, mode: MODE.ECZAS_SSB } }),
  sc('antenna_weak_signal', {
    ui: { view: VIEW.ANTENNA, mode: MODE.ECZAS_SSB, bfo_hz: -35 },
    tel: { cnr_db: 4.5, adc_rms_pct: 12, rssi_dbuv: 22, snr_db: 8, f_if_hz: 0, fix_ok: false },
  }),
  sc('antenna_no_io11_solder', {
    ui: { view: VIEW.ANTENNA, mode: MODE.ECZAS_SSB },
    tel: { cnr_db: -3.2, adc_rms_pct: 0, rssi_dbuv: 15, snr_db: 2, f_if_hz: 0, has_time: false, fix_ok: false, si4732_ok: false },
  }),
  sc('antenna_wifi_paused_no_patch', {
    ui: { view: VIEW.ANTENNA, wifi_on: true },
    tel: { wifi_paused_adc: true, patch_loaded: false, ssb_active: false, f_if_hz: 988.75, panel_name: 'ST7789-HG-VERY-LONG-NAME' },
  }),
  sc('antenna_lw_mode_auto_panel', { ui: { view: VIEW.ANTENNA, mode: MODE.LW_TUNE, lw_freq_khz: 153 }, tel: { panel_name: '', cnr_db: 19.95 } }),
  sc('menu_from_clock', { ops: [SHORT] }),
  sc('menu_mode_no_patch', { ui: { mode: MODE.ECZAS_SSB }, tel: { patch_loaded: false, ssb_active: false }, ops: [SHORT, rot(1)] }),
  sc('menu_mode_eczas_patch', { ui: { mode: MODE.ECZAS_SSB }, ops: [SHORT, rot(1)] }),
  sc('menu_checkbox_toggles', { ops: [SHORT, rot(1), rot(1), SHORT, rot(1), SHORT, rot(1), SHORT, rot(1), SHORT] }),
  sc('menu_editing_volume_max', { ops: [SHORT, ...rots(6), SHORT, ...rots(40)] }),
  sc('menu_editing_bfo_negative', { ops: [SHORT, ...rots(7), SHORT, ...rots(30, -1)] }),
  sc('menu_editing_lw_freq', { ops: [SHORT, ...rots(8), SHORT, ...rots(3, -1)] }),
  sc('menu_editing_backlight_min', { ops: [SHORT, ...rots(9), SHORT, ...rots(12, -1)] }),
  sc('menu_rotation_encoder_toggled', { ops: [SHORT, ...rots(10), SHORT, rot(1), SHORT] }),
  sc('menu_scrolled_back_item', { ops: [SHORT, ...rots(20)] }),
  sc('menu_footer_wifi_connected', { ui: { wifi_on: true }, tel: { wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.1.42' }, ops: [SHORT, ...rots(3)] }),
  sc('menu_footer_wifi_ap', { tel: { wifi_state: WIFI.AP, wifi_ssid: sim.ATS_DEFAULT_HOSTNAME, wifi_ip: '192.168.4.1' }, ops: [SHORT] }),
  sc('menu_back_to_antenna', { ops: [LONG, LONG, SHORT, ...rots(20), SHORT] }),
  sc('menu_long_press_back', { ops: [LONG, SHORT, rot(2), LONG] }),
  sc('eczas_tab_open', { ui: { mode: MODE.ECZAS_SSB, speaker_on: false }, ops: [SHORT, SHORT] }),
  sc('eczas_tab_all_checkboxes_on', {
    ui: { mode: MODE.ECZAS_SSB, speaker_on: false },
    tel: { wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.1.42', wifi_paused_adc: true },
    ops: [SHORT, SHORT, SHORT, rot(1), SHORT, rot(1), SHORT, rot(1), SHORT],
  }),
  sc('eczas_tab_scrolled_bottom', { tel: { has_time: false, cnr_db: 9.95, adc_rms_pct: 7 }, ops: [SHORT, SHORT, ...rots(10)] }),
  sc('eczas_tab_quick_antenna', { ops: [SHORT, SHORT, ...rots(5), SHORT] }),
  sc('eczas_tab_long_to_menu', { ops: [SHORT, SHORT, rot(2), LONG] }),
  sc('live_cycle_radio', { ops: [LONG] }),
  sc('live_cycle_antenna', { ops: [LONG, LONG, rot(-3)] }),
  sc('live_cycle_wrap_clock_volume', { ops: [LONG, LONG, LONG, ...rots(5, -1)] }),
  sc('rotate_180_flag', { ui: { rotate_180: true, backlight_pct: 30, enc_half_step: true } }),
  sc('menu_after_take_actions', { ops: [['take'], SHORT, ...rots(6), SHORT, rot(1)] }),
  // xx:57 time-listen window: Wi-Fi paused, ADC2 (IO11) live, countdown to Wi-Fi resume
  sc('clock_sync_window_listen', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { ...SYNC_WIN, hour: 14, minute: 57, second: 15, wifi_sync_rem_s: 165 },
  }),
  sc('clock_sync_window_full_3min_no_fix', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { ...SYNC_WIN, fix_ok: false, frame_sync: true, hour: 9, minute: 57, second: 0, wifi_sync_rem_s: 180, cnr_db: 6.5 },
  }),
  sc('clock_sync_window_unsynced_fallback', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { ...SYNC_WIN, has_time: false, fix_ok: false, frame_sync: false, wifi_sync_rem_s: 7, cnr_db: 1.5 },
  }),
  sc('radio_sync_window', {
    ui: { view: VIEW.RADIO, wifi_on: true },
    tel: { ...SYNC_WIN, minute: 58, second: 59, wifi_sync_rem_s: 61, rssi_dbuv: 51 },
  }),
  sc('antenna_sync_window_io11_live', {
    ui: { view: VIEW.ANTENNA, mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { ...SYNC_WIN, minute: 59, second: 30, wifi_sync_rem_s: 30, adc_rms_pct: 47 },
  }),
  sc('eczas_tab_sync_window', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true, speaker_on: false },
    tel: { ...SYNC_WIN, minute: 57, second: 15, wifi_sync_rem_s: 165 },
    ops: [SHORT, SHORT],
  }),
  sc('menu_footer_sync_window', {
    ui: { wifi_on: true },
    tel: { ...SYNC_WIN, wifi_sync_rem_s: 100 },
    ops: [SHORT, ...rots(2)],
  }),
  // Wi-Fi running: "Synchr. :57" hint (shown only when it fits without overlap)
  sc('clock_wifi_synchr57_hint', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.178.254', ntp_active: true, wifi_sync_auto: true },
  }),
  sc('clock_wifi_connecting_synchr57', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.CONNECTING, wifi_sync_auto: true },
  }),
  sc('eczas_tab_synchr57_hint', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true, speaker_on: false },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.CONNECTED, wifi_ip: '192.168.1.42', wifi_sync_auto: true },
    ops: [SHORT, SHORT],
  }),
  // SoftAP: default network name eczas-ats-mini-serwer
  sc('clock_ap_hostname_hint_hidden', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.AP, wifi_ssid: sim.ATS_DEFAULT_HOSTNAME, wifi_ip: '192.168.4.1', wifi_sync_auto: true },
  }),
  sc('eczas_tab_ap_hostname', {
    ui: { mode: MODE.ECZAS_SSB, wifi_on: true },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.AP, wifi_ssid: '', wifi_ip: '', wifi_sync_auto: true },
    ops: [SHORT, SHORT],
  }),
  // TinyUSB Plug-and-Play USB modes: Tryb USB selector, BOOT entry and reboot notices
  sc('menu_usb_mode_row', { ops: [SHORT, ...rots(4)] }),
  sc('menu_usb_mode_editing_radio', { ops: [SHORT, ...rots(4), SHORT, rot(1), rot(1)] }),
  sc('menu_usb_mode_applied_time', { ops: [SHORT, ...rots(4), SHORT, rot(1), SHORT] }),
  sc('menu_bootloader_row', { ops: [SHORT, ...rots(12)] }),
  sc('menu_bootloader_clicked', { ops: [SHORT, ...rots(12), SHORT] }),
  sc('eczas_tab_usb_mode_row', { ui: { usb_mode: 3 }, ops: [SHORT, SHORT, ...rots(2)] }),
  sc('eczas_tab_usb_mode_editing', { ops: [SHORT, SHORT, ...rots(2), SHORT, rot(-1)] }),
  sc('radio_usb_uac_mode', { ui: { view: VIEW.RADIO, usb_mode: 2 }, tel: { rssi_dbuv: 45 } }),
  sc('radio_usb_time_mode', { ui: { view: VIEW.RADIO, usb_mode: 1 } }),
  sc('overlay_usb_mode_switch', { ui: { usb_mode: 3 }, tel: { usb_reboot: sim.USB_REBOOT.MODE } }),
  sc('overlay_usb_mode_time_patch', { ui: { mode: MODE.ECZAS_SSB, usb_mode: 1, view: VIEW.ANTENNA }, tel: { usb_reboot: sim.USB_REBOOT.MODE } }),
  sc('overlay_bootloader', { ops: [SHORT, ...rots(12)], tel: { usb_reboot: sim.USB_REBOOT.BOOTLOADER } }),
  sc('radio_ap_hostname', {
    ui: { view: VIEW.RADIO, wifi_on: true },
    tel: { wifi_paused_adc: true, wifi_state: WIFI.AP, wifi_ssid: sim.ATS_DEFAULT_HOSTNAME, wifi_ip: '192.168.4.1', wifi_sync_auto: true },
  }),
];

function encodeValue(v) {
  if (typeof v === 'boolean') return v ? '1' : '0';
  if (typeof v === 'number') return Number.isInteger(v) ? String(v) : String(Math.fround(v));
  return String(v);
}

function buildScript(scenarios) {
  const lines = ['# generated by site/test_ats_sim.mjs'];
  for (const s of scenarios) {
    lines.push('reset');
    for (const [k, v] of Object.entries(s.ui)) lines.push(`ui ${k} ${encodeValue(v)}`);
    for (const k of sim.TEL_FIELDS) lines.push(`tel ${k} ${encodeValue(s.tel[k])}`.trimEnd());
    for (const [op, arg] of s.ops) lines.push(arg === undefined ? op : `${op} ${arg}`);
    lines.push(`render ${s.name}`);
  }
  return `${lines.join('\n')}\n`;
}

function runJs(s) {
  const ui = createSimState();
  Object.assign(ui, s.ui);
  const tel = { ...s.tel, cnr_db: Math.fround(s.tel.cnr_db), f_if_hz: Math.fround(s.tel.f_if_hz) };
  let acts = 0;
  for (const [op, arg] of s.ops) {
    if (op === 'rotate') acts |= uiRotate(ui, arg);
    else if (op === 'button') acts |= uiButton(ui, arg);
    else if (op === 'take') uiTakeActions(ui);
  }
  const b = (x) => (x ? 1 : 0);
  const state = `state ${s.name} mode=${ui.mode} view=${ui.view} prev_view=${ui.prev_view} ` +
    `menu_cursor=${ui.menu_cursor} menu_scroll=${ui.menu_scroll} eczas_cursor=${ui.eczas_cursor} ` +
    `eczas_scroll=${ui.eczas_scroll} menu_editing=${b(ui.menu_editing)} eczas_editing=${b(ui.eczas_editing)} ` +
    `usb_mode=${ui.usb_mode} usb_mode_sel=${ui.usb_mode_sel} lw_freq_khz=${ui.lw_freq_khz} ` +
    `bfo_hz=${ui.bfo_hz} volume=${ui.volume} speaker_on=${b(ui.speaker_on)} backlight_pct=${ui.backlight_pct} ` +
    `rotate_180=${b(ui.rotate_180)} enc_half_step=${b(ui.enc_half_step)} wifi_on=${b(ui.wifi_on)} ` +
    `dnr_on=${b(ui.dnr_on)} usb_audio_on=${b(ui.usb_audio_on)} dirty_radio=${b(ui.dirty_radio)} ` +
    `dirty_backlight=${b(ui.dirty_backlight)} dirty_rotation=${b(ui.dirty_rotation)} ` +
    `pending_actions=${ui.pending_actions >>> 0} acts=${acts >>> 0}`;
  return { frame: renderFrameRgb565(ui, tel), state };
}

function which(cmd) {
  const r = spawnSync(cmd, ['--version'], { encoding: 'utf8' });
  return r.status === 0;
}

function locateOrBuildHarness(outDir) {
  if (process.env.ATS_SIM_C_BIN) return { bin: process.env.ATS_SIM_C_BIN, how: 'ATS_SIM_C_BIN' };
  const exe = path.join(outDir, process.platform === 'win32' ? 'sim_dump_frames.exe' : 'sim_dump_frames');
  const sources = [
    path.join(ROOT, 'ESP32', 'firmware', 'test', 'sim_dump_frames.c'),
    ...['usb_mode_proto.c', 'si4732_proto.c', 'ats_mini_font.c', 'ats_mini_ui.c', 'ats_mini_render.c'].map((f) => path.join(SRC, f)),
  ];
  const candidates = [];
  if (process.env.ATS_SIM_CC) candidates.push(process.env.ATS_SIM_CC.split(' '));
  candidates.push(['cc'], ['gcc'], ['clang']);
  for (const cc of candidates) {
    if (!which(cc[0])) continue;
    const args = [...cc.slice(1), '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', SRC, ...sources, '-lm', '-o', exe];
    const r = spawnSync(cc[0], args, { encoding: 'utf8' });
    if (r.status === 0) return { bin: exe, how: cc.join(' ') };
    throw new Error(`C harness compile failed with ${cc.join(' ')}:\n${r.stdout}${r.stderr}`);
  }
  return null;
}

function writePpm(file, frame) {
  const rgb = rgb565ToImageData(frame);
  const out = Buffer.alloc(N_PX * 3);
  for (let i = 0; i < N_PX; i++) {
    out[i * 3] = rgb[i * 4];
    out[i * 3 + 1] = rgb[i * 4 + 1];
    out[i * 3 + 2] = rgb[i * 4 + 2];
  }
  fs.writeFileSync(file, Buffer.concat([Buffer.from(`P6\n${ATS_LCD_W} ${ATS_LCD_H}\n255\n`), out]));
}

test('C-vs-JS pixel parity: real firmware renderer == ats_sim.js on every pixel', (t) => {
  const outDir = path.join(ROOT, 'ESP32', 'build', 'sim_parity');
  fs.mkdirSync(outDir, { recursive: true });
  const harness = locateOrBuildHarness(outDir);
  if (!harness) {
    if (process.env.ATS_SIM_REQUIRE_PARITY) assert.fail('No C compiler / ATS_SIM_C_BIN available but ATS_SIM_REQUIRE_PARITY is set');
    t.skip('no C compiler on PATH (set ATS_SIM_C_BIN or ATS_SIM_CC to enable)');
    return;
  }
  const views = new Set(PARITY_SCENARIOS.map((s) => runJs(s).state.match(/ view=(\d)/)[1]));
  assert.equal(views.size, VIEW.COUNT, 'scenarios cover all 5 screens');

  const framesFile = path.join(outDir, 'frames_c.bin');
  const script = buildScript(PARITY_SCENARIOS);
  fs.writeFileSync(path.join(outDir, 'scenarios.txt'), script);
  const r = spawnSync(harness.bin, [framesFile], { input: script, encoding: 'utf8', maxBuffer: 1 << 26 });
  assert.equal(r.status, 0, `harness failed (${r.status}): ${r.stderr}`);
  const cStates = r.stdout.trim().split('\n').map((l) => l.trim()).filter((l) => l.startsWith('state '));
  const raw = fs.readFileSync(framesFile);
  assert.equal(raw.length, PARITY_SCENARIOS.length * N_PX * 2, 'frame count');

  let totalPx = 0;
  let totalMismatch = 0;
  const report = [];
  PARITY_SCENARIOS.forEach((s, idx) => {
    const { frame, state } = runJs(s);
    assert.equal(state, cStates[idx], `UI state machine parity for ${s.name}`);
    const cFrame = new Uint16Array(N_PX);
    for (let i = 0; i < N_PX; i++) cFrame[i] = raw.readUInt16LE((idx * N_PX + i) * 2);
    let mismatch = 0;
    let first = null;
    for (let i = 0; i < N_PX; i++) {
      if (cFrame[i] !== frame[i]) {
        mismatch++;
        if (!first) first = `x=${i % ATS_LCD_W} y=${Math.floor(i / ATS_LCD_W)} C=0x${cFrame[i].toString(16)} JS=0x${frame[i].toString(16)}`;
      }
    }
    if (mismatch) {
      writePpm(path.join(outDir, `${s.name}_c.ppm`), cFrame);
      writePpm(path.join(outDir, `${s.name}_js.ppm`), frame);
    }
    totalPx += N_PX;
    totalMismatch += mismatch;
    report.push(`${s.name.padEnd(34)} ${N_PX - mismatch}/${N_PX} px match${first ? `  first diff: ${first}` : ''}`);
  });
  const summary = `C-vs-JS pixel parity (${harness.how}): ${PARITY_SCENARIOS.length} frames, ` +
    `${totalPx - totalMismatch}/${totalPx} px identical, ${totalMismatch} mismatched`;
  console.log(`${report.join('\n')}\n${summary}`);
  t.diagnostic(summary);
  assert.equal(totalMismatch, 0, summary);
});

test('C-vs-JS scheduler parity: ats_sync_sched_step() == syncSchedStep() on every step', (t) => {
  const outDir = path.join(ROOT, 'ESP32', 'build', 'sim_parity');
  fs.mkdirSync(outDir, { recursive: true });
  const harness = locateOrBuildHarness(outDir);
  if (!harness) {
    if (process.env.ATS_SIM_REQUIRE_PARITY) assert.fail('No C compiler / ATS_SIM_C_BIN available but ATS_SIM_REQUIRE_PARITY is set');
    t.skip('no C compiler on PATH');
    return;
  }
  // Extra wrap-around / edge sequence on top of the documented script
  const script = [
    ...SCHED_SCRIPT,
    'init',
    [[1, 1, 57, 0, 0xfffffff0, 9, 5000]],
    [[1, 1, 58, 0, 0x2c, 9, 5060]],
    [[1, 1, 0, 0, 0xa4, 9, 5180]],
    [[1, 1, 57, 59, 0x100000, 9, 7000]],
    [[1, 1, 99, 99, 0x100001, 9, 7001]],
    [[1, 0, 0, 0, 0x100002, 10, 0]],
  ];
  const lines = ['# scheduler parity'];
  for (const step of script) {
    lines.push(step === 'init' ? 'sched_init' : `sched ${step[0].join(' ')}`);
  }
  const r = spawnSync(harness.bin, [path.join(outDir, 'sched_unused.bin')], {
    input: `${lines.join('\n')}\n`, encoding: 'utf8',
  });
  assert.equal(r.status, 0, `harness failed (${r.status}): ${r.stderr}`);
  const cLines = r.stdout.trim().split('\n').map((l) => l.trim()).filter((l) => l.startsWith('sched '));
  const jsLines = runSchedJs(script).map((x) => x.line);
  assert.equal(cLines.length, jsLines.length);
  assert.deepEqual(jsLines, cLines);
  t.diagnostic(`C-vs-JS scheduler parity (${harness.how}): ${jsLines.length}/${cLines.length} steps identical`);
});
