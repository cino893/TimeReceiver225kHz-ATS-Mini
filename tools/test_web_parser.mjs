import test from 'node:test';
import assert from 'node:assert/strict';

import {
  parseSerialLine,
  decodeOnAirFrameHex,
  buildDemoFrameHex,
  verifyNmeaChecksum,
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
