/**
 * Parser diagnostyki USB-Serial/JTAG oraz ramek NMEA dla odbiornika e-CzasPL 225 kHz.
 *
 * Formaty linii pochodzą bezpośrednio z kodu firmware:
 *   - ESP32/app/src/diag.c:
 *       STS,<utc_iso>,<fix>,<age_s>,<adc_min>,<adc_max>,<adc_rms>,<f_if_hz>,<cnr_db>,<phase_rms_deg>
 *       FRM,<t0_local_us>,<hex24>,<status>,<rs_nerr>,<d_deg>,<det>,<utc_iso>
 *       EVT,<text>
 *   - ESP32/app/src/nmea.c:
 *       $GPRMC,HHMMSS,A|V,lat,N|S,lon,E|W,0.00,000.0,DDMMYY,,E,A|N*CS
 *       $GPRMC,,V,,,,,,,,,,N*CS
 *     oraz opcjonalnie standardowe $GPZDA:
 *       $GPZDA,HHMMSS[.ss],DD,MM,YYYY,xx,yy*CS
 *   - ESP32/core/src/frame.c:
 *       12-bajtowa ramka on-air (24 znaki HEX): bajty 0..2 = 55 55 60,
 *       bajty 3..7 XOR [0x0A, 0x47, 0x55, 0x4D, 0x2B] zawierają pola n3, tz, ls, lss, tzc, sk.
 *   - ESP32/firmware/src/hal_esp32.c & main.c:
 *       Logi ESP-IDF: "I (312) eczas: ..." / "E (312) eczas: ..."
 *       Konfiguracja Rev 2.2: "CFG mode=time|radio audio_pin=0|1 audio_usb=0|1 dnr=0|1 lo_hz=225989"
 *       Audio AM 8 kHz G.711 µ-law (opt-in): "AUD <base64>"
 */

export const ECZAS_UNIX_EPOCH = 946684800; // 2000-01-01T00:00:00Z
export const ECZAS_SCRAMBLE = [0x0a, 0x47, 0x55, 0x4d, 0x2b];
export const ACCEPTED_FRAME_STATUSES = new Set(['OK', 'OK_RS', 'OK_SK1']);

const BASE64_ALPHA = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
const BASE64_LUT = new Int16Array(128).fill(-1);
for (let i = 0; i < BASE64_ALPHA.length; i += 1) {
  BASE64_LUT[BASE64_ALPHA.charCodeAt(i)] = i;
}

/**
 * Dekoduje pojedynczą próbkę ITU-T G.711 µ-law (0..255) do 16-bitowego PCM ze znakiem.
 * Zgodne 1:1 z am_ulaw_decode() w ESP32/firmware/src/am_radio_dsp.c.
 */
export function ulawDecodeSample(uByte) {
  const u = (~uByte) & 0xff;
  const sign = u & 0x80;
  const exp = (u >>> 4) & 0x07;
  const mant = u & 0x0f;
  const mag = (((mant << 3) + 0x84) << exp) - 0x84;
  if (mag === 0) return 0;
  return sign ? -mag : mag;
}

/**
 * Dekoduje czysty ciąg Base64 do Uint8Array (działa identycznie w przeglądarce i Node.js).
 */
export function decodeBase64Bytes(b64) {
  if (typeof b64 !== 'string' || b64.length === 0 || (b64.length & 3) !== 0) {
    return null;
  }
  let pad = 0;
  if (b64.endsWith('==')) pad = 2;
  else if (b64.endsWith('=')) pad = 1;
  const outLen = (b64.length >>> 2) * 3 - pad;
  if (outLen <= 0) return null;

  const out = new Uint8Array(outLen);
  let oi = 0;
  for (let i = 0; i < b64.length; i += 4) {
    const c0 = b64.charCodeAt(i);
    const c1 = b64.charCodeAt(i + 1);
    const c2 = b64.charCodeAt(i + 2);
    const c3 = b64.charCodeAt(i + 3);
    if (c0 >= 128 || c1 >= 128 || c2 >= 128 || c3 >= 128) return null;
    const v0 = BASE64_LUT[c0];
    const v1 = BASE64_LUT[c1];
    const isPad2 = c2 === 61;
    const isPad3 = c3 === 61;
    const v2 = isPad2 ? 0 : BASE64_LUT[c2];
    const v3 = isPad3 ? 0 : BASE64_LUT[c3];
    if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return null;
    if (isPad2 && !isPad3) return null;
    if ((isPad2 || isPad3) && i + 4 !== b64.length) return null;

    const triple = (v0 << 18) | (v1 << 12) | (v2 << 6) | v3;
    out[oi] = (triple >>> 16) & 0xff;
    oi += 1;
    if (oi < outLen) {
      out[oi] = (triple >>> 8) & 0xff;
      oi += 1;
    }
    if (oi < outLen) {
      out[oi] = triple & 0xff;
      oi += 1;
    }
  }
  return out;
}

/**
 * Dekoduje ładunek Base64 G.711 µ-law do tablicy Float32Array (-1.0..+1.0).
 */
export function decodeUlawBase64ToFloat32(b64) {
  const bytes = decodeBase64Bytes(b64);
  if (!bytes) return null;
  const pcm = new Float32Array(bytes.length);
  for (let i = 0; i < bytes.length; i += 1) {
    pcm[i] = ulawDecodeSample(bytes[i]) / 32768.0;
  }
  return pcm;
}

/**
 * Weryfikuje opcjonalną sumę kontrolną NMEA (*XX).
 * Zwraca true jeśli brak sumy lub suma się zgadza; false jeśli suma jest błędna.
 */
export function verifyNmeaChecksum(line) {
  const star = line.indexOf('*');
  if (star === -1) return true;
  if (!line.startsWith('$') || star + 3 > line.length) return false;
  const expected = parseInt(line.slice(star + 1, star + 3), 16);
  if (Number.isNaN(expected)) return false;
  let xor = 0;
  for (let i = 1; i < star; i += 1) {
    xor ^= line.charCodeAt(i);
  }
  return xor === expected;
}

/**
 * Rozpakowuje pola ramki czasu e-CzasPL z 24-znakowego ciągu HEX z linii FRM.
 * Zgodne z eczas_unpack_fields() i fill_fields() w ESP32/core/src/frame.c.
 */
export function decodeOnAirFrameHex(hex24) {
  if (typeof hex24 !== 'string' || !/^[0-9a-fA-F]{24}$/.test(hex24)) {
    return null;
  }
  const raw = new Uint8Array(12);
  for (let i = 0; i < 12; i += 1) {
    raw[i] = parseInt(hex24.slice(i * 2, i * 2 + 2), 16);
  }
  if (raw[0] !== 0x55 || raw[1] !== 0x55 || raw[2] !== 0x60) {
    return null;
  }
  const clear = new Uint8Array(8);
  clear[0] = raw[0];
  clear[1] = raw[1];
  clear[2] = raw[2];
  for (let i = 0; i < 5; i += 1) {
    clear[3 + i] = raw[3 + i] ^ ECZAS_SCRAMBLE[i];
  }
  // Bity 24..26 (górne 3 bity b3) muszą wynosić 101 (0xA0)
  if ((clear[3] & 0xe0) !== 0xa0) {
    return null;
  }

  const b3 = clear[3];
  const b4 = clear[4];
  const b5 = clear[5];
  const b6 = clear[6];
  const b7 = clear[7];

  const n3 =
    (((b3 & 0x1f) * 33554432) + // << 25
      (b4 * 131072) +           // << 17
      (b5 * 512) +              // << 9
      (b6 * 2) +                // << 1
      (b7 >>> 7)) >>> 0;

  const tz = ((b7 >>> 6) & 1) + 2 * ((b7 >>> 5) & 1);
  const ls = (b7 >>> 4) & 1;
  const lss = (b7 >>> 3) & 1;
  const tzc = (b7 >>> 2) & 1;
  const sk = ((b7 >>> 1) & 1) + 2 * (b7 & 1);
  const unixSec = ECZAS_UNIX_EPOCH + 3 * n3;

  return { n3, tz, ls, lss, tzc, sk, unixSec };
}

/**
 * Buduje realistyczny 24-znakowy HEX ramki on-air (dla trybu Demo i testów),
 * zgodny z eczas_pack_fields() + scramble w ESP32/core/src/frame.c.
 */
export function buildDemoFrameHex(unixSec, { tz = 1, ls = 0, lss = 0, tzc = 0, sk = 0 } = {}) {
  const n3 = Math.max(0, Math.floor((unixSec - ECZAS_UNIX_EPOCH) / 3)) >>> 0;
  const tz0 = tz & 1;
  const tz1 = (tz >>> 1) & 1;
  const sk0 = sk & 1;
  const sk1 = (sk >>> 1) & 1;

  const bytes = new Uint8Array(12);
  bytes[0] = 0x55;
  bytes[1] = 0x55;
  bytes[2] = 0x60;
  bytes[3] = 0xa0 | ((n3 >>> 25) & 0x1f);
  bytes[4] = (n3 >>> 17) & 0xff;
  bytes[5] = (n3 >>> 9) & 0xff;
  bytes[6] = (n3 >>> 1) & 0xff;
  bytes[7] =
    ((n3 & 1) << 7) |
    (tz0 << 6) |
    (tz1 << 5) |
    ((ls & 1) << 4) |
    ((lss & 1) << 3) |
    ((tzc & 1) << 2) |
    (sk0 << 1) |
    sk1;

  for (let i = 0; i < 5; i += 1) {
    bytes[3 + i] ^= ECZAS_SCRAMBLE[i];
  }
  // Bajty 8..10 (parzystość RS) i 11 (CRC-8) wypełnione deterministycznie dla trybu Demo
  bytes[8] = (bytes[3] ^ bytes[6]) & 0xff;
  bytes[9] = (bytes[4] ^ bytes[7]) & 0xff;
  bytes[10] = (bytes[5] ^ 0x5a) & 0xff;
  bytes[11] = (bytes[3] ^ bytes[4] ^ bytes[5] ^ bytes[6] ^ bytes[7]) & 0xff;

  return Array.from(bytes, (b) => b.toString(16).toUpperCase().padStart(2, '0')).join('');
}

function parseIsoUtc(token) {
  if (!token || token === '-') return null;
  if (!/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$/.test(token)) return null;
  const ms = Date.parse(token);
  return Number.isNaN(ms) ? null : { iso: token, ms };
}

function parseStsLine(line) {
  // STS,<utc_iso>,<fix>,<age_s>,<adc_min>,<adc_max>,<adc_rms>,<f_if_hz>,<cnr_db>,<phase_rms_deg>
  const parts = line.split(',');
  if (parts.length !== 10 || parts[0] !== 'STS') return null;

  const utc = parseIsoUtc(parts[1]);
  const fix = parts[2] === '1' ? 1 : parts[2] === '0' ? 0 : null;
  const ageSec = parts[3] === '-' ? null : Number.parseInt(parts[3], 10);
  const adcMin = Number.parseInt(parts[4], 10);
  const adcMax = Number.parseInt(parts[5], 10);
  const adcRms = Number.parseFloat(parts[6]);
  const fIfHz = Number.parseFloat(parts[7]);
  const cnrDb = Number.parseFloat(parts[8]);
  const phaseRmsDeg = Number.parseFloat(parts[9]);

  if (
    fix === null ||
    (parts[3] !== '-' && Number.isNaN(ageSec)) ||
    Number.isNaN(adcMin) ||
    Number.isNaN(adcMax) ||
    Number.isNaN(adcRms) ||
    Number.isNaN(fIfHz) ||
    Number.isNaN(cnrDb) ||
    Number.isNaN(phaseRmsDeg)
  ) {
    return null;
  }

  return {
    type: 'STS',
    utcIso: utc ? utc.iso : null,
    utcMs: utc ? utc.ms : null,
    fix: fix === 1,
    ageSec,
    adcMin,
    adcMax,
    adcRms,
    fIfHz,
    cnrDb,
    phaseRmsDeg,
    raw: line,
  };
}

function parseFrmLine(line) {
  // FRM,<t0_local_us>,<hex24>,<status>,<rs_nerr>,<d_deg>,<det>,<utc_iso>
  const parts = line.split(',');
  if (parts.length !== 8 || parts[0] !== 'FRM') return null;

  const t0LocalUs = Number.parseInt(parts[1], 10);
  const hex = parts[2].trim();
  const status = parts[3].trim();
  const rsNerr = Number.parseInt(parts[4], 10);
  const dDeg = Number.parseFloat(parts[5]);
  const detector = parts[6].trim();
  const utc = parseIsoUtc(parts[7].trim());

  if (Number.isNaN(t0LocalUs) || Number.isNaN(rsNerr) || Number.isNaN(dDeg)) {
    return null;
  }

  const accepted = ACCEPTED_FRAME_STATUSES.has(status);
  const fields = accepted ? decodeOnAirFrameHex(hex) : null;

  return {
    type: 'FRM',
    t0LocalUs,
    hex,
    status,
    accepted,
    rsNerr,
    dDeg,
    detector, // 'C' = Coherent, 'D' = Differential
    utcIso: utc ? utc.iso : null,
    utcMs: utc ? utc.ms : null,
    fields,
    raw: line,
  };
}

function parseEvtLine(line) {
  // EVT,<text>
  if (!line.startsWith('EVT,')) return null;
  const text = line.slice(4).trim();
  let kind = 'info';
  if (text === 'FIX on') kind = 'fix_on';
  else if (text === 'FIX off') kind = 'fix_off';
  else if (text === 'STEP') kind = 'step';
  else if (text === 'LEAP insert') kind = 'leap_insert';
  else if (text === 'LEAP delete') kind = 'leap_delete';
  else if (/fail|drop|no conv|no ch|off app_task/i.test(text)) kind = 'warn';

  return {
    type: 'EVT',
    text,
    kind,
    raw: line,
  };
}

function parseNmeaRmc(line) {
  if (!verifyNmeaChecksum(line)) return null;
  const star = line.indexOf('*');
  const body = (star === -1 ? line.slice(1) : line.slice(1, star));
  const f = body.split(',');
  if (f.length < 10 || (f[0] !== 'GPRMC' && f[0] !== 'GNRMC')) return null;

  const timeStr = f[1];
  const valid = f[2] === 'A';
  const dateStr = f[9];
  let utcIso = null;
  let utcMs = null;
  let leap60 = false;

  if (/^\d{6}(\.\d+)?$/.test(timeStr) && /^\d{6}$/.test(dateStr)) {
    const hh = Number.parseInt(timeStr.slice(0, 2), 10);
    const mm = Number.parseInt(timeStr.slice(2, 4), 10);
    const ss = Number.parseInt(timeStr.slice(4, 6), 10);
    const dd = Number.parseInt(dateStr.slice(0, 2), 10);
    const mo = Number.parseInt(dateStr.slice(2, 4), 10);
    const yy = Number.parseInt(dateStr.slice(4, 6), 10);
    const yyyy = 2000 + yy;
    leap60 = ss === 60;
    const clampedSec = leap60 ? 59 : ss;
    const ms = Date.UTC(yyyy, mo - 1, dd, hh, mm, clampedSec);
    if (!Number.isNaN(ms)) {
      utcMs = ms;
      const p2 = (v) => String(v).padStart(2, '0');
      utcIso = `${yyyy}-${p2(mo)}-${p2(dd)}T${p2(hh)}:${p2(mm)}:${p2(ss)}Z`;
    }
  }

  return {
    type: 'NMEA_RMC',
    valid,
    leap60,
    utcIso,
    utcMs,
    raw: line,
  };
}

function parseNmeaZda(line) {
  if (!verifyNmeaChecksum(line)) return null;
  const star = line.indexOf('*');
  const body = (star === -1 ? line.slice(1) : line.slice(1, star));
  const f = body.split(',');
  if (f.length < 5 || (f[0] !== 'GPZDA' && f[0] !== 'GNZDA')) return null;

  const timeStr = f[1];
  const dd = Number.parseInt(f[2], 10);
  const mo = Number.parseInt(f[3], 10);
  const yyyy = Number.parseInt(f[4], 10);
  if (!/^\d{6}(\.\d+)?$/.test(timeStr) || Number.isNaN(dd) || Number.isNaN(mo) || Number.isNaN(yyyy)) {
    return null;
  }

  const hh = Number.parseInt(timeStr.slice(0, 2), 10);
  const mm = Number.parseInt(timeStr.slice(2, 4), 10);
  const ss = Number.parseInt(timeStr.slice(4, 6), 10);
  const leap60 = ss === 60;
  const ms = Date.UTC(yyyy, mo - 1, dd, hh, mm, leap60 ? 59 : ss);
  const p2 = (v) => String(v).padStart(2, '0');
  const utcIso = `${yyyy}-${p2(mo)}-${p2(dd)}T${p2(hh)}:${p2(mm)}:${p2(ss)}Z`;

  return {
    type: 'NMEA_ZDA',
    valid: true,
    leap60,
    utcIso,
    utcMs: Number.isNaN(ms) ? null : ms,
    raw: line,
  };
}

function parseCfgLine(line) {
  // CFG mode=time|radio audio_pin=0|1 audio_usb=0|1 dnr=0|1 lo_hz=225989 usb_mode=monitor
  if (!line.startsWith('CFG ')) return null;
  const tokens = line.slice(4).trim().split(/\s+/);
  const kv = Object.create(null);
  for (const tok of tokens) {
    const eq = tok.indexOf('=');
    if (eq <= 0) continue;
    kv[tok.slice(0, eq)] = tok.slice(eq + 1);
  }
  if (kv.mode !== 'time' && kv.mode !== 'radio') return null;
  const parseBool = (s) => (s === '1' ? true : s === '0' ? false : null);
  const audioPin = parseBool(kv.audio_pin);
  const audioUsb = parseBool(kv.audio_usb);
  const dnr = parseBool(kv.dnr);
  const loHz = kv.lo_hz !== undefined ? Number.parseInt(kv.lo_hz, 10) : null;
  if (audioPin === null || audioUsb === null || dnr === null || (loHz !== null && Number.isNaN(loHz))) {
    return null;
  }
  return {
    type: 'CFG',
    mode: kv.mode,
    audioPin,
    audioUsb,
    dnr,
    loHz,
    usbMode: USB_MODE_TOKENS.includes(kv.usb_mode) ? kv.usb_mode : null,
    raw: line,
  };
}

/** Tokeny trybów TinyUSB Plug & Play (usb_mode_proto.c). */
export const USB_MODE_TOKENS = Object.freeze(['monitor', 'time', 'radio', 'radio_time']);
const USB_CMD_TO_TOKEN = Object.freeze({ MONITOR: 'monitor', TIME: 'time', RADIO: 'radio', RADIO_TIME: 'radio_time' });

/** Komenda USB-Serial przełączająca tryb USB (radio zapisuje NVS i robi restart). */
export function buildUsbModeCommand(token) {
  const entry = Object.entries(USB_CMD_TO_TOKEN).find(([, v]) => v === token);
  return entry ? `USB MODE ${entry[0]}` : null;
}

/**
 * Linie trybu USB z firmware:
 *   USB mode=monitor pid=0x4001 vid=0x303A profile=CDC-ACM cdc=1 uac=0 product="..."
 *   USB MODE TIME (auto after patch; rebooting)
 *   USB MODE RADIO (rebooting; new USB PID 0x4003 UAC1) | USB MODE TIME (already active)
 *   USB BOOTLOADER (rebooting into ROM USB download mode, ...)
 */
function parseUsbLine(line) {
  let m = line.match(/^USB mode=(\w+) pid=0x([0-9A-Fa-f]{4}) vid=0x([0-9A-Fa-f]{4}) profile=(\S+) cdc=([01]) uac=([01])(?: product="([^"]*)")?/);
  if (m) {
    if (!USB_MODE_TOKENS.includes(m[1])) return null;
    return {
      type: 'USB',
      mode: m[1],
      pid: Number.parseInt(m[2], 16),
      vid: Number.parseInt(m[3], 16),
      profile: m[4],
      cdc: m[5] === '1',
      uac: m[6] === '1',
      product: m[7] || '',
      raw: line,
    };
  }
  m = line.match(/^USB MODE (MONITOR|TIME|RADIO_TIME|RADIO) \(([^)]*)\)/);
  if (m) {
    const info = m[2];
    return {
      type: 'USB_SWITCH',
      mode: USB_CMD_TO_TOKEN[m[1]],
      rebooting: /rebooting/.test(info),
      already: /already active/.test(info),
      autoAfterPatch: /auto after patch/.test(info),
      raw: line,
    };
  }
  if (line.startsWith('USB BOOTLOADER')) {
    return { type: 'USB_BOOT', raw: line };
  }
  return null;
}

function parseNetLine(line) {
  // NET state=off|ap|connecting|connected ip=<ip> rssi=<dbm> tx_dbm=11 ntp=<0|1> host=<hostname> ssid=<ssid>
  if (!line.startsWith('NET ')) return null;
  let rest = line.slice(4).trim();
  if (!rest) return null;

  let ssidRaw = '-';
  const ssidMarker = ' ssid=';
  const ssidIdx = rest.indexOf(ssidMarker);
  if (ssidIdx !== -1) {
    ssidRaw = rest.slice(ssidIdx + ssidMarker.length).trim();
    rest = rest.slice(0, ssidIdx).trim();
  } else if (rest.startsWith('ssid=')) {
    return null;
  }

  const tokens = rest.split(/\s+/);
  const kv = Object.create(null);
  for (const tok of tokens) {
    const eq = tok.indexOf('=');
    if (eq <= 0) continue;
    kv[tok.slice(0, eq)] = tok.slice(eq + 1);
  }

  const validStates = new Set(['off', 'ap', 'connecting', 'connected']);
  if (!validStates.has(kv.state)) return null;
  if (!kv.ip) return null;
  const rssi = Number.parseInt(kv.rssi, 10);
  const txDbm = Number.parseInt(kv.tx_dbm, 10);
  const ntp = kv.ntp === '1' ? true : kv.ntp === '0' ? false : null;
  if (Number.isNaN(rssi) || Number.isNaN(txDbm) || ntp === null) return null;

  return {
    type: 'NET',
    state: kv.state,
    ip: kv.ip,
    rssi,
    txDbm,
    ntp,
    host: kv.host || '',
    ssid: ssidRaw === '-' ? '' : ssidRaw,
    raw: line,
  };
}

function parseAudLine(line) {
  // AUD <base64_of_ulaw_bytes>
  if (!line.startsWith('AUD ')) return null;
  const b64 = line.slice(4).trim();
  const pcm = decodeUlawBase64ToFloat32(b64);
  if (!pcm) return null;
  const parsed = {
    type: 'AUD',
    sampleRate: 8000,
    sampleCount: pcm.length,
    byteLength: pcm.length,
    pcm,
    raw: line,
  };
  return parsed;
}

/**
 * Parsuje linię telemetrii ATS-Mini V4:
 *   ATS mode=eczas|am|lw freq=224 bfo=-11 rssi=42 snr=18 vol=42 spk=0
 *       vbat=4050 pct=85 patch=1 panel=ST7789 adc=28 wifi_pause=0 sync_win=0 sync_rem=0
 *   (freq= to rzeczywiste strojenie SI4732: 224 kHz USB z aktywnym patchem SSB,
 *    225 kHz AM w trybie e-CzasPL bez działającego patcha; sync_win=1 oznacza
 *    okno nasłuchu czasu xx:57–xx:00, sync_rem= sekundy do wznowienia Wi-Fi)
 */
export function parseAtsLine(line) {
  if (typeof line !== 'string' || !line.startsWith('ATS ')) return null;
  const tokens = line.slice(4).trim().split(/\s+/);
  const kv = Object.create(null);
  for (const tok of tokens) {
    const eq = tok.indexOf('=');
    if (eq <= 0) continue;
    kv[tok.slice(0, eq)] = tok.slice(eq + 1);
  }
  if (!['eczas', 'am', 'lw'].includes(kv.mode)) return null;
  const freq = Number.parseInt(kv.freq, 10);
  const bfo = Number.parseInt(kv.bfo, 10);
  const rssi = Number.parseInt(kv.rssi, 10);
  const snr = Number.parseInt(kv.snr, 10);
  const vol = Number.parseInt(kv.vol, 10);
  const vbat = Number.parseInt(kv.vbat, 10);
  const pct = Number.parseInt(kv.pct, 10);
  const adc = Number.parseInt(kv.adc, 10);
  const spk = kv.spk === '1' ? true : kv.spk === '0' ? false : null;
  const patch = kv.patch === '1' ? true : kv.patch === '0' ? false : null;
  const wifiPause = kv.wifi_pause === '1' ? true : kv.wifi_pause === '0' ? false : false;
  if (
    Number.isNaN(freq) || Number.isNaN(bfo) || Number.isNaN(rssi) ||
    Number.isNaN(snr) || Number.isNaN(vol) || Number.isNaN(vbat) ||
    Number.isNaN(pct) || Number.isNaN(adc) || spk === null || patch === null ||
    !kv.panel
  ) {
    return null;
  }
  return {
    type: 'ATS',
    mode: kv.mode,
    freqKhz: freq,
    bfoHz: bfo,
    rssi,
    snr,
    vol,
    spk,
    vbatMv: vbat,
    battPct: pct,
    patchLoaded: patch,
    panel: kv.panel,
    adcRmsPct: adc,
    wifiPaused: wifiPause,
    wifiOn: kv.wifi === '1',
    dnrOn: kv.dnr === '1',
    usbAudioOn: kv.aud === '1',
    view: kv.view || 'clock',
    backlightPct: kv.bl !== undefined ? Number.parseInt(kv.bl, 10) : null,
    rotDeg: kv.rot !== undefined ? Number.parseInt(kv.rot, 10) : null,
    usbMode: USB_MODE_TOKENS.includes(kv.usb_mode) ? kv.usb_mode : null,
    syncWindow: kv.sync_win === '1',
    syncRemS: kv.sync_rem !== undefined ? Number.parseInt(kv.sync_rem, 10) || 0 : 0,
    raw: line,
  };
}

/**
 * Standardowe IEEE CRC-32 (0xEDB88320) zgodne z si4732_crc32() w firmware.
 */
export function crc32Bytes(bytes) {
  let crc = 0xffffffff;
  for (let i = 0; i < bytes.length; i += 1) {
    crc ^= bytes[i];
    for (let b = 0; b < 8; b += 1) {
      crc = (crc & 1) ? ((crc >>> 1) ^ 0xedb88320) : (crc >>> 1);
    }
  }
  return (~crc) >>> 0;
}

/**
 * Wyciąga bajty z lokalnego pliku patcha SSB użytkownika (nagłówek C `patch_init.h`
 * zawierający literały `0x..` lub surowy plik binarny Uint8Array).
 * Zero zastrzeżonych plików binarnych w repozytorium — przetwarzanie wyłącznie w przeglądarce!
 */
export function parseSsbPatchFile(input) {
  let bytes = null;
  if (input instanceof Uint8Array) {
    bytes = input;
  } else if (typeof input === 'string') {
    const cleaned = input
      .replace(/\/\*[\s\S]*?\*\//g, ' ')
      .replace(/\/\/[^\n]*/g, ' ');
    const matches = cleaned.match(/0x[0-9a-fA-F]{1,2}\b/g);
    if (!matches || matches.length === 0) return null;
    bytes = new Uint8Array(matches.length);
    for (let i = 0; i < matches.length; i += 1) {
      bytes[i] = Number.parseInt(matches[i], 16) & 0xff;
    }
  } else {
    return null;
  }

  if (bytes.length < 8 || bytes.length > 16384 || (bytes.length % 8) !== 0) {
    return null;
  }
  for (let off = 0; off < bytes.length; off += 8) {
    const op = bytes[off];
    if (op !== 0x15 && op !== 0x16) {
      return null;
    }
  }
  const crc32 = crc32Bytes(bytes);
  return {
    bytes,
    length: bytes.length,
    crc32,
    crc32Hex: crc32.toString(16).toUpperCase().padStart(8, '0'),
  };
}

/**
 * Przyjazna diagnostyka pliku patcha SSB wybranego przez użytkownika
 * (nic nie jest pobierane z sieci — tylko analiza lokalnego pliku):
 *   { ok: true, info }                       — poprawny nieskompresowany patch
 *   { ok: false, code: 'empty' }             — pusty plik
 *   { ok: false, code: 'html' }              — zapisana strona HTML z GitHuba (zamiast Raw)
 *   { ok: false, code: 'compressed' }        — skompresowany patch / brak bloków 0x15/0x16
 *   { ok: false, code: 'too_large' }         — więcej niż 16 KB danych patcha
 */
export function diagnoseSsbPatchFile(input, fileName = '') {
  const name = String(fileName || '').toLowerCase();
  let text = null;
  if (typeof input === 'string') {
    text = input;
  } else if (input instanceof Uint8Array) {
    if (input.length === 0) return { ok: false, code: 'empty' };
    const head = new TextDecoder('latin1').decode(input.subarray(0, Math.min(input.length, 512)));
    if (/^\s*</.test(head) && /<!doctype html|<html[\s>]|<head[\s>]/i.test(head)) return { ok: false, code: 'html' };
    if (/0x[0-9a-f]{2}/i.test(head) || /\bcompressed\b/i.test(head)) {
      text = new TextDecoder('latin1').decode(input);
    }
  } else {
    return { ok: false, code: 'empty' };
  }
  if (text !== null) {
    if (!text.trim()) return { ok: false, code: 'empty' };
    if (/<!doctype html|<html[\s>]/i.test(text.slice(0, 4096))) return { ok: false, code: 'html' };
    if (/compressed|cmd_0x15|cmd_0x16/i.test(text) || name.includes('compressed')) {
      return { ok: false, code: 'compressed' };
    }
  } else if (name.includes('compressed')) {
    return { ok: false, code: 'compressed' };
  }
  const info = parseSsbPatchFile(text !== null ? text : input);
  if (info) return { ok: true, info };
  const n = text !== null ? (text.match(/0x[0-9a-fA-F]{1,2}\b/g) || []).length : input.length;
  if (n > 16384) return { ok: false, code: 'too_large' };
  return { ok: false, code: 'compressed' };
}

/**
 * Dzieli zweryfikowany patch SSB na sekwencję komend Web Serial
 * `PATCH BEGIN <len> <crc>`, `PATCH DATA <hex>`, `PATCH END`.
 */
export function buildSsbPatchCommands(patchInfo, chunkBytes = 64) {
  if (!patchInfo || !(patchInfo.bytes instanceof Uint8Array)) return [];
  const step = Math.max(8, Math.min(128, chunkBytes - (chunkBytes % 8)));
  const cmds = [`PATCH BEGIN ${patchInfo.length} ${patchInfo.crc32Hex}`];
  for (let off = 0; off < patchInfo.length; off += step) {
    const slice = patchInfo.bytes.subarray(off, Math.min(patchInfo.length, off + step));
    let hex = '';
    for (let i = 0; i < slice.length; i += 1) {
      hex += slice[i].toString(16).toUpperCase().padStart(2, '0');
    }
    cmds.push(`PATCH DATA ${hex}`);
  }
  cmds.push('PATCH END');
  return cmds;
}

/**
 * H1: Zwraca listę komend USB-Serial dla przełącznika USB Audio.
 * Na ATS-Mini V4 NIGDY nie wysyła `MODE RADIO` (który przełączałby demodulator
 * w tryb szerokopasmowy XIAO), lecz wyłącznie `AUDIO USB ON` / `AUDIO USB OFF`.
 */
export function buildUsbAudioToggleCommands(isAtsMini, enable, currentMode = 'time') {
  if (!enable) {
    return ['AUDIO USB OFF'];
  }
  const cmds = [];
  if (!isAtsMini && currentMode !== 'radio') {
    cmds.push('MODE RADIO');
  }
  cmds.push('AUDIO USB ON');
  return cmds;
}

function parseEspLog(line) {
  // ESP-IDF ANSI color codes stripped before matching
  const clean = line.replace(/\x1b\[[0-9;]*m/g, '');
  const m = clean.match(/^([EWIDV])\s+\((\d+)\)\s+([^:]+):\s*(.*)$/);
  if (!m) return null;
  return {
    type: 'ESP_LOG',
    level: m[1],
    uptimeMs: Number.parseInt(m[2], 10),
    tag: m[3].trim(),
    message: m[4],
    raw: clean,
  };
}

/**
 * Parsuje pojedynczą linię z portu USB-Serial/JTAG lub NMEA UART.
 */
export function parseSerialLine(rawLine) {
  if (typeof rawLine !== 'string') return null;
  const line = rawLine.replace(/\r/g, '').trim();
  if (!line) return null;

  if (line.startsWith('AUD ')) {
    return parseAudLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('ATS ')) {
    return parseAtsLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('CFG ')) {
    return parseCfgLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('USB ')) {
    return parseUsbLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('NET ')) {
    return parseNetLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('STS,')) {
    return parseStsLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('FRM,')) {
    return parseFrmLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('EVT,')) {
    return parseEvtLine(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('$GPRMC,') || line.startsWith('$GNRMC,')) {
    return parseNmeaRmc(line) || { type: 'RAW', raw: line };
  }
  if (line.startsWith('$GPZDA,') || line.startsWith('$GNZDA,')) {
    return parseNmeaZda(line) || { type: 'RAW', raw: line };
  }
  const esp = parseEspLog(line);
  if (esp) return esp;

  return { type: 'RAW', raw: line };
}
