import test from 'node:test';
import assert from 'node:assert/strict';

import {
  parseSerialLine,
  decodeOnAirFrameHex,
  buildDemoFrameHex,
  verifyNmeaChecksum,
  ulawDecodeSample,
  decodeBase64Bytes,
  decodeUlawBase64ToFloat32,
} from '../site/parser.js';

test('parses real STS line with UTC lock and fix=1', () => {
  const line = 'STS,2026-12-01T11:22:33Z,1,2,1810,2290,142.6,988.72,24.5,6.3';
  const res = parseSerialLine(line);
  assert.equal(res.type, 'STS');
  assert.equal(res.utcIso, '2026-12-01T11:22:33Z');
  assert.equal(res.utcMs, Date.parse('2026-12-01T11:22:33Z'));
  assert.equal(res.fix, true);
  assert.equal(res.ageSec, 2);
  assert.equal(res.adcMin, 1810);
  assert.equal(res.adcMax, 2290);
  assert.equal(res.adcRms, 142.6);
  assert.equal(res.fIfHz, 988.72);
  assert.equal(res.cnrDb, 24.5);
  assert.equal(res.phaseRmsDeg, 6.3);
});

test('parses real STS line before FIX (utc=-, age=-)', () => {
  const line = 'STS,-,0,-,1998,2102,18.4,989.10,4.2,39.8\r';
  const res = parseSerialLine(line);
  assert.equal(res.type, 'STS');
  assert.equal(res.utcIso, null);
  assert.equal(res.utcMs, null);
  assert.equal(res.fix, false);
  assert.equal(res.ageSec, null);
  assert.equal(res.cnrDb, 4.2);
});

test('encodes and decodes on-air FRM hex with TZ/TZC/LS/SK fields', () => {
  const unixSec = Math.floor(Date.parse('2026-07-15T14:30:00Z') / 1000);
  const hex = buildDemoFrameHex(unixSec, { tz: 2, ls: 1, lss: 0, tzc: 1, sk: 3 });
  assert.equal(hex.length, 24);
  assert.equal(hex.slice(0, 6), '555560');

  const fields = decodeOnAirFrameHex(hex);
  assert.ok(fields);
  assert.equal(fields.unixSec, unixSec);
  assert.equal(fields.tz, 2); // CEST UTC+2
  assert.equal(fields.ls, 1);
  assert.equal(fields.lss, 0);
  assert.equal(fields.tzc, 1);
  assert.equal(fields.sk, 3);
});

test('parses FRM accepted (OK_RS) and rejected (BAD_CRC / OTHER1F) lines', () => {
  const unixSec = Math.floor(Date.parse('2026-12-01T11:22:30Z') / 1000);
  const hex = buildDemoFrameHex(unixSec, { tz: 1, ls: 0, lss: 0, tzc: 0, sk: 0 });
  const okLine = `FRM,48291000,${hex},OK_RS,1,-22.4,C,2026-12-01T11:22:30Z`;
  const ok = parseSerialLine(okLine);
  assert.equal(ok.type, 'FRM');
  assert.equal(ok.accepted, true);
  assert.equal(ok.status, 'OK_RS');
  assert.equal(ok.rsNerr, 1);
  assert.equal(ok.dDeg, -22.4);
  assert.equal(ok.detector, 'C');
  assert.equal(ok.fields.tz, 1);

  const badLine = 'FRM,51291000,555560000000000000000000,BAD_CRC,0,21.0,D,-';
  const bad = parseSerialLine(badLine);
  assert.equal(bad.type, 'FRM');
  assert.equal(bad.accepted, false);
  assert.equal(bad.status, 'BAD_CRC');
  assert.equal(bad.fields, null);
});

test('parses EVT lines (FIX on, FIX off, STEP, adc fs, warnings)', () => {
  assert.equal(parseSerialLine('EVT,FIX on').kind, 'fix_on');
  assert.equal(parseSerialLine('EVT,FIX off').kind, 'fix_off');
  assert.equal(parseSerialLine('EVT,STEP').kind, 'step');
  assert.equal(parseSerialLine('EVT,LEAP insert').kind, 'leap_insert');
  assert.equal(parseSerialLine('EVT,adc fs 40000.0 Hz').kind, 'info');
  assert.equal(parseSerialLine('EVT,adc drops 3').kind, 'warn');
});

test('parses $GPRMC and $GPZDA with checksum verification', () => {
  // Compute real checksum for firmware-format $GPRMC
  const body = 'GPRMC,112233,A,5214.5098,N,02100.0504,E,0.00,000.0,011226,,E,A';
  let xor = 0;
  for (let i = 0; i < body.length; i += 1) xor ^= body.charCodeAt(i);
  const sentence = `$${body}*${xor.toString(16).toUpperCase().padStart(2, '0')}`;

  assert.equal(verifyNmeaChecksum(sentence), true);
  const rmc = parseSerialLine(sentence);
  assert.equal(rmc.type, 'NMEA_RMC');
  assert.equal(rmc.valid, true);
  assert.equal(rmc.utcIso, '2026-12-01T11:22:33Z');

  // Bad checksum falls back to RAW
  const bad = parseSerialLine(`$${body}*00`);
  assert.equal(bad.type, 'RAW');

  // $GPZDA
  const zdaBody = 'GPZDA,112234.00,01,12,2026,01,00';
  let zxor = 0;
  for (let i = 0; i < zdaBody.length; i += 1) zxor ^= zdaBody.charCodeAt(i);
  const zda = parseSerialLine(`$${zdaBody}*${zxor.toString(16).toUpperCase().padStart(2, '0')}`);
  assert.equal(zda.type, 'NMEA_ZDA');
  assert.equal(zda.utcIso, '2026-12-01T11:22:34Z');
});

test('parses ESP-IDF log lines', () => {
  const res = parseSerialLine('I (312) eczas: ADC1 ch0 GPIO1 40 kHz frame 400');
  assert.equal(res.type, 'ESP_LOG');
  assert.equal(res.level, 'I');
  assert.equal(res.tag, 'eczas');
});

test('parses CFG lines for narrowband time and wideband radio modes', () => {
  const cfgTime = parseSerialLine('CFG mode=time audio_pin=1 audio_usb=0 dnr=0 lo_hz=225989');
  assert.equal(cfgTime.type, 'CFG');
  assert.equal(cfgTime.mode, 'time');
  assert.equal(cfgTime.audioPin, true);
  assert.equal(cfgTime.audioUsb, false);
  assert.equal(cfgTime.dnr, false);
  assert.equal(cfgTime.loHz, 225989);

  const cfgRadio = parseSerialLine('CFG mode=radio audio_pin=0 audio_usb=1 dnr=1 lo_hz=215054\r');
  assert.equal(cfgRadio.type, 'CFG');
  assert.equal(cfgRadio.mode, 'radio');
  assert.equal(cfgRadio.audioPin, false);
  assert.equal(cfgRadio.audioUsb, true);
  assert.equal(cfgRadio.dnr, true);
  assert.equal(cfgRadio.loHz, 215054);

  const badCfg = parseSerialLine('CFG mode=invalid');
  assert.equal(badCfg.type, 'RAW');
});

test('decodes ITU-T G.711 u-law samples accurately', () => {
  // 0xFF = +0, 0x7F = -0
  assert.equal(ulawDecodeSample(0xff), 0);
  assert.equal(ulawDecodeSample(0x7f), 0);
  // Full-scale positive (0x80) and negative (0x00)
  const posMax = ulawDecodeSample(0x80);
  const negMax = ulawDecodeSample(0x00);
  assert.equal(posMax, 32124);
  assert.equal(negMax, -32124);
  // Mid-scale symmetry (0x00..0x7E mirror 0x80..0xFE; 0x7F/0xFF are both 0)
  for (let code = 0; code < 127; code += 1) {
    assert.equal(ulawDecodeSample(code), -ulawDecodeSample(code | 0x80));
  }
});

test('decodes AUD <base64> 8 kHz u-law audio frames cleanly', () => {
  const ulawBytes = new Uint8Array(160);
  for (let i = 0; i < 160; i += 1) {
    // Alternate full-scale positive (0x80), silence (0xFF), full-scale negative (0x00)
    ulawBytes[i] = i % 3 === 0 ? 0x80 : i % 3 === 1 ? 0xff : 0x00;
  }
  const b64 = Buffer.from(ulawBytes).toString('base64');

  const decodedBytes = decodeBase64Bytes(b64);
  assert.equal(decodedBytes.length, 160);
  assert.deepEqual(Array.from(decodedBytes), Array.from(ulawBytes));

  const pcm = decodeUlawBase64ToFloat32(b64);
  assert.equal(pcm.length, 160);
  assert.ok(pcm[0] > 0.97 && pcm[0] <= 1.0);
  assert.equal(pcm[1], 0);
  assert.ok(pcm[2] < -0.97 && pcm[2] >= -1.0);

  const parsed = parseSerialLine(`AUD ${b64}`);
  assert.equal(parsed.type, 'AUD');
  assert.equal(parsed.sampleRate, 8000);
  assert.equal(parsed.sampleCount, 160);
  assert.equal(parsed.pcm.length, 160);

  // Empty/invalid AUD line falls back to RAW
  assert.equal(parseSerialLine('AUD ').type, 'RAW');
  assert.equal(parseSerialLine('AUD !!!').type, 'RAW');
});

test('parses NET lines for Wi-Fi / Web Radio / NTP server status', () => {
  const off = parseSerialLine('NET state=off ip=0.0.0.0 rssi=0 tx_dbm=11 ntp=0 ssid=-');
  assert.equal(off.type, 'NET');
  assert.equal(off.state, 'off');
  assert.equal(off.ip, '0.0.0.0');
  assert.equal(off.rssi, 0);
  assert.equal(off.txDbm, 11);
  assert.equal(off.ntp, false);
  assert.equal(off.ssid, '');

  const ap = parseSerialLine('NET state=ap ip=192.168.4.1 rssi=0 tx_dbm=11 ntp=1 ssid=eCzas-225kHz');
  assert.equal(ap.type, 'NET');
  assert.equal(ap.state, 'ap');
  assert.equal(ap.ip, '192.168.4.1');
  assert.equal(ap.ntp, true);
  assert.equal(ap.ssid, 'eCzas-225kHz');

  const sta = parseSerialLine('NET state=connected ip=192.168.1.42 rssi=-54 tx_dbm=11 ntp=1 ssid=Domowa Siec 2.4G\r');
  assert.equal(sta.type, 'NET');
  assert.equal(sta.state, 'connected');
  assert.equal(sta.ip, '192.168.1.42');
  assert.equal(sta.rssi, -54);
  assert.equal(sta.txDbm, 11);
  assert.equal(sta.ntp, true);
  assert.equal(sta.ssid, 'Domowa Siec 2.4G');

  // Invalid NET state or missing fields fall back to RAW
  assert.equal(parseSerialLine('NET state=bogus ip=1.2.3.4 rssi=-50 tx_dbm=11 ntp=1 ssid=x').type, 'RAW');
  assert.equal(parseSerialLine('NET state=connected ip=1.2.3.4').type, 'RAW');
});
