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
 */

export const ECZAS_UNIX_EPOCH = 946684800; // 2000-01-01T00:00:00Z
export const ECZAS_SCRAMBLE = [0x0a, 0x47, 0x55, 0x4d, 0x2b];
export const ACCEPTED_FRAME_STATUSES = new Set(['OK', 'OK_RS', 'OK_SK1']);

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
