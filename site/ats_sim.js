/*
 * ATS-Mini V4 (ESP32-S3 + SI4732) — pixel-exact JavaScript port of the
 * e-CzasPL 225 kHz firmware LCD UI (320×170 RGB565) and rotary encoder logic.
 *
 * Ground truth (1:1 ports, verified pixel-by-pixel against the real C code in CI):
 *   ESP32/firmware/src/ats_mini_font.{h,c}   — 5×10 UTF-8 bitmap font (Polish diacritics)
 *   ESP32/firmware/src/ats_mini_ui.{h,c}     — encoder + UI state machine, labels, helpers
 *   ESP32/firmware/src/ats_mini_render.c     — RGB565 strip renderer (all 5 screens)
 *   ESP32/firmware/src/usb_mode_proto.{h,c}  — 4 TinyUSB Plug-and-Play USB modes (PID table)
 *
 * Pure ES module: no DOM access, importable from Node (tests) and the browser.
 * UI state / telemetry objects use the exact C struct field names.
 */

/* ===================== Constants (ats_mini_ui.h / si4732_proto.h) ===================== */

export const ATS_LCD_W = 320;
export const ATS_LCD_H = 170;
export const ATS_LCD_STRIP_H = 17;
export const ATS_ENC_LONG_PRESS_MS = 650;
export const ATS_ENC_DEBOUNCE_MS = 25;
export const ATS_BFO_UI_MIN_HZ = -200;
export const ATS_BFO_UI_MAX_HZ = 200;
export const ATS_BFO_ANT_MIN_HZ = -100;
export const ATS_BFO_ANT_MAX_HZ = 100;
export const ATS_BFO_UI_STEP_HZ = 5;
export const ATS_MENU_VISIBLE_ROWS = 5;
export const ATS_ECZAS_VISIBLE_ROWS = 4;

export const SI4732_ECZAS_AM_KHZ = 225;
export const SI4732_ECZAS_SSB_KHZ = 224;
export const SI4732_ECZAS_BFO_DEFAULT = -11;
export const SI4732_ECZAS_FIXED_VOL = 58;
export const SI4732_VOL_MAX = 63;

export const MODE = Object.freeze({ ECZAS_SSB: 0, JEDYNKA_AM: 1, LW_TUNE: 2, COUNT: 3 });
export const VIEW = Object.freeze({ CLOCK: 0, RADIO: 1, ANTENNA: 2, MENU: 3, ECZAS_TAB: 4, LIVE_COUNT: 3, COUNT: 5 });
export const MENU = Object.freeze({
  ECZAS_TAB: 0, MODE: 1, WIFI: 2, DNR: 3, USB_MODE: 4, SPEAKER: 5, VOLUME: 6,
  BFO: 7, LW_FREQ: 8, BACKLIGHT: 9, ROTATION: 10, ENCODER: 11, BOOTLOADER: 12, BACK: 13, COUNT: 14,
});
export const ECZAS = Object.freeze({
  HTTP_WIFI: 0, DNR: 1, USB_MODE: 2, SPEAKER: 3, OPEN_CLOCK: 4, OPEN_ANTENNA: 5, BACK: 6, COUNT: 7,
});
export const WIFI = Object.freeze({ OFF: 0, AP: 1, CONNECTING: 2, CONNECTED: 3 });
export const BTN = Object.freeze({ NONE: 0, SHORT: 1, LONG: 2 });
export const ACT = Object.freeze({
  NONE: 0,
  RADIO_APPLY: 1 << 0,
  BACKLIGHT_APPLY: 1 << 1,
  WIFI_TOGGLE: 1 << 2,
  DNR_TOGGLE: 1 << 3,
  USB_MODE_APPLY: 1 << 4,
  MODE_CHANGED: 1 << 5,
  SPEAKER_TOGGLE: 1 << 6,
  ROTATION_APPLY: 1 << 7,
  ENCODER_APPLY: 1 << 8,
  BOOTLOADER: 1 << 9,
});
export const USB_REBOOT = Object.freeze({ NONE: 0, MODE: 1, BOOTLOADER: 2 });

/* ===================== TinyUSB Plug-and-Play USB modes (usb_mode_proto.c) ===================== */

export const USB_MODE = Object.freeze({ MONITOR: 0, TIME_NMEA: 1, RADIO_UAC: 2, RADIO_TIME: 3, COUNT: 4 });
export const ECZAS_USB_VID = 0x303a;
export const USB_MODES = Object.freeze([
  Object.freeze({ mode: 0, token: 'monitor', cmd: 'MONITOR', label_pl: 'Monitor', product: 'e-CzasPL 225kHz Monitor', profile: 'CDC-ACM', pid: 0x4001, has_cdc: true, has_uac: false, cdc_is_nmea: false }),
  Object.freeze({ mode: 1, token: 'time', cmd: 'TIME', label_pl: 'Czas (NMEA)', product: 'e-CzasPL 225kHz Czas NMEA', profile: 'CDC-ACM-NMEA', pid: 0x4002, has_cdc: true, has_uac: false, cdc_is_nmea: true }),
  Object.freeze({ mode: 2, token: 'radio', cmd: 'RADIO', label_pl: 'Radio (Audio)', product: 'e-CzasPL 225kHz Radio', profile: 'UAC1', pid: 0x4003, has_cdc: false, has_uac: true, cdc_is_nmea: false }),
  Object.freeze({ mode: 3, token: 'radio_time', cmd: 'RADIO_TIME', label_pl: 'Radio+Czas', product: 'e-CzasPL 225kHz Radio+Czas', profile: 'UAC1+CDC-IAD', pid: 0x4004, has_cdc: true, has_uac: true, cdc_is_nmea: true }),
]);

export const usbModeSanitize = (m) => (Number.isInteger(m) && m >= 0 && m < USB_MODE.COUNT ? m : USB_MODE.MONITOR);
export const usbModeInfo = (m) => USB_MODES[usbModeSanitize(m)];
export const usbModeLabelPl = (m) => usbModeInfo(m).label_pl;
export const usbModeToken = (m) => usbModeInfo(m).token;
export function usbModeNext(m, delta) {
  const n = USB_MODE.COUNT;
  return (((usbModeSanitize(m) + delta) % n) + n) % n;
}

/* ===================== Font (ats_mini_font.c, byte-for-byte) ===================== */

export const ATS_FONT_W = 5;
export const ATS_FONT_H = 10;
export const ATS_FONT_ADV = 6;

const FONT_ASCII = [
  [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00], // 0x20 ' '
  [0x00, 0x00, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04, 0x00], // 0x21 '!'
  [0x00, 0x00, 0x0A, 0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00], // 0x22 '"'
  [0x00, 0x00, 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A, 0x00], // 0x23 '#'
  [0x00, 0x00, 0x04, 0x0F, 0x14, 0x0E, 0x05, 0x1E, 0x04, 0x00], // 0x24 '$'
  [0x00, 0x00, 0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03, 0x00], // 0x25 '%'
  [0x00, 0x00, 0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D, 0x00], // 0x26 '&'
  [0x00, 0x00, 0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00], // 0x27 '''
  [0x00, 0x00, 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02, 0x00], // 0x28 '('
  [0x00, 0x00, 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08, 0x00], // 0x29 ')'
  [0x00, 0x00, 0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00, 0x00], // 0x2A '*'
  [0x00, 0x00, 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00, 0x00], // 0x2B '+'
  [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x04, 0x08], // 0x2C ','
  [0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00, 0x00], // 0x2D '-'
  [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x00], // 0x2E '.'
  [0x00, 0x00, 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10, 0x00], // 0x2F '/'
  [0x00, 0x00, 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E, 0x00], // 0x30 '0'
  [0x00, 0x00, 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00], // 0x31 '1'
  [0x00, 0x00, 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F, 0x00], // 0x32 '2'
  [0x00, 0x00, 0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E, 0x00], // 0x33 '3'
  [0x00, 0x00, 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02, 0x00], // 0x34 '4'
  [0x00, 0x00, 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E, 0x00], // 0x35 '5'
  [0x00, 0x00, 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E, 0x00], // 0x36 '6'
  [0x00, 0x00, 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08, 0x00], // 0x37 '7'
  [0x00, 0x00, 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E, 0x00], // 0x38 '8'
  [0x00, 0x00, 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C, 0x00], // 0x39 '9'
  [0x00, 0x00, 0x00, 0x06, 0x06, 0x00, 0x06, 0x06, 0x00, 0x00], // 0x3A ':'
  [0x00, 0x00, 0x00, 0x06, 0x06, 0x00, 0x06, 0x04, 0x08, 0x00], // 0x3B ';'
  [0x00, 0x00, 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02, 0x00], // 0x3C '<'
  [0x00, 0x00, 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00, 0x00], // 0x3D '='
  [0x00, 0x00, 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08, 0x00], // 0x3E '>'
  [0x00, 0x00, 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04, 0x00], // 0x3F '?'
  [0x00, 0x00, 0x0E, 0x11, 0x17, 0x15, 0x17, 0x10, 0x0E, 0x00], // 0x40 '@'
  [0x00, 0x00, 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00], // 0x41 'A'
  [0x00, 0x00, 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E, 0x00], // 0x42 'B'
  [0x00, 0x00, 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E, 0x00], // 0x43 'C'
  [0x00, 0x00, 0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C, 0x00], // 0x44 'D'
  [0x00, 0x00, 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F, 0x00], // 0x45 'E'
  [0x00, 0x00, 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10, 0x00], // 0x46 'F'
  [0x00, 0x00, 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F, 0x00], // 0x47 'G'
  [0x00, 0x00, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11, 0x00], // 0x48 'H'
  [0x00, 0x00, 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00], // 0x49 'I'
  [0x00, 0x00, 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C, 0x00], // 0x4A 'J'
  [0x00, 0x00, 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11, 0x00], // 0x4B 'K'
  [0x00, 0x00, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F, 0x00], // 0x4C 'L'
  [0x00, 0x00, 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11, 0x00], // 0x4D 'M'
  [0x00, 0x00, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11, 0x00], // 0x4E 'N'
  [0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00], // 0x4F 'O'
  [0x00, 0x00, 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10, 0x00], // 0x50 'P'
  [0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D, 0x00], // 0x51 'Q'
  [0x00, 0x00, 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11, 0x00], // 0x52 'R'
  [0x00, 0x00, 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E, 0x00], // 0x53 'S'
  [0x00, 0x00, 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00], // 0x54 'T'
  [0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00], // 0x55 'U'
  [0x00, 0x00, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00], // 0x56 'V'
  [0x00, 0x00, 0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11, 0x00], // 0x57 'W'
  [0x00, 0x00, 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11, 0x00], // 0x58 'X'
  [0x00, 0x00, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04, 0x00], // 0x59 'Y'
  [0x00, 0x00, 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F, 0x00], // 0x5A 'Z'
  [0x00, 0x00, 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E, 0x00], // 0x5B '['
  [0x00, 0x00, 0x10, 0x10, 0x08, 0x04, 0x02, 0x01, 0x01, 0x00], // 0x5C '\'
  [0x00, 0x00, 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E, 0x00], // 0x5D ']'
  [0x00, 0x00, 0x04, 0x0A, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00], // 0x5E '^'
  [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x00], // 0x5F '_'
  [0x00, 0x00, 0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00], // 0x60 '`'
  [0x00, 0x00, 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F, 0x00], // 0x61 'a'
  [0x00, 0x00, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x1E, 0x00], // 0x62 'b'
  [0x00, 0x00, 0x00, 0x00, 0x0E, 0x11, 0x10, 0x11, 0x0E, 0x00], // 0x63 'c'
  [0x00, 0x00, 0x01, 0x01, 0x0F, 0x11, 0x11, 0x11, 0x0F, 0x00], // 0x64 'd'
  [0x00, 0x00, 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E, 0x00], // 0x65 'e'
  [0x00, 0x00, 0x06, 0x08, 0x1C, 0x08, 0x08, 0x08, 0x08, 0x00], // 0x66 'f'
  [0x00, 0x00, 0x00, 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x0E], // 0x67 'g'
  [0x00, 0x00, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x00], // 0x68 'h'
  [0x00, 0x00, 0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E, 0x00], // 0x69 'i'
  [0x00, 0x00, 0x02, 0x00, 0x06, 0x02, 0x02, 0x02, 0x12, 0x0C], // 0x6A 'j'
  [0x00, 0x00, 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12, 0x00], // 0x6B 'k'
  [0x00, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E, 0x00], // 0x6C 'l'
  [0x00, 0x00, 0x00, 0x00, 0x1A, 0x15, 0x15, 0x15, 0x11, 0x00], // 0x6D 'm'
  [0x00, 0x00, 0x00, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x00], // 0x6E 'n'
  [0x00, 0x00, 0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E, 0x00], // 0x6F 'o'
  [0x00, 0x00, 0x00, 0x00, 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10], // 0x70 'p'
  [0x00, 0x00, 0x00, 0x00, 0x0F, 0x11, 0x11, 0x0F, 0x01, 0x01], // 0x71 'q'
  [0x00, 0x00, 0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10, 0x00], // 0x72 'r'
  [0x00, 0x00, 0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E, 0x00], // 0x73 's'
  [0x00, 0x00, 0x04, 0x04, 0x0E, 0x04, 0x04, 0x05, 0x02, 0x00], // 0x74 't'
  [0x00, 0x00, 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D, 0x00], // 0x75 'u'
  [0x00, 0x00, 0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04, 0x00], // 0x76 'v'
  [0x00, 0x00, 0x00, 0x00, 0x11, 0x15, 0x15, 0x15, 0x0A, 0x00], // 0x77 'w'
  [0x00, 0x00, 0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00], // 0x78 'x'
  [0x00, 0x00, 0x00, 0x00, 0x11, 0x11, 0x11, 0x0F, 0x01, 0x0E], // 0x79 'y'
  [0x00, 0x00, 0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F, 0x00], // 0x7A 'z'
  [0x00, 0x00, 0x02, 0x04, 0x04, 0x08, 0x04, 0x04, 0x02, 0x00], // 0x7B '{'
  [0x00, 0x00, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x00], // 0x7C '|'
  [0x00, 0x00, 0x08, 0x04, 0x04, 0x02, 0x04, 0x04, 0x08, 0x00], // 0x7D '}'
  [0x00, 0x00, 0x00, 0x00, 0x08, 0x15, 0x02, 0x00, 0x00, 0x00], // 0x7E '~'
];
const FONT_EXT = [
  [0x0104, [0x00, 0x00, 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x12, 0x03]], // Ą U+0104
  [0x0105, [0x00, 0x00, 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F, 0x03]], // ą U+0105
  [0x0106, [0x02, 0x04, 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E, 0x00]], // Ć U+0106
  [0x0107, [0x00, 0x02, 0x04, 0x00, 0x0E, 0x11, 0x10, 0x11, 0x0E, 0x00]], // ć U+0107
  [0x0118, [0x00, 0x00, 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F, 0x03]], // Ę U+0118
  [0x0119, [0x00, 0x00, 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0E, 0x03]], // ę U+0119
  [0x0141, [0x00, 0x00, 0x08, 0x08, 0x0A, 0x1C, 0x08, 0x08, 0x0F, 0x00]], // Ł U+0141
  [0x0142, [0x00, 0x00, 0x04, 0x04, 0x06, 0x0C, 0x04, 0x04, 0x06, 0x00]], // ł U+0142
  [0x0143, [0x02, 0x04, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11, 0x00]], // Ń U+0143
  [0x0144, [0x00, 0x02, 0x04, 0x00, 0x1E, 0x11, 0x11, 0x11, 0x11, 0x00]], // ń U+0144
  [0x00D3, [0x02, 0x04, 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E, 0x00]], // Ó U+00D3
  [0x00F3, [0x00, 0x02, 0x04, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E, 0x00]], // ó U+00F3
  [0x015A, [0x02, 0x04, 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E, 0x00]], // Ś U+015A
  [0x015B, [0x00, 0x02, 0x04, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E, 0x00]], // ś U+015B
  [0x0179, [0x02, 0x04, 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F, 0x00]], // Ź U+0179
  [0x017A, [0x00, 0x02, 0x04, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F, 0x00]], // ź U+017A
  [0x017B, [0x04, 0x00, 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F, 0x00]], // Ż U+017B
  [0x017C, [0x00, 0x00, 0x04, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F, 0x00]], // ż U+017C
  [0x00B0, [0x00, 0x00, 0x0E, 0x0A, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x00]], // ° U+00B0
  [0x00B1, [0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00, 0x1F, 0x00, 0x00]], // ± U+00B1
  [0x00B5, [0x00, 0x00, 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x1E, 0x10]], // µ U+00B5
  [0x2192, [0x00, 0x00, 0x00, 0x04, 0x02, 0x1F, 0x02, 0x04, 0x00, 0x00]], // → U+2192
  [0x2190, [0x00, 0x00, 0x00, 0x04, 0x08, 0x1F, 0x08, 0x04, 0x00, 0x00]], // ← U+2190
  [0x2022, [0x00, 0x00, 0x00, 0x00, 0x0E, 0x0E, 0x0E, 0x00, 0x00, 0x00]], // • U+2022
];

export { FONT_ASCII, FONT_EXT };

const FONT_EXT_MAP = new Map(FONT_EXT.map(([cp, rows]) => [cp, rows]));

const utf8Encoder = new TextEncoder();

/** UTF-8 encode a JS string (or pass through a byte array). */
export function toUtf8(s) {
  if (s instanceof Uint8Array) return s;
  return utf8Encoder.encode(String(s));
}

/**
 * Port of ats_utf8_next(): decode one codepoint from bytes at pos.
 * Returns [codepoint, nextPos]; codepoint 0 at NUL / end of data.
 */
export function utf8Next(bytes, pos) {
  const at = (i) => (i < bytes.length ? bytes[i] : 0);
  const c0 = at(pos);
  if (c0 === 0) return [0, pos];
  if (c0 < 0x80) return [c0, pos + 1];
  const s1 = at(pos + 1);
  if ((c0 & 0xe0) === 0xc0 && (s1 & 0xc0) === 0x80) {
    const cp = ((c0 & 0x1f) << 6) | (s1 & 0x3f);
    return [cp >= 0x80 ? cp : 0x3f, pos + 2];
  }
  if ((c0 & 0xf0) === 0xe0 && (s1 & 0xc0) === 0x80 && (at(pos + 2) & 0xc0) === 0x80) {
    const cp = ((c0 & 0x0f) << 12) | ((s1 & 0x3f) << 6) | (at(pos + 2) & 0x3f);
    return [cp >= 0x800 ? cp : 0x3f, pos + 3];
  }
  if ((c0 & 0xf8) === 0xf0 && (s1 & 0xc0) === 0x80 &&
      (at(pos + 2) & 0xc0) === 0x80 && (at(pos + 3) & 0xc0) === 0x80) {
    const cp = ((c0 & 0x07) << 18) | ((s1 & 0x3f) << 12) | ((at(pos + 2) & 0x3f) << 6) | (at(pos + 3) & 0x3f);
    return [cp >= 0x10000 && cp <= 0x10ffff ? cp : 0x3f, pos + 4];
  }
  return [0x3f, pos + 1];
}

/** Decode all codepoints exactly like repeated ats_utf8_next() calls. */
export function utf8Codepoints(s) {
  const bytes = toUtf8(s);
  const out = [];
  let pos = 0;
  for (;;) {
    const [cp, next] = utf8Next(bytes, pos);
    if (cp === 0) break;
    out.push(cp);
    pos = next;
  }
  return out;
}

/** Port of ats_font_lookup(): returns the 10-row glyph bitmap. */
export function fontLookup(codepoint) {
  if (codepoint >= 0x20 && codepoint <= 0x7e) return FONT_ASCII[codepoint - 0x20];
  if (codepoint === 0x03bc) {
    codepoint = 0x00b5;
  } else if (codepoint === 0x2013 || codepoint === 0x2014 || codepoint === 0x2212) {
    return FONT_ASCII[0x2d - 0x20];
  }
  return FONT_EXT_MAP.get(codepoint) || FONT_ASCII[0x3f - 0x20];
}

/** Port of ats_font_measure_px(). */
export function fontMeasurePx(utf8, scale) {
  if (utf8 == null || scale <= 0) return 0;
  const count = utf8Codepoints(utf8).length;
  if (count === 0) return 0;
  return count * ATS_FONT_ADV * scale - scale;
}

/* ===================== C printf subset (glibc-exact %d %u %s %f) ===================== */

const f64 = new DataView(new ArrayBuffer(8));

/** Exact decimal rounding of a finite non-negative double (round-half-even on exact ties, like glibc). */
function fixedAbs(x, prec) {
  f64.setFloat64(0, x);
  const hi = f64.getUint32(0);
  const lo = f64.getUint32(4);
  const expBits = (hi >>> 20) & 0x7ff;
  let mant = (BigInt(hi & 0xfffff) << 32n) | BigInt(lo);
  let e;
  if (expBits === 0) {
    e = -1074;
  } else {
    mant |= 1n << 52n;
    e = expBits - 1075;
  }
  let num = mant * 10n ** BigInt(prec);
  let den = 1n;
  if (e >= 0) num <<= BigInt(e);
  else den <<= BigInt(-e);
  let q = num / den;
  const twice = (num % den) * 2n;
  if (twice > den || (twice === den && (q & 1n) === 1n)) q += 1n;
  let s = q.toString();
  if (prec > 0) {
    s = s.padStart(prec + 1, '0');
    s = `${s.slice(0, -prec)}.${s.slice(-prec)}`;
  }
  return s;
}

function concatBytes(parts) {
  let len = 0;
  for (const p of parts) len += p.length;
  const out = new Uint8Array(len);
  let o = 0;
  for (const p of parts) {
    out.set(p, o);
    o += p.length;
  }
  return out;
}

/**
 * Minimal C snprintf(): supports flags [-+ 0], width, .precision and %d %u %s %f %%.
 * Returns the UTF-8 bytes truncated to cap-1 bytes (exactly like a char[cap] buffer).
 */
export function snprintf(cap, fmt, ...args) {
  const parts = [];
  let ai = 0;
  const re = /%([-+ 0]*)(\d*)(?:\.(\d+))?([dusfxX%])/g;
  let last = 0;
  let m;
  while ((m = re.exec(fmt)) !== null) {
    if (m.index > last) parts.push(toUtf8(fmt.slice(last, m.index)));
    last = re.lastIndex;
    const [, flags, widthStr, precStr, conv] = m;
    if (conv === '%') {
      parts.push(toUtf8('%'));
      continue;
    }
    const arg = args[ai++];
    const width = widthStr ? parseInt(widthStr, 10) : 0;
    const left = flags.includes('-');
    const plus = flags.includes('+');
    const space = flags.includes(' ');
    const zero = flags.includes('0') && !left;
    let body;
    if (conv === 's') {
      body = toUtf8(arg);
      if (body.length < width) {
        const pad = new Uint8Array(width - body.length).fill(0x20);
        body = left ? concatBytes([body, pad]) : concatBytes([pad, body]);
      }
      parts.push(body);
      continue;
    }
    let sign = '';
    let digits;
    if (conv === 'd') {
      const v = arg | 0;
      if (v < 0) sign = '-';
      else if (plus) sign = '+';
      else if (space) sign = ' ';
      digits = Math.abs(v).toString();
    } else if (conv === 'u') {
      digits = (arg >>> 0).toString();
    } else if (conv === 'x' || conv === 'X') {
      digits = (arg >>> 0).toString(16);
      if (conv === 'X') digits = digits.toUpperCase();
    } else {
      const x = Number(arg);
      const prec = precStr !== undefined ? parseInt(precStr, 10) : 6;
      const neg = x < 0 || Object.is(x, -0);
      if (neg) sign = '-';
      else if (plus) sign = '+';
      else if (space) sign = ' ';
      if (Number.isNaN(x)) digits = 'nan';
      else if (!Number.isFinite(x)) digits = 'inf';
      else digits = fixedAbs(Math.abs(x), prec);
    }
    let s;
    const padLen = width - sign.length - digits.length;
    if (padLen > 0) {
      if (left) s = sign + digits + ' '.repeat(padLen);
      else if (zero && /^[0-9]/.test(digits)) s = sign + '0'.repeat(padLen) + digits;
      else s = ' '.repeat(padLen) + sign + digits;
    } else {
      s = sign + digits;
    }
    parts.push(toUtf8(s));
  }
  if (last < fmt.length) parts.push(toUtf8(fmt.slice(last)));
  const all = concatBytes(parts);
  return cap > 0 && all.length > cap - 1 ? all.subarray(0, cap - 1) : all;
}

/** Copy a telemetry string into a C char[cap] field (truncate to cap-1 bytes, stop at NUL). */
function cStr(s, cap) {
  const b = toUtf8(s == null ? '' : s);
  let n = Math.min(b.length, cap - 1);
  const z = b.indexOf(0);
  if (z >= 0 && z < n) n = z;
  return b.subarray(0, n);
}

const u8 = (v) => (Number(v) >>> 0) & 0xff;
const u16 = (v) => (Number(v) >>> 0) & 0xffff;
const i16 = (v) => ((Number(v) | 0) << 16) >> 16;
const i8 = (v) => ((Number(v) | 0) << 24) >> 24;
const f32 = Math.fround;

/* ===================== Rotary encoder (ats_mini_ui.c) ===================== */

const QUAD_LUT = [0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0];

/** Port of ats_encoder_init(). */
export function createEncoder(aHigh = true, bHigh = true, btnPressed = false) {
  return {
    prev_ab: (aHigh ? 2 : 0) | (bHigh ? 1 : 0),
    accum: 0,
    half_step: false,
    btn_raw_prev: !!btnPressed,
    btn_stable: !!btnPressed,
    btn_debounce_ms: 0,
    btn_press_start_ms: 0,
    long_fired: false,
  };
}

/** Port of ats_encoder_update_quad(): returns -1, 0 or +1 detent step. */
export function encoderUpdateQuad(enc, aHigh, bHigh) {
  const cur = (aHigh ? 2 : 0) | (bHigh ? 1 : 0);
  const idx = ((enc.prev_ab << 2) | cur) & 0x0f;
  enc.prev_ab = cur;
  const step = QUAD_LUT[idx];
  const thresh = enc.half_step ? 2 : 4;
  if (step === 0) {
    if (cur === 3) enc.accum = 0;
    return 0;
  }
  enc.accum = i8(enc.accum + step);
  if (enc.accum >= thresh) {
    enc.accum = 0;
    return 1;
  }
  if (enc.accum <= -thresh) {
    enc.accum = 0;
    return -1;
  }
  if (cur === 3) enc.accum = 0;
  return 0;
}

/** Port of ats_encoder_update_btn(): debounced short (<650 ms) / long (>=650 ms) press. */
export function encoderUpdateBtn(enc, btnPressed, nowMs) {
  const now = nowMs >>> 0;
  if (!!btnPressed !== enc.btn_raw_prev) {
    enc.btn_raw_prev = !!btnPressed;
    enc.btn_debounce_ms = now;
  }
  if (((now - enc.btn_debounce_ms) >>> 0) >= ATS_ENC_DEBOUNCE_MS) {
    if (!!btnPressed !== enc.btn_stable) {
      enc.btn_stable = !!btnPressed;
      if (btnPressed) {
        enc.btn_press_start_ms = now;
        enc.long_fired = false;
      } else if (!enc.long_fired) {
        return BTN.SHORT;
      }
    }
  }
  if (enc.btn_stable && !enc.long_fired && ((now - enc.btn_press_start_ms) >>> 0) >= ATS_ENC_LONG_PRESS_MS) {
    enc.long_fired = true;
    return BTN.LONG;
  }
  return BTN.NONE;
}

/** Classify a press duration exactly like the firmware threshold (650 ms). */
export function classifyPress(durationMs) {
  return durationMs >= ATS_ENC_LONG_PRESS_MS ? BTN.LONG : BTN.SHORT;
}

/* ===================== UI state machine (ats_mini_ui.c) ===================== */

export const UI_FIELDS = Object.freeze([
  'mode', 'view', 'prev_view', 'menu_cursor', 'menu_scroll', 'eczas_cursor', 'eczas_scroll',
  'menu_editing', 'eczas_editing', 'usb_mode', 'usb_mode_sel', 'lw_freq_khz', 'bfo_hz', 'volume',
  'speaker_on', 'backlight_pct', 'rotate_180',
  'enc_half_step', 'wifi_on', 'dnr_on', 'usb_audio_on', 'dirty_radio', 'dirty_backlight',
  'dirty_rotation', 'pending_actions',
]);

/** Port of ats_ui_init(): firmware boot defaults. */
export function createSimState() {
  return {
    mode: MODE.JEDYNKA_AM,
    view: VIEW.CLOCK,
    prev_view: VIEW.CLOCK,
    menu_cursor: 0,
    menu_scroll: 0,
    eczas_cursor: 0,
    eczas_scroll: 0,
    menu_editing: false,
    eczas_editing: false,
    usb_mode: USB_MODE.MONITOR,
    usb_mode_sel: USB_MODE.MONITOR,
    lw_freq_khz: SI4732_ECZAS_AM_KHZ,
    bfo_hz: SI4732_ECZAS_BFO_DEFAULT,
    volume: 45,
    speaker_on: true,
    backlight_pct: 80,
    rotate_180: false,
    enc_half_step: false,
    wifi_on: false,
    dnr_on: false,
    usb_audio_on: false,
    dirty_radio: true,
    dirty_backlight: true,
    dirty_rotation: true,
    pending_actions: ACT.RADIO_APPLY | ACT.BACKLIGHT_APPLY | ACT.ROTATION_APPLY,
  };
}

function clampScroll(cursor, scroll, visible, total) {
  if (cursor < scroll) {
    scroll = cursor;
  } else if (cursor >= scroll + visible) {
    scroll = u8(cursor - visible + 1);
  }
  const maxSc = total > visible ? total - visible : 0;
  if (scroll > maxSc) scroll = maxSc;
  return scroll;
}

function adjustVolume(ui, delta) {
  let v = ui.volume + delta * 2;
  if (v < 0) v = 0;
  if (v > SI4732_VOL_MAX) v = SI4732_VOL_MAX;
  ui.volume = v;
  ui.dirty_radio = true;
  return ACT.RADIO_APPLY;
}

function adjustBfo(ui, delta, minHz, maxHz) {
  let b = ui.bfo_hz + delta * ATS_BFO_UI_STEP_HZ;
  if (b < minHz) b = minHz;
  if (b > maxHz) b = maxHz;
  ui.bfo_hz = i16(b);
  ui.dirty_radio = true;
  return ACT.RADIO_APPLY;
}

function adjustLwFreq(ui, delta) {
  let f = ui.lw_freq_khz + delta;
  if (f < 153) f = 153;
  if (f > 279) f = 279;
  ui.lw_freq_khz = f;
  ui.dirty_radio = true;
  return ACT.RADIO_APPLY;
}

function adjustBacklight(ui, delta) {
  let bl = ui.backlight_pct + delta * 10;
  if (bl < 10) bl = 10;
  if (bl > 100) bl = 100;
  ui.backlight_pct = bl;
  ui.dirty_backlight = true;
  return ACT.BACKLIGHT_APPLY;
}

/** Port of ats_ui_on_rotate(): returns the newly emitted ACT bitmask. */
export function uiRotate(ui, delta) {
  delta = i8(delta);
  let act = ACT.NONE;
  if (!ui || delta === 0) return act;

  if (ui.view === VIEW.ECZAS_TAB && ui.eczas_editing) {
    ui.usb_mode_sel = usbModeNext(ui.usb_mode_sel, delta > 0 ? 1 : -1);
  } else if (ui.view === VIEW.ECZAS_TAB) {
    let next = ui.eczas_cursor + (delta > 0 ? 1 : -1);
    if (next < 0) next = 0;
    if (next >= ECZAS.COUNT) next = ECZAS.COUNT - 1;
    ui.eczas_cursor = next;
    ui.eczas_scroll = clampScroll(ui.eczas_cursor, ui.eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ECZAS.COUNT);
  } else if (ui.view === VIEW.MENU) {
    if (!ui.menu_editing) {
      let next = ui.menu_cursor + (delta > 0 ? 1 : -1);
      if (next < 0) next = 0;
      if (next >= MENU.COUNT) next = MENU.COUNT - 1;
      ui.menu_cursor = next;
      ui.menu_scroll = clampScroll(ui.menu_cursor, ui.menu_scroll, ATS_MENU_VISIBLE_ROWS, MENU.COUNT);
    } else {
      switch (ui.menu_cursor) {
        case MENU.VOLUME: act = adjustVolume(ui, delta); break;
        case MENU.BFO: act = adjustBfo(ui, delta, ATS_BFO_UI_MIN_HZ, ATS_BFO_UI_MAX_HZ); break;
        case MENU.LW_FREQ: act = adjustLwFreq(ui, delta); break;
        case MENU.BACKLIGHT: act = adjustBacklight(ui, delta); break;
        case MENU.USB_MODE: ui.usb_mode_sel = usbModeNext(ui.usb_mode_sel, delta > 0 ? 1 : -1); break;
        default: break;
      }
    }
  } else if (ui.view === VIEW.ANTENNA) {
    act = ui.mode === MODE.LW_TUNE
      ? adjustLwFreq(ui, delta)
      : adjustBfo(ui, delta, ATS_BFO_ANT_MIN_HZ, ATS_BFO_ANT_MAX_HZ);
  } else {
    act = adjustVolume(ui, delta);
  }
  ui.pending_actions = (ui.pending_actions | act) >>> 0;
  return act;
}

/** Port of usb_mode_click(): 1st click starts the Tryb USB selection, 2nd applies it. */
function usbModeClick(ui, editKey) {
  if (!ui[editKey]) {
    ui[editKey] = true;
    ui.usb_mode_sel = usbModeSanitize(ui.usb_mode);
    return ACT.NONE;
  }
  ui[editKey] = false;
  ui.usb_mode_sel = usbModeSanitize(ui.usb_mode_sel);
  if (ui.usb_mode_sel === ui.usb_mode) return ACT.NONE;
  ui.usb_mode = ui.usb_mode_sel;
  return ACT.USB_MODE_APPLY;
}

function handleEczasTabClick(ui) {
  switch (ui.eczas_cursor) {
    case ECZAS.HTTP_WIFI:
      ui.wifi_on = !ui.wifi_on;
      return ACT.WIFI_TOGGLE;
    case ECZAS.DNR:
      ui.dnr_on = !ui.dnr_on;
      return ACT.DNR_TOGGLE;
    case ECZAS.USB_MODE:
      return usbModeClick(ui, 'eczas_editing');
    case ECZAS.SPEAKER:
      ui.speaker_on = !ui.speaker_on;
      ui.dirty_radio = true;
      return ACT.RADIO_APPLY | ACT.SPEAKER_TOGGLE;
    case ECZAS.OPEN_CLOCK:
      ui.view = VIEW.CLOCK;
      ui.prev_view = VIEW.CLOCK;
      return ACT.NONE;
    case ECZAS.OPEN_ANTENNA:
      ui.view = VIEW.ANTENNA;
      ui.prev_view = VIEW.ANTENNA;
      return ACT.NONE;
    default:
      ui.view = VIEW.MENU;
      return ACT.NONE;
  }
}

function handleMenuClick(ui) {
  switch (ui.menu_cursor) {
    case MENU.ECZAS_TAB:
      ui.view = VIEW.ECZAS_TAB;
      ui.eczas_scroll = clampScroll(ui.eczas_cursor, ui.eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ECZAS.COUNT);
      return ACT.NONE;
    case MENU.MODE:
      ui.mode = (ui.mode + 1) % MODE.COUNT;
      if (ui.mode === MODE.ECZAS_SSB) ui.speaker_on = false;
      ui.dirty_radio = true;
      return ACT.RADIO_APPLY | ACT.MODE_CHANGED;
    case MENU.WIFI:
      ui.wifi_on = !ui.wifi_on;
      return ACT.WIFI_TOGGLE;
    case MENU.DNR:
      ui.dnr_on = !ui.dnr_on;
      return ACT.DNR_TOGGLE;
    case MENU.USB_MODE:
      return usbModeClick(ui, 'menu_editing');
    case MENU.SPEAKER:
      ui.speaker_on = !ui.speaker_on;
      ui.dirty_radio = true;
      return ACT.RADIO_APPLY | ACT.SPEAKER_TOGGLE;
    case MENU.VOLUME:
    case MENU.BFO:
    case MENU.LW_FREQ:
    case MENU.BACKLIGHT:
      ui.menu_editing = !ui.menu_editing;
      return ACT.NONE;
    case MENU.ROTATION:
      ui.rotate_180 = !ui.rotate_180;
      ui.dirty_rotation = true;
      return ACT.ROTATION_APPLY;
    case MENU.ENCODER:
      ui.enc_half_step = !ui.enc_half_step;
      return ACT.ENCODER_APPLY;
    case MENU.BOOTLOADER:
      return ACT.BOOTLOADER;
    default:
      ui.menu_editing = false;
      ui.view = ui.prev_view < VIEW.LIVE_COUNT ? ui.prev_view : VIEW.CLOCK;
      return ACT.NONE;
  }
}

/** Port of ats_ui_on_button(): returns the newly emitted ACT bitmask. */
export function uiButton(ui, ev) {
  let act = ACT.NONE;
  if (!ui || ev === BTN.NONE || ev == null) return act;

  if (ui.view === VIEW.ECZAS_TAB) {
    if (ev === BTN.LONG) {
      ui.eczas_editing = false;
      ui.view = VIEW.MENU;
      return act;
    }
    act = handleEczasTabClick(ui);
    ui.pending_actions = (ui.pending_actions | act) >>> 0;
    return act;
  }

  if (ui.view === VIEW.MENU) {
    if (ev === BTN.LONG) {
      ui.menu_editing = false;
      ui.view = ui.prev_view < VIEW.LIVE_COUNT ? ui.prev_view : VIEW.CLOCK;
      return act;
    }
    act = handleMenuClick(ui);
    ui.pending_actions = (ui.pending_actions | act) >>> 0;
    return act;
  }

  if (ev === BTN.SHORT) {
    ui.prev_view = ui.view;
    ui.view = VIEW.MENU;
    ui.menu_editing = false;
    ui.menu_scroll = clampScroll(ui.menu_cursor, ui.menu_scroll, ATS_MENU_VISIBLE_ROWS, MENU.COUNT);
  } else if (ev === BTN.LONG) {
    ui.view = (ui.view + 1) % VIEW.LIVE_COUNT;
    ui.prev_view = ui.view;
  }
  return act;
}

/** Rotate (delta != 0) then press (btn != NONE); returns combined newly emitted ACT bitmask. */
export function uiStep(ui, delta = 0, btn = BTN.NONE) {
  let act = 0;
  if (delta) act |= uiRotate(ui, delta);
  if (btn) act |= uiButton(ui, btn);
  return act >>> 0;
}

/** Port of ats_ui_take_actions(). */
export function uiTakeActions(ui) {
  const acts = ui.pending_actions >>> 0;
  ui.pending_actions = ACT.NONE;
  return acts;
}

/** Human-readable Polish names of ACT bits (for logs). */
export function describeActions(acts) {
  const names = {
    RADIO_APPLY: 'SI4732: zastosuj radio',
    BACKLIGHT_APPLY: 'PWM podświetlenia',
    WIFI_TOGGLE: 'Wi-Fi przełącz',
    DNR_TOGGLE: 'DNR przełącz',
    USB_MODE_APPLY: 'Tryb USB: zapis NVS + restart (nowy PID)',
    MODE_CHANGED: 'Zmiana trybu',
    SPEAKER_TOGGLE: 'Głośnik AMP_EN',
    ROTATION_APPLY: 'MADCTL obrót',
    ENCODER_APPLY: 'Tryb enkodera',
    BOOTLOADER: 'ROM USB bootloader (BOOT)',
  };
  return Object.entries(names).filter(([k]) => (acts & ACT[k]) !== 0).map(([, v]) => v);
}

/* ===================== Helpers & labels (ats_mini_ui.c) ===================== */

const PL_WEEKDAYS = ['Niedziela', 'Poniedziałek', 'Wtorek', 'Środa', 'Czwartek', 'Piątek', 'Sobota'];

export const PL_MENU_LABELS = Object.freeze([
  'Zakładka e-CzasPL', 'Tryb pracy', 'Serwer HTTP + Wi-Fi', 'Filtr szumów USB', 'Tryb USB',
  'Głośnik wewnętrzny', 'Głośność', 'Strojenie BFO', 'Częstotliwość LW', 'Jasność ekranu',
  'Obrót ekranu', 'Enkoder', 'Tryb wgrywania (BOOT)', 'Powrót',
]);

export const PL_ECZAS_TAB_LABELS = Object.freeze([
  'Serwer HTTP + Wi-Fi', 'Odszumianie (USB/PCM)', 'Tryb USB', 'Głośnik wewnętrzny',
  'Widok Zegara Atomowego', 'Strojenie Anteny 225 kHz', 'Powrót do Menu',
]);

export function effectiveFreqKhz(ui) {
  if (!ui) return SI4732_ECZAS_AM_KHZ;
  if (ui.mode === MODE.ECZAS_SSB) return SI4732_ECZAS_SSB_KHZ;
  if (ui.mode === MODE.JEDYNKA_AM) return SI4732_ECZAS_AM_KHZ;
  return ui.lw_freq_khz;
}

/** e-CzasPL mode without an active SSB patch falls back to 225 kHz AM (never 224 kHz AM). */
export function tunedFreqKhz(ui, ssbActive) {
  if (ui && ui.mode === MODE.ECZAS_SSB && !ssbActive) return SI4732_ECZAS_AM_KHZ;
  return effectiveFreqKhz(ui);
}

export function modeName(mode) {
  return ['eczas', 'am', 'lw'][mode] || 'am';
}

export function modeLabelPl(mode) {
  return ['e-CzasPL 225', 'Jedynka AM', 'Fale Długie'][mode] || 'Jedynka AM';
}

export function viewName(view) {
  return ['clock', 'radio', 'antenna', 'menu', 'eczas'][view] || 'clock';
}

export function menuItemLabelPl(item) {
  return item >= 0 && item < MENU.COUNT ? PL_MENU_LABELS[item] : '';
}

export function eczasTabLabelPl(item) {
  return item >= 0 && item < ECZAS.COUNT ? PL_ECZAS_TAB_LABELS[item] : '';
}

/** Port of ats_weekday_from_ymd() (Sakamoto, 0 = Niedziela). */
export function weekdayFromYmd(year, month, day) {
  const t = [0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4];
  if (month < 1 || month > 12 || day < 1 || day > 31) return 0;
  let y = year;
  if (month < 3) y -= 1;
  let w = (y + Math.trunc(y / 4) - Math.trunc(y / 100) + Math.trunc(y / 400) + t[month - 1] + day) % 7;
  if (w < 0) w += 7;
  return w;
}

export function polishWeekday(year, month, day) {
  return PL_WEEKDAYS[weekdayFromYmd(year, month, day)];
}

const BAT_MV = [3200, 3550, 3720, 3860, 4020, 4180];
const BAT_PCT = [0, 15, 40, 65, 85, 100];

/** Port of ats_battery_mv_to_pct() (3.20 V -> 0%, 4.18 V -> 100%). */
export function batteryMvToPct(vbatMv) {
  vbatMv = u16(vbatMv);
  if (vbatMv <= BAT_MV[0]) return 0;
  if (vbatMv >= BAT_MV[5]) return 100;
  for (let i = 0; i < 5; ++i) {
    if (vbatMv <= BAT_MV[i + 1]) {
      const spanMv = BAT_MV[i + 1] - BAT_MV[i];
      const spanPct = BAT_PCT[i + 1] - BAT_PCT[i];
      return BAT_PCT[i] + Math.floor(((vbatMv - BAT_MV[i]) * spanPct) / spanMv);
    }
  }
  return 100;
}

/** Inverse of the battery curve: smallest mV that the firmware reports as >= pct. */
export function batteryPctToMv(pct) {
  pct = Math.max(0, Math.min(100, Math.round(pct)));
  if (pct <= 0) return BAT_MV[0];
  for (let mv = BAT_MV[0]; mv <= BAT_MV[5]; ++mv) {
    if (batteryMvToPct(mv) >= pct) return mv;
  }
  return BAT_MV[5];
}

function isCestEu(year, month, day, utcHour) {
  if (month < 3 || month > 10) return false;
  if (month > 3 && month < 10) return true;
  const t = [0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4];
  let y = year;
  if (month < 3) y -= 1;
  const w31 = (y + Math.trunc(y / 4) - Math.trunc(y / 100) + Math.trunc(y / 400) + t[month - 1] + 31) % 7;
  const lastSun = 31 - w31;
  if (month === 3) return day > lastSun || (day === lastSun && utcHour >= 1);
  return day < lastSun || (day === lastSun && utcHour < 1);
}

function unixToYmdhms(sec) {
  const days = Math.floor(sec / 86400);
  const rem = sec - days * 86400;
  const hour = Math.floor(rem / 3600);
  const minute = Math.floor((rem % 3600) / 60);
  const second = rem % 60;
  const z = days + 719468;
  const era = Math.floor((z >= 0 ? z : z - 146096) / 146097);
  const doe = z - era * 146097;
  const yoe = Math.floor((doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365);
  let y = yoe + era * 400;
  const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100));
  const mp = Math.floor((5 * doy + 2) / 153);
  const d = doy - Math.floor((153 * mp + 2) / 5) + 1;
  const mo = mp < 10 ? mp + 3 : mp - 9;
  if (mo <= 2) y += 1;
  return { year: y, month: mo, day: d, hour, minute, second };
}

/**
 * Port of ats_mini_update_time() clock conversion: POSIX seconds (UTC) ->
 * Polish local time (CET/CEST, EU last-Sunday rules at 01:00 UTC).
 */
export function polishLocalTime(posixSec) {
  const sec = Math.floor(posixSec);
  const u = unixToYmdhms(sec);
  const cest = isCestEu(u.year, u.month, u.day, u.hour);
  const l = unixToYmdhms(sec + (cest ? 7200 : 3600));
  return { ...l, is_cest: cest };
}

/* ===================== Telemetry ===================== */

export const TEL_FIELDS = Object.freeze([
  'has_time', 'year', 'month', 'day', 'hour', 'minute', 'second', 'is_cest', 'fix_ok', 'frame_sync',
  'cnr_db', 'f_if_hz', 'rssi_dbuv', 'snr_db', 'adc_rms_pct', 'vbat_mv', 'usb_power', 'si4732_ok',
  'patch_loaded', 'ssb_active', 'wifi_paused_adc', 'wifi_state', 'wifi_ip', 'wifi_ssid', 'ntp_active',
  'ntp_requests', 'panel_name', 'wifi_sync_window', 'wifi_sync_rem_s', 'wifi_sync_auto', 'usb_reboot',
]);

/** Default DHCP hostname + SoftAP SSID of the ATS-Mini V4 (ATS_DEFAULT_HOSTNAME). */
export const ATS_DEFAULT_HOSTNAME = 'eczas-ats-mini-serwer';

/** Realistic ATS-Mini V4 power-on telemetry (Jedynka AM, no decoded time yet). */
export function createDefaultTelemetry() {
  return {
    has_time: false,
    year: 2026,
    month: 12,
    day: 1,
    hour: 12,
    minute: 0,
    second: 0,
    is_cest: false,
    fix_ok: false,
    frame_sync: false,
    cnr_db: f32(0),
    f_if_hz: f32(0),
    rssi_dbuv: 42,
    snr_db: 18,
    adc_rms_pct: 0,
    vbat_mv: 3950,
    usb_power: false,
    si4732_ok: true,
    patch_loaded: false,
    ssb_active: false,
    wifi_paused_adc: false,
    wifi_state: WIFI.OFF,
    wifi_ip: '',
    wifi_ssid: ATS_DEFAULT_HOSTNAME,
    ntp_active: false,
    ntp_requests: 0,
    panel_name: 'ST7789',
    wifi_sync_window: false,
    wifi_sync_rem_s: 0,
    wifi_sync_auto: false,
    usb_reboot: USB_REBOOT.NONE,
  };
}

/** Port of ats_format_telemetry_line() (USB-Serial Web Monitor line). */
export function formatTelemetryLine(ui, tel) {
  const bytes = snprintf(
    256,
    'ATS mode=%s freq=%u bfo=%d rssi=%u snr=%u vol=%u spk=%d bl=%u rot=%u ' +
      'vbat=%u pct=%u usb=%d adc=%u si4732=%d patch=%d wifi_pause=%d ' +
      'wifi=%d dnr=%d aud=%d view=%s panel=%s sync_win=%d sync_rem=%u usb_mode=%s',
    modeName(ui.mode), tunedFreqKhz(ui, !!tel.ssb_active), ui.bfo_hz, u8(tel.rssi_dbuv), u8(tel.snr_db),
    ui.volume, ui.speaker_on ? 1 : 0, ui.backlight_pct, ui.rotate_180 ? 180 : 0, u16(tel.vbat_mv),
    batteryMvToPct(tel.vbat_mv), tel.usb_power ? 1 : 0, u8(tel.adc_rms_pct), tel.si4732_ok ? 1 : 0,
    tel.patch_loaded ? 1 : 0, tel.wifi_paused_adc ? 1 : 0, ui.wifi_on ? 1 : 0, ui.dnr_on ? 1 : 0,
    ui.usb_audio_on ? 1 : 0, viewName(ui.view), cStr(tel.panel_name, 16).length ? cStr(tel.panel_name, 16) : 'NONE',
    tel.wifi_sync_window ? 1 : 0, u16(tel.wifi_sync_rem_s), usbModeToken(ui.usb_mode),
  );
  return new TextDecoder().decode(bytes);
}

/* ===================== Hourly xx:57 time-listen window (ats_sync_sched_*) ===================== */

export const ATS_SYNC_WIN_START_MIN = 57;
export const ATS_SYNC_WIN_DUR_S = 180;
export const ATS_SYNC_UNSYNCED_RUN_S = 3420;
export const ATS_SYNC_FRESH_FIX_S = 180;
export const ATS_SYNC_MIN_ENTRY_S = 15;
export const ATS_SYNC_FIX_AGE_NONE = 0xffffffff;
export const SYNC_EV = Object.freeze({ NONE: 0, ENTER: 1, EXIT_FIX: 2, EXIT_TIMEOUT: 3, CANCEL: 4 });

const u32 = (v) => Number(v) >>> 0;

/** Port of ats_sync_sched_init(). */
export function createSyncSched() {
  return {
    active: false, by_clock: false, prev_user_on: false, budget_s: 0, rem_s: 0,
    start_mono_s: 0, run_since_mono_s: 0, seq_at_start: 0, slot_end_mono_s: 0, slot_done_until_s: 0,
  };
}

const syncMonoBefore = (a, b) => ((u32(a) - u32(b)) | 0) < 0;

function syncSecsToHour(inp) {
  const m = Math.min(u8(inp.minute), 59);
  const s = Math.min(u8(inp.second), 59);
  return (60 - m) * 60 - s;
}

function syncLeave(s, monoS, ev) {
  s.slot_done_until_s = s.by_clock ? s.slot_end_mono_s : u32(monoS);
  s.active = false;
  s.rem_s = 0;
  s.run_since_mono_s = u32(monoS);
  return ev;
}

/** Port of ats_sync_sched_abort(): explicit WIFI ON/SET ends a running window. */
export function syncSchedAbort(s, monoS) {
  if (s.active) syncLeave(s, monoS, SYNC_EV.NONE);
  s.run_since_mono_s = u32(monoS);
}

/**
 * Port of ats_sync_sched_step(). inp = { wifi_user_on, has_time, minute, second,
 * mono_s, fix_seq, fix_age_s }. Returns a SYNC_EV value.
 */
export function syncSchedStep(s, inp) {
  const mono = u32(inp.mono_s);
  const fixSeq = u32(inp.fix_seq);
  if (!inp.wifi_user_on) {
    const wasActive = s.active;
    s.active = false;
    s.rem_s = 0;
    s.prev_user_on = false;
    return wasActive ? SYNC_EV.CANCEL : SYNC_EV.NONE;
  }
  const minute = u8(inp.minute);
  const inSlot = !!inp.has_time && minute >= ATS_SYNC_WIN_START_MIN && minute <= 59;
  if (!s.prev_user_on) {
    s.prev_user_on = true;
    s.run_since_mono_s = mono;
    s.slot_done_until_s = inSlot && u32(inp.fix_age_s) < ATS_SYNC_FRESH_FIX_S
      ? u32(mono + syncSecsToHour(inp)) : mono;
  }
  if (s.active) {
    if (fixSeq !== 0 && fixSeq !== s.seq_at_start) return syncLeave(s, mono, SYNC_EV.EXIT_FIX);
    const elapsed = u32(mono - s.start_mono_s);
    let rem = elapsed >= s.budget_s ? 0 : s.budget_s - elapsed;
    if (s.by_clock && inp.has_time) {
      const toHour = inSlot ? syncSecsToHour(inp) : 0;
      if (toHour < rem) rem = toHour;
    }
    s.rem_s = rem & 0xffff;
    if (rem === 0) return syncLeave(s, mono, SYNC_EV.EXIT_TIMEOUT);
    return SYNC_EV.NONE;
  }
  let budget;
  if (inSlot && !syncMonoBefore(mono, s.slot_done_until_s)) {
    const toHour = syncSecsToHour(inp);
    if (toHour < ATS_SYNC_MIN_ENTRY_S) {
      s.slot_done_until_s = u32(mono + toHour);
      return SYNC_EV.NONE;
    }
    budget = Math.min(toHour, ATS_SYNC_WIN_DUR_S);
    s.by_clock = true;
    s.slot_end_mono_s = u32(mono + toHour);
  } else if (!inp.has_time && u32(mono - s.run_since_mono_s) >= ATS_SYNC_UNSYNCED_RUN_S) {
    budget = ATS_SYNC_WIN_DUR_S;
    s.by_clock = false;
    s.slot_end_mono_s = u32(mono + budget);
  } else {
    return SYNC_EV.NONE;
  }
  s.active = true;
  s.budget_s = budget;
  s.rem_s = budget;
  s.start_mono_s = mono;
  s.seq_at_start = fixSeq;
  return SYNC_EV.ENTER;
}

/* ===================== RGB565 renderer (ats_mini_render.c) ===================== */

export const rgb565 = (r, g, b) => (((r & 0xf8) << 8) | ((g & 0xfc) << 3) | ((b & 0xf8) >> 3)) & 0xffff;

export const COL = Object.freeze({
  BG: rgb565(9, 15, 29),
  HDR: rgb565(16, 30, 56),
  CARD: rgb565(19, 34, 62),
  CARD_HI: rgb565(26, 48, 86),
  BORDER: rgb565(48, 78, 122),
  TEXT: rgb565(244, 248, 255),
  MUTED: rgb565(152, 168, 192),
  CYAN: rgb565(56, 189, 248),
  GREEN: rgb565(34, 197, 94),
  AMBER: rgb565(251, 191, 36),
  RED: rgb565(239, 68, 68),
  PURPLE: rgb565(168, 85, 247),
  OFF_PILL: rgb565(51, 65, 85),
  DARK_BAR: rgb565(30, 43, 66),
});

function fillRect(ctx, x, y, w, h, col) {
  const x1 = x < 0 ? 0 : x;
  const x2 = x + w > ATS_LCD_W ? ATS_LCD_W : x + w;
  const y1 = y < ctx.y0 ? ctx.y0 : y;
  const y2 = y + h > ctx.y0 + ctx.h ? ctx.y0 + ctx.h : y + h;
  if (x1 >= x2 || y1 >= y2) return;
  const px = ctx.swap ? ((col >> 8) | (col << 8)) & 0xffff : col;
  const buf = ctx.buf;
  for (let ry = y1; ry < y2; ++ry) {
    const base = (ry - ctx.y0) * ATS_LCD_W;
    buf.fill(px, base + x1, base + x2);
  }
}

function drawRectFrame(ctx, x, y, w, h, col) {
  fillRect(ctx, x, y, w, 1, col);
  fillRect(ctx, x, y + h - 1, w, 1, col);
  fillRect(ctx, x, y, 1, h, col);
  fillRect(ctx, x + w - 1, y, 1, h, col);
}

function drawBar(ctx, x, y, w, h, pct, fillCol) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  fillRect(ctx, x, y, w, h, COL.DARK_BAR);
  const fw = Math.trunc((w * pct) / 100);
  if (fw > 0) fillRect(ctx, x, y, fw, h, fillCol);
}

function drawCheckbox(ctx, x, y, checked, focused) {
  if (checked) {
    fillRect(ctx, x, y, 12, 12, COL.GREEN);
    drawRectFrame(ctx, x, y, 12, 12, focused ? COL.TEXT : COL.GREEN);
    fillRect(ctx, x + 2, y + 6, 2, 2, COL.BG);
    fillRect(ctx, x + 3, y + 7, 2, 2, COL.BG);
    fillRect(ctx, x + 4, y + 8, 2, 2, COL.BG);
    fillRect(ctx, x + 5, y + 7, 2, 2, COL.BG);
    fillRect(ctx, x + 6, y + 6, 2, 2, COL.BG);
    fillRect(ctx, x + 7, y + 5, 2, 2, COL.BG);
    fillRect(ctx, x + 8, y + 4, 2, 2, COL.BG);
    fillRect(ctx, x + 9, y + 3, 2, 2, COL.BG);
  } else {
    fillRect(ctx, x, y, 12, 12, COL.BG);
    drawRectFrame(ctx, x, y, 12, 12, focused ? COL.CYAN : COL.MUTED);
  }
}

function drawGlyph(ctx, x, y, cp, scale, col) {
  const gh = ATS_FONT_H * scale;
  if (y + gh <= ctx.y0 || y >= ctx.y0 + ctx.h) return;
  const g = fontLookup(cp);
  for (let gy = 0; gy < ATS_FONT_H; ++gy) {
    const row = g[gy];
    if (row === 0) continue;
    const py = y + gy * scale;
    if (py + scale <= ctx.y0 || py >= ctx.y0 + ctx.h) continue;
    for (let gx = 0; gx < ATS_FONT_W; ++gx) {
      if ((row & (1 << (ATS_FONT_W - 1 - gx))) !== 0) {
        fillRect(ctx, x + gx * scale, py, scale, scale, col);
      }
    }
  }
}

function drawText(ctx, x, y, utf8, scale, col) {
  if (utf8 == null || scale <= 0) return;
  const bytes = toUtf8(utf8);
  const adv = ATS_FONT_ADV * scale;
  let pos = 0;
  for (;;) {
    const [cp, next] = utf8Next(bytes, pos);
    if (cp === 0) break;
    pos = next;
    drawGlyph(ctx, x, y, cp, scale, col);
    x += adv;
    if (x >= ATS_LCD_W) break;
  }
}

function drawTextCentered(ctx, cx, y, utf8, scale, col) {
  const w = fontMeasurePx(utf8, scale);
  drawText(ctx, cx - Math.trunc(w / 2), y, utf8, scale, col);
}

function drawTextRight(ctx, rightX, y, utf8, scale, col) {
  const w = fontMeasurePx(utf8, scale);
  drawText(ctx, rightX - w, y, utf8, scale, col);
}

const CNR_K = f32(100 / 35);

function cnrToPct(cnrDb) {
  let pct = Math.trunc(f32(f32(f32(cnrDb) + 5) * CNR_K));
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return pct;
}

function rssiToPct(rssi) {
  let pct = Math.trunc((u8(rssi) * 100) / 80);
  if (pct > 100) pct = 100;
  return pct;
}

function drawBatteryWidget(ctx, tel) {
  const pct = batteryMvToPct(tel.vbat_mv);
  const col = tel.usb_power ? COL.CYAN : pct >= 35 ? COL.GREEN : pct >= 15 ? COL.AMBER : COL.RED;
  drawRectFrame(ctx, 244, 6, 24, 12, col);
  fillRect(ctx, 268, 9, 2, 6, col);
  const fw = tel.usb_power ? 20 : Math.trunc((pct * 20) / 100);
  if (fw > 0) fillRect(ctx, 246, 8, fw, 8, col);
  const batBuf = tel.usb_power ? snprintf(12, 'USB') : snprintf(12, '%u%%', pct);
  drawText(ctx, 274, 7, batBuf, 1, col);
}

function drawSyncPill(ctx, x, ui, tel) {
  let stTxt;
  let stBg;
  let stFg = COL.BG;
  if (tel.wifi_sync_window) {
    fillRect(ctx, x, 3, 68, 18, COL.CYAN);
    drawRectFrame(ctx, x, 3, 68, 18, COL.AMBER);
    drawRectFrame(ctx, x + 1, 4, 66, 16, COL.AMBER);
    drawTextCentered(ctx, x + 34, 7, 'NASŁUCH', 1, COL.BG);
    return;
  }
  if (tel.wifi_paused_adc || ui.wifi_on) {
    stTxt = 'Wi-Fi WŁ';
    stBg = COL.PURPLE;
    stFg = COL.TEXT;
  } else if (tel.fix_ok) {
    stTxt = 'SYNCHR.';
    stBg = COL.GREEN;
  } else if (tel.frame_sync) {
    stTxt = 'ODBIÓR';
    stBg = COL.CYAN;
  } else {
    stTxt = 'SZUKAM';
    stBg = COL.AMBER;
  }
  fillRect(ctx, x, 3, 68, 18, stBg);
  drawTextCentered(ctx, x + 34, 7, stTxt, 1, stFg);
}

const syncMin = (tel) => Math.trunc(u16(tel.wifi_sync_rem_s) / 60);
const syncSec = (tel) => u16(tel.wifi_sync_rem_s) % 60;

function formatWifiSummary(cap, ui, tel) {
  const ip = cStr(tel.wifi_ip, 20);
  const ssid = cStr(tel.wifi_ssid, 33);
  if (tel.wifi_sync_window) {
    return snprintf(cap, 'NASŁUCH CZASU 225 kHz (Wi-Fi za %u:%02u)', syncMin(tel), syncSec(tel));
  }
  if (tel.wifi_state === WIFI.CONNECTED && ip.length) {
    return snprintf(cap, 'HTTP/NTP: %s', ip);
  }
  if (tel.wifi_state === WIFI.AP) {
    return snprintf(cap, 'AP: %s  %s', ssid.length ? ssid : ATS_DEFAULT_HOSTNAME, ip.length ? ip : '192.168.4.1');
  }
  if (tel.wifi_state === WIFI.CONNECTING || ui.wifi_on) {
    return snprintf(cap, 'Wi-Fi: Łączenie / start serwera...');
  }
  return snprintf(cap, 'Serwer HTTP/Wi-Fi: WYŁ (Menu → włącz)');
}

function netColor(ui, tel) {
  if (tel.wifi_sync_window) return COL.CYAN;
  return tel.wifi_state === WIFI.CONNECTED ? COL.GREEN
    : tel.wifi_state === WIFI.AP ? COL.PURPLE
      : ui.wifi_on ? COL.AMBER : COL.MUTED;
}

/** Port of draw_net_line(): status line + right-aligned "Synchr. :57" hint when it fits. */
function drawNetLine(ctx, x, y, rightX, ui, tel) {
  const line = formatWifiSummary(64, ui, tel);
  drawText(ctx, x, y, line, 1, netColor(ui, tel));
  if (tel.wifi_sync_auto && !tel.wifi_sync_window && tel.has_time) {
    const hint = 'Synchr. :57';
    const lw = fontMeasurePx(line, 1);
    const hw = fontMeasurePx(hint, 1);
    if (x + lw + 12 <= rightX - hw) drawTextRight(ctx, rightX, y, hint, 1, COL.CYAN);
  }
}

function renderHeader(ctx, ui, tel) {
  fillRect(ctx, 0, 0, ATS_LCD_W, 24, COL.HDR);
  fillRect(ctx, 0, 24, ATS_LCD_W, 1, COL.BORDER);

  if (ui.view === VIEW.MENU) {
    drawText(ctx, 8, 2, 'MENU PROJEKTU', 2, COL.CYAN);
    const idx = snprintf(16, '%u/%u', u8(ui.menu_cursor + 1), MENU.COUNT);
    drawTextRight(ctx, 236, 7, idx, 1, COL.MUTED);
    drawBatteryWidget(ctx, tel);
    return;
  }
  if (ui.view === VIEW.ECZAS_TAB) {
    drawText(ctx, 8, 2, 'e-CzasPL', 2, COL.CYAN);
    drawSyncPill(ctx, 118, ui, tel);
    drawBatteryWidget(ctx, tel);
    return;
  }

  const modeCol = ui.mode === MODE.ECZAS_SSB ? COL.CYAN : COL.AMBER;
  fillRect(ctx, 4, 3, 84, 18, COL.CARD);
  drawRectFrame(ctx, 4, 3, 84, 18, modeCol);
  drawTextCentered(ctx, 46, 7, modeLabelPl(ui.mode), 1, modeCol);

  drawSyncPill(ctx, 93, ui, tel);

  const syncWin = !!tel.wifi_sync_window;
  const wifiAct = syncWin || ui.wifi_on || tel.wifi_state !== WIFI.OFF;
  const wfCol = syncWin ? COL.CYAN : tel.wifi_state === WIFI.CONNECTED ? COL.GREEN
    : tel.wifi_state === WIFI.AP ? COL.PURPLE : wifiAct ? COL.AMBER : COL.MUTED;
  fillRect(ctx, 166, 3, 72, 18, COL.CARD);
  drawRectFrame(ctx, 166, 3, 72, 18, wifiAct ? wfCol : COL.BORDER);
  fillRect(ctx, 171, 14, 2, 4, wfCol);
  fillRect(ctx, 175, 11, 2, 7, wifiAct ? wfCol : COL.OFF_PILL);
  fillRect(ctx, 179, 8, 2, 10,
    tel.wifi_state === WIFI.CONNECTED || tel.wifi_state === WIFI.AP ? wfCol : COL.OFF_PILL);
  if (syncWin) {
    drawText(ctx, 185, 7, snprintf(16, 'za %u:%02u', syncMin(tel), syncSec(tel)), 1, wfCol);
  } else {
    drawText(ctx, 185, 7, wifiAct ? 'Wi-Fi' : 'WYŁ', 1, wfCol);
  }

  drawBatteryWidget(ctx, tel);
}

function renderFooterBar(ctx) {
  fillRect(ctx, 0, 144, ATS_LCD_W, 26, COL.HDR);
  fillRect(ctx, 0, 144, ATS_LCD_W, 1, COL.BORDER);
}

function renderClockScreen(ctx, ui, tel) {
  let line;
  const cnr = f32(tel.cnr_db);

  if (tel.has_time) {
    line = snprintf(64, '%02u:%02u:%02u', u8(tel.hour), u8(tel.minute), u8(tel.second));
    drawTextCentered(ctx, ATS_LCD_W / 2, 26, line, 4, tel.fix_ok ? COL.TEXT : COL.CYAN);

    line = snprintf(64, '%s %02u.%02u.%04u %s',
      polishWeekday(u16(tel.year), u8(tel.month), u8(tel.day)),
      u8(tel.day), u8(tel.month), u16(tel.year), tel.is_cest ? 'CEST' : 'CET');
    drawTextCentered(ctx, ATS_LCD_W / 2, 69, line, 1, COL.TEXT);

    const secPct = Math.trunc((u8(tel.second) * 100) / 59);
    drawBar(ctx, 14, 83, 292, 7, secPct, tel.fix_ok ? COL.GREEN : COL.CYAN);
    fillRect(ctx, 14 + 73, 83, 1, 7, COL.BG);
    fillRect(ctx, 14 + 146, 83, 1, 7, COL.BG);
    fillRect(ctx, 14 + 219, 83, 1, 7, COL.BG);
  } else {
    drawTextCentered(ctx, ATS_LCD_W / 2, 26, '--:--:--', 4, COL.MUTED);
    let msg = 'Oczekiwanie na ramkę e-CzasPL...';
    let msgCol = COL.CYAN;
    if (tel.wifi_paused_adc) {
      msg = 'Wi-Fi WŁ — odbiór ADC2 (IO11) wstrzymany';
      msgCol = COL.PURPLE;
    } else if (ui.mode !== MODE.ECZAS_SSB) {
      msg = 'Tryb AM — czas e-CzasPL wymaga patcha SSB';
      msgCol = COL.AMBER;
    } else if (!tel.patch_loaded) {
      msg = 'Brak patcha SSB — wgraj w Web Monitorze';
      msgCol = COL.AMBER;
    }
    drawTextCentered(ctx, ATS_LCD_W / 2, 69, msg, 1, msgCol);
    drawBar(ctx, 14, 83, 292, 7, rssiToPct(tel.rssi_dbuv), COL.AMBER);
  }

  fillRect(ctx, 6, 95, 308, 45, COL.CARD);
  drawRectFrame(ctx, 6, 95, 308, 45, COL.BORDER);

  drawText(ctx, 12, 100, 'CNR', 1, COL.CYAN);
  drawBar(ctx, 36, 102, 66, 7, cnrToPct(cnr), cnr >= 14 ? COL.GREEN : cnr >= 6 ? COL.AMBER : COL.RED);
  line = snprintf(64, '%+4.1f dB', cnr);
  drawText(ctx, 108, 100, line, 1, COL.TEXT);

  line = snprintf(64, 'RSSI %2u  SNR %2u', u8(tel.rssi_dbuv), u8(tel.snr_db));
  drawTextRight(ctx, 306, 100, line, 1, COL.AMBER);
  fillRect(ctx, 10, 115, 300, 1, COL.BORDER);

  drawNetLine(ctx, 12, 122, 306, ui, tel);

  renderFooterBar(ctx);
  if (ui.mode === MODE.ECZAS_SSB && tel.ssb_active) {
    line = snprintf(64, 'Poziom ADC stały (58) | Głośnik: %s', ui.speaker_on ? 'WŁ' : 'WYŁ');
    drawText(ctx, 8, 152, line, 1, COL.TEXT);
    drawTextRight(ctx, 314, 152, 'Klik:Menu', 1, COL.CYAN);
  } else if (ui.mode === MODE.ECZAS_SSB) {
    line = snprintf(64, 'Głośn: %2u | %u kHz AM', ui.volume, tunedFreqKhz(ui, false));
    drawText(ctx, 8, 152, line, 1, COL.TEXT);
    drawTextRight(ctx, 314, 152, 'Klik:Menu | Długi:Ekran', 1, COL.CYAN);
  } else if (ui.mode === MODE.LW_TUNE) {
    line = snprintf(64, 'Głośn: %2u | %u kHz', ui.volume, ui.lw_freq_khz);
    drawText(ctx, 8, 152, line, 1, COL.TEXT);
    drawTextRight(ctx, 314, 152, 'Klik:Menu | Długi:Ekran', 1, COL.CYAN);
  } else {
    line = snprintf(64, 'Głośn: %2u | BFO: %+d Hz', ui.volume, ui.bfo_hz);
    drawText(ctx, 8, 152, line, 1, COL.TEXT);
    drawTextRight(ctx, 314, 152, 'Klik:Menu | Długi:Ekran', 1, COL.CYAN);
  }
}

function renderRadioScreen(ctx, ui, tel) {
  let line;
  const rssi = u8(tel.rssi_dbuv);

  fillRect(ctx, 6, 28, 308, 28, COL.CARD);
  drawRectFrame(ctx, 6, 28, 308, 28, COL.AMBER);
  if (ui.mode === MODE.LW_TUNE) {
    line = snprintf(64, 'FALE DŁUGIE %u kHz AM', ui.lw_freq_khz);
  } else {
    line = snprintf(64, 'PR JEDYNKA 225 kHz AM');
  }
  drawTextCentered(ctx, ATS_LCD_W / 2, 32, line, 2, COL.AMBER);

  drawText(ctx, 8, 60, 'Jakość sygnału', 1, COL.CYAN);
  line = snprintf(64, 'RSSI %2u dBµV | SNR %2u dB', rssi, u8(tel.snr_db));
  drawTextRight(ctx, 312, 60, line, 1, COL.TEXT);
  const smCol = rssi >= 35 ? COL.GREEN : rssi >= 20 ? COL.AMBER : COL.RED;
  drawBar(ctx, 8, 72, 304, 8, rssiToPct(rssi), smCol);

  fillRect(ctx, 6, 85, 151, 26, COL.CARD);
  drawRectFrame(ctx, 6, 85, 151, 26, ui.speaker_on ? COL.GREEN : COL.BORDER);
  line = snprintf(64, 'Głośnik: %s', ui.speaker_on ? 'WŁ' : 'WYŁ');
  drawText(ctx, 12, 87, line, 1, ui.speaker_on ? COL.GREEN : COL.MUTED);
  line = snprintf(64, 'Głośność: %u/63', ui.volume);
  drawText(ctx, 12, 99, line, 1, COL.TEXT);

  fillRect(ctx, 163, 85, 151, 26, COL.CARD);
  drawRectFrame(ctx, 163, 85, 151, 26, ui.dnr_on ? COL.GREEN : COL.BORDER);
  drawText(ctx, 169, 87, 'Filtr szumów USB', 1, COL.MUTED);
  drawText(ctx, 169, 99, ui.dnr_on ? 'DNR (USB): WŁ' : 'DNR (USB): WYŁ', 1, ui.dnr_on ? COL.GREEN : COL.TEXT);

  const usbUac = usbModeInfo(u8(ui.usb_mode)).has_uac;
  fillRect(ctx, 6, 114, 151, 26, COL.CARD);
  drawRectFrame(ctx, 6, 114, 151, 26, usbUac ? COL.CYAN : COL.BORDER);
  drawText(ctx, 12, 116, 'Tryb USB', 1, COL.MUTED);
  drawText(ctx, 12, 128, usbModeLabelPl(u8(ui.usb_mode)), 1, usbUac ? COL.CYAN : COL.TEXT);

  const syncWin = !!tel.wifi_sync_window;
  const srvOn = !syncWin && (tel.wifi_state === WIFI.CONNECTED || tel.wifi_state === WIFI.AP);
  fillRect(ctx, 163, 114, 151, 26, COL.CARD);
  drawRectFrame(ctx, 163, 114, 151, 26, syncWin ? COL.CYAN : srvOn ? COL.PURPLE : COL.BORDER);
  if (syncWin) {
    drawText(ctx, 169, 116, 'NASŁUCH CZASU', 1, COL.CYAN);
    line = snprintf(64, 'Wi-Fi za %u:%02u', syncMin(tel), syncSec(tel));
    drawText(ctx, 169, 128, line, 1, COL.AMBER);
  } else if (srvOn) {
    const ipB = cStr(tel.wifi_ip, 20);
    drawText(ctx, 169, 116, 'Serwer HTTP/NTP: WŁ', 1, COL.PURPLE);
    line = snprintf(64, 'http://%s', ipB.length ? ipB : '192.168.4.1');
    drawText(ctx, 169, 128, line, 1, COL.GREEN);
  } else {
    drawText(ctx, 169, 116, 'Serwer HTTP/NTP', 1, COL.MUTED);
    if (ui.wifi_on) {
      drawText(ctx, 169, 128, 'Uruchamianie Wi-Fi...', 1, COL.AMBER);
    } else {
      drawText(ctx, 169, 128, 'Wyłączony (WYŁ)', 1, COL.TEXT);
    }
  }

  renderFooterBar(ctx);
  line = snprintf(64, 'Obrót: Głośność %u/63', ui.volume);
  drawText(ctx, 8, 152, line, 1, COL.TEXT);
  drawTextRight(ctx, 314, 152, 'Klik:Menu | Długi:Ekran', 1, COL.CYAN);
}

function renderAntennaScreen(ctx, ui, tel) {
  let line;
  const cnr = f32(tel.cnr_db);
  const fIf = f32(tel.f_if_hz);
  const adc = u8(tel.adc_rms_pct);
  const rssi = u8(tel.rssi_dbuv);

  drawText(ctx, 8, 27, 'STROJENIE ANTENY 225 kHz', 1, COL.CYAN);
  const panel = cStr(tel.panel_name, 16);
  line = snprintf(64, 'LCD: %s', panel.length ? panel : 'AUTO');
  drawTextRight(ctx, 312, 27, line, 1, COL.MUTED);

  drawText(ctx, 8, 40, 'Jakość e-CzasPL (CNR)', 1, COL.TEXT);
  line = snprintf(64, '%+5.1f dB', cnr);
  const cnrCol = cnr >= 14 ? COL.GREEN : cnr >= 6 ? COL.AMBER : COL.RED;
  drawTextRight(ctx, 312, 40, line, 1, cnrCol);
  drawBar(ctx, 8, 51, 304, 8, cnrToPct(cnr), cnrCol);

  drawText(ctx, 8, 63, 'Wejście ADC (IO11)', 1, COL.TEXT);
  let adcBadge;
  let adcCol;
  if (tel.wifi_sync_window) {
    adcBadge = snprintf(64, 'NASŁUCH CZASU %u%%', adc);
    adcCol = COL.CYAN;
  } else if (tel.wifi_paused_adc) {
    adcBadge = 'WSTRZ. (Wi-Fi)';
    adcCol = COL.PURPLE;
  } else if (adc >= 15) {
    adcBadge = snprintf(64, 'SYGNAŁ OK %u%%', adc);
    adcCol = COL.GREEN;
  } else if (adc >= 5) {
    adcBadge = snprintf(64, 'SŁABY %u%%', adc);
    adcCol = COL.AMBER;
  } else {
    adcBadge = 'BRAK IO11';
    adcCol = COL.RED;
  }
  drawTextRight(ctx, 312, 63, adcBadge, 1, adcCol);
  drawBar(ctx, 8, 74, 304, 8, adc, adcCol);

  drawText(ctx, 8, 86, 'SI4732 RSSI / SNR', 1, COL.TEXT);
  line = snprintf(64, '%2u dBµV | %2u dB', rssi, u8(tel.snr_db));
  const rssiCol = rssi >= 35 ? COL.GREEN : rssi >= 20 ? COL.AMBER : COL.RED;
  drawTextRight(ctx, 312, 86, line, 1, COL.AMBER);
  drawBar(ctx, 8, 97, 304, 8, rssiToPct(rssi), rssiCol);

  fillRect(ctx, 6, 110, 308, 30, COL.CARD);
  drawRectFrame(ctx, 6, 110, 308, 30, COL.BORDER);
  if (fIf > 100) {
    line = snprintf(64, 'BFO: %+d Hz | IF: %.1f Hz', ui.bfo_hz, fIf);
  } else {
    line = snprintf(64, 'BFO: %+d Hz  |  SI4732: %s', ui.bfo_hz, tel.si4732_ok ? 'OK' : 'BŁĄD');
  }
  drawText(ctx, 12, 113, line, 1, COL.TEXT);
  drawText(ctx, 12, 126,
    tel.patch_loaded ? 'Patch SSB: WGRANY (NVS)' : 'Patch SSB: BRAK (wgraj w Web Monitorze)',
    1, tel.patch_loaded ? COL.GREEN : COL.AMBER);

  renderFooterBar(ctx);
  if (ui.mode === MODE.LW_TUNE) {
    line = snprintf(64, 'Obrót: %u kHz (±1)', ui.lw_freq_khz);
  } else {
    line = snprintf(64, 'Obrót: BFO %+d Hz (±%d)', ui.bfo_hz, ATS_BFO_UI_STEP_HZ);
  }
  drawText(ctx, 8, 152, line, 1, COL.AMBER);
  drawTextRight(ctx, 314, 152, 'Klik:Menu | Długi:Ekran', 1, COL.CYAN);
}

function drawScrollbar(ctx, y, h, scroll, visible, total) {
  fillRect(ctx, 314, y, 4, h, COL.DARK_BAR);
  if (total <= visible) {
    fillRect(ctx, 314, y, 4, h, COL.CYAN);
    return;
  }
  let thumbH = Math.trunc((h * visible) / total);
  if (thumbH < 12) thumbH = 12;
  const maxSc = total - visible;
  const thumbY = y + Math.trunc(((h - thumbH) * scroll) / maxSc);
  fillRect(ctx, 314, thumbY, 4, thumbH, COL.CYAN);
}

function renderEczasTabScreen(ctx, ui, tel) {
  let line;
  const cnr = f32(tel.cnr_db);
  const adc = u8(tel.adc_rms_pct);

  fillRect(ctx, 4, 26, 312, 32, COL.CARD);
  drawRectFrame(ctx, 4, 26, 312, 32, COL.BORDER);

  if (tel.has_time) {
    line = snprintf(64, '%02u:%02u:%02u', u8(tel.hour), u8(tel.minute), u8(tel.second));
  } else {
    line = snprintf(64, '--:--:--');
  }
  drawText(ctx, 10, 29, line, 1, tel.has_time ? COL.TEXT : COL.MUTED);

  line = snprintf(64, 'CNR %+4.1fdB', cnr);
  drawText(ctx, 78, 29, line, 1, cnr >= 14 ? COL.GREEN : COL.AMBER);

  if (tel.wifi_paused_adc) {
    drawTextRight(ctx, 310, 29, 'IO11: WSTRZ.', 1, COL.PURPLE);
  } else {
    line = snprintf(64, 'IO11: %u%%', adc);
    drawTextRight(ctx, 310, 29, line, 1, adc >= 15 ? COL.GREEN : COL.AMBER);
  }

  if (tel.wifi_sync_window) {
    line = snprintf(64, 'NASŁUCH CZASU (Wi-Fi za %u:%02u)', syncMin(tel), syncSec(tel));
    drawText(ctx, 10, 44, line, 1, COL.CYAN);
  } else {
    drawNetLine(ctx, 10, 44, 310, ui, tel);
  }

  for (let slot = 0; slot < ATS_ECZAS_VISIBLE_ROWS; ++slot) {
    const idx = ui.eczas_scroll + slot;
    if (idx >= ECZAS.COUNT) break;
    const ry = 61 + slot * 20;
    const sel = idx === ui.eczas_cursor;
    fillRect(ctx, 4, ry, 306, 18, sel ? COL.CARD_HI : COL.CARD);
    if (sel) {
      fillRect(ctx, 4, ry, 3, 18, COL.CYAN);
      drawRectFrame(ctx, 4, ry, 306, 18, COL.CYAN);
    }
    const item = idx;
    if (item === ECZAS.USB_MODE) {
      const editing = sel && !!ui.eczas_editing;
      const val = usbModeLabelPl(u8(editing ? ui.usb_mode_sel : ui.usb_mode));
      if (editing) {
        fillRect(ctx, 4, ry, 3, 18, COL.AMBER);
        drawRectFrame(ctx, 4, ry, 306, 18, COL.AMBER);
      }
      drawText(ctx, 12, ry + 4, '•', 1, COL.CYAN);
      drawText(ctx, 28, ry + 4, eczasTabLabelPl(item), 1, sel ? COL.TEXT : COL.MUTED);
      if (editing) {
        const vw = fontMeasurePx(val, 1) + 10;
        fillRect(ctx, 307 - vw, ry + 2, vw, 14, COL.AMBER);
        drawTextRight(ctx, 302, ry + 4, val, 1, COL.BG);
      } else {
        drawTextRight(ctx, 304, ry + 4, val, 1, sel ? COL.AMBER : COL.TEXT);
      }
    } else if (item <= ECZAS.SPEAKER) {
      const checked = item === ECZAS.HTTP_WIFI ? ui.wifi_on
        : item === ECZAS.DNR ? ui.dnr_on : ui.speaker_on;
      drawCheckbox(ctx, 10, ry + 3, checked, sel);
      drawText(ctx, 28, ry + 4, eczasTabLabelPl(item), 1, sel ? COL.TEXT : COL.MUTED);
      if (item === ECZAS.HTTP_WIFI && checked && tel.wifi_sync_window) {
        drawTextRight(ctx, 304, ry + 4, 'NASŁUCH', 1, COL.CYAN);
      } else {
        drawTextRight(ctx, 304, ry + 4, checked ? 'WŁ' : 'WYŁ', 1, checked ? COL.GREEN : COL.MUTED);
      }
    } else {
      const ico = item === ECZAS.BACK ? '←' : '→';
      drawText(ctx, 12, ry + 4, ico, 1, COL.CYAN);
      drawText(ctx, 28, ry + 4, eczasTabLabelPl(item), 1, sel ? COL.CYAN : COL.TEXT);
    }
  }

  drawScrollbar(ctx, 61, 78, ui.eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ECZAS.COUNT);

  renderFooterBar(ctx);
  if (ui.eczas_editing) {
    drawText(ctx, 8, 152, 'Tryb USB: Obrót = wybór | Klik = zapis', 1, COL.AMBER);
  } else {
    drawText(ctx, 8, 152, 'Klik: zaznacz / otwórz', 1, COL.TEXT);
    drawTextRight(ctx, 314, 152, 'Długi: Menu', 1, COL.CYAN);
  }
}

function renderMenuScreen(ctx, ui, tel) {
  for (let slot = 0; slot < ATS_MENU_VISIBLE_ROWS; ++slot) {
    const idx = ui.menu_scroll + slot;
    if (idx >= MENU.COUNT) break;
    const ry = 26 + slot * 23;
    const sel = idx === ui.menu_cursor;
    const editing = sel && ui.menu_editing;
    const item = idx;

    fillRect(ctx, 4, ry, 306, 21, sel ? COL.CARD_HI : COL.CARD);
    if (sel) {
      fillRect(ctx, 4, ry, 4, 21, editing ? COL.AMBER : COL.CYAN);
      drawRectFrame(ctx, 4, ry, 306, 21, editing ? COL.AMBER : COL.CYAN);
    }

    const isChk = item === MENU.WIFI || item === MENU.DNR || item === MENU.SPEAKER;
    if (isChk) {
      const checked = item === MENU.WIFI ? ui.wifi_on
        : item === MENU.DNR ? ui.dnr_on : ui.speaker_on;
      drawCheckbox(ctx, 10, ry + 4, checked, sel);
      drawText(ctx, 28, ry + 6, menuItemLabelPl(item), 1, sel ? COL.TEXT : COL.MUTED);
      fillRect(ctx, 260, ry + 3, 44, 15, checked ? COL.GREEN : COL.OFF_PILL);
      drawTextCentered(ctx, 282, ry + 6, checked ? 'WŁ' : 'WYŁ', 1, checked ? COL.BG : COL.TEXT);
    } else {
      const lblCol = item === MENU.ECZAS_TAB ? COL.CYAN : sel ? COL.TEXT : COL.MUTED;
      drawText(ctx, 12, ry + 6, menuItemLabelPl(item), 1, lblCol);
      if (item === MENU.ECZAS_TAB) {
        drawTextRight(ctx, 304, ry + 6, 'OTWÓRZ →', 1, COL.CYAN);
      } else if (item === MENU.MODE) {
        const mlbl = ui.mode === MODE.ECZAS_SSB && !tel.patch_loaded ? 'e-CzasPL (brak patcha)' : modeLabelPl(ui.mode);
        const mcol = ui.mode === MODE.ECZAS_SSB && tel.patch_loaded ? COL.CYAN : COL.AMBER;
        drawTextRight(ctx, 304, ry + 6, mlbl, 1, mcol);
      } else if (item === MENU.ROTATION) {
        drawTextRight(ctx, 304, ry + 6, ui.rotate_180 ? '180°' : '0°', 1, sel ? COL.AMBER : COL.TEXT);
      } else if (item === MENU.ENCODER) {
        drawTextRight(ctx, 304, ry + 6, ui.enc_half_step ? 'Półkrok' : 'Pełny', 1, sel ? COL.AMBER : COL.TEXT);
      } else if (item === MENU.BOOTLOADER) {
        drawTextRight(ctx, 304, ry + 6, 'WEJDŹ →', 1, sel ? COL.AMBER : COL.MUTED);
      } else if (item === MENU.BACK) {
        drawTextRight(ctx, 304, ry + 6, '←', 1, sel ? COL.CYAN : COL.MUTED);
      } else {
        let valBuf;
        if (item === MENU.USB_MODE) valBuf = snprintf(32, '%s', usbModeLabelPl(u8(editing ? ui.usb_mode_sel : ui.usb_mode)));
        else if (item === MENU.VOLUME) valBuf = snprintf(32, '%u/63', ui.volume);
        else if (item === MENU.BFO) valBuf = snprintf(32, '%+d Hz', ui.bfo_hz);
        else if (item === MENU.LW_FREQ) valBuf = snprintf(32, '%u kHz', ui.lw_freq_khz);
        else valBuf = snprintf(32, '%u%%', ui.backlight_pct);
        if (editing) {
          const vw = fontMeasurePx(valBuf, 1) + 10;
          fillRect(ctx, 306 - vw, ry + 3, vw, 15, COL.AMBER);
          drawTextRight(ctx, 301, ry + 6, valBuf, 1, COL.BG);
        } else {
          drawTextRight(ctx, 304, ry + 6, valBuf, 1, sel ? COL.AMBER : COL.TEXT);
        }
      }
    }
  }

  drawScrollbar(ctx, 26, 113, ui.menu_scroll, ATS_MENU_VISIBLE_ROWS, MENU.COUNT);

  renderFooterBar(ctx);
  if (ui.menu_editing && ui.menu_cursor === MENU.USB_MODE) {
    drawText(ctx, 8, 152, 'Tryb USB: Klik = zapis + restart USB', 1, COL.AMBER);
  } else if (ui.menu_editing) {
    drawText(ctx, 8, 152, 'EDYCJA: Obrót = zmiana | Klik = OK', 1, COL.AMBER);
  } else if (ui.wifi_on || tel.wifi_state !== WIFI.OFF) {
    const netLine = formatWifiSummary(64, ui, tel);
    const nc = tel.wifi_sync_window ? COL.CYAN
      : tel.wifi_state === WIFI.CONNECTED ? COL.GREEN : tel.wifi_state === WIFI.AP ? COL.PURPLE : COL.AMBER;
    drawText(ctx, 8, 152, netLine, 1, nc);
  } else {
    drawText(ctx, 8, 152, 'Klik: otwórz/zaznacz | Długi: powrót', 1, COL.MUTED);
  }
}

function renderUsbRebootOverlay(ctx, ui, tel) {
  const boot = u8(tel.usb_reboot) === USB_REBOOT.BOOTLOADER;
  const col = boot ? COL.AMBER : COL.CYAN;
  fillRect(ctx, 14, 44, 292, 84, COL.CARD);
  drawRectFrame(ctx, 14, 44, 292, 84, col);
  drawRectFrame(ctx, 15, 45, 290, 82, col);
  if (boot) {
    drawTextCentered(ctx, ATS_LCD_W / 2, 52, 'TRYB BOOTLOADER...', 2, col);
    drawTextCentered(ctx, ATS_LCD_W / 2, 80, 'Wgraj firmware w Web Flasherze', 1, COL.TEXT);
    drawTextCentered(ctx, ATS_LCD_W / 2, 94, 'port: USB JTAG/serial (303A:1001)', 1, COL.MUTED);
    drawTextCentered(ctx, ATS_LCD_W / 2, 110, 'Wyjście: wyłącz i włącz zasilanie', 1, COL.MUTED);
  } else {
    const mi = usbModeInfo(u8(ui.usb_mode));
    drawTextCentered(ctx, ATS_LCD_W / 2, 52, 'ZMIANA TRYBU USB', 2, col);
    drawTextCentered(ctx, ATS_LCD_W / 2, 80, snprintf(64, 'Restart → %s', mi.label_pl), 1, COL.TEXT);
    drawTextCentered(ctx, ATS_LCD_W / 2, 94, snprintf(64, '%s | PID 0x%04X', mi.profile, mi.pid), 1, COL.MUTED);
    drawTextCentered(ctx, ATS_LCD_W / 2, 110, 'Komputer wykryje nowe urządzenie', 1, COL.MUTED);
  }
}

/**
 * Port of ats_ui_render_strip(): render rows [y0, y0+stripH) into buf
 * (Uint16Array of ATS_LCD_W * stripH), optionally byte-swapped for SPI DMA.
 */
export function renderStripRgb565(ui, tel, y0, stripH, buf, swapBytes = false) {
  if (!ui || !tel || !buf || stripH <= 0) return;
  if (y0 < 0 || y0 >= ATS_LCD_H) return;
  if (y0 + stripH > ATS_LCD_H) stripH = ATS_LCD_H - y0;
  const ctx = { y0, h: stripH, buf, swap: !!swapBytes };
  fillRect(ctx, 0, y0, ATS_LCD_W, stripH, COL.BG);
  renderHeader(ctx, ui, tel);
  switch (ui.view) {
    case VIEW.RADIO: renderRadioScreen(ctx, ui, tel); break;
    case VIEW.ANTENNA: renderAntennaScreen(ctx, ui, tel); break;
    case VIEW.MENU: renderMenuScreen(ctx, ui, tel); break;
    case VIEW.ECZAS_TAB: renderEczasTabScreen(ctx, ui, tel); break;
    default: renderClockScreen(ctx, ui, tel); break;
  }
  if (u8(tel.usb_reboot) !== USB_REBOOT.NONE) renderUsbRebootOverlay(ctx, ui, tel);
}

/** Render a complete 320×170 frame (native RGB565, no byte swap). */
export function renderFrameRgb565(ui, tel, out) {
  const buf = out || new Uint16Array(ATS_LCD_W * ATS_LCD_H);
  renderStripRgb565(ui, tel, 0, ATS_LCD_H, buf, false);
  return buf;
}

/**
 * Expand RGB565 to RGBA8888 (e.g. ImageData.data), applying the MADCTL 180°
 * rotation and the PWM backlight level (10..100%) as a brightness scale.
 */
export function rgb565ToImageData(src, rgba, rotate180 = false, backlightPct = 100) {
  const n = ATS_LCD_W * ATS_LCD_H;
  const out = rgba || new Uint8ClampedArray(n * 4);
  const bl = Math.max(0, Math.min(100, Number(backlightPct))) / 100;
  for (let i = 0; i < n; ++i) {
    const c = src[i];
    const r5 = (c >> 11) & 0x1f;
    const g6 = (c >> 5) & 0x3f;
    const b5 = c & 0x1f;
    const o = (rotate180 ? n - 1 - i : i) * 4;
    out[o] = Math.round(((r5 << 3) | (r5 >> 2)) * bl);
    out[o + 1] = Math.round(((g6 << 2) | (g6 >> 4)) * bl);
    out[o + 2] = Math.round(((b5 << 3) | (b5 >> 2)) * bl);
    out[o + 3] = 255;
  }
  return out;
}
