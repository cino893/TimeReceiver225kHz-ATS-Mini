import fs from 'node:fs';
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
  parseAtsLine,
  crc32Bytes,
  parseSsbPatchFile,
  buildSsbPatchCommands,
  buildUsbAudioToggleCommands,
  diagnoseSsbPatchFile,
  buildUsbModeCommand,
  USB_MODE_TOKENS,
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

test('parses ATS lines for ATS-Mini V4 radio, battery, panel, and ADC2 status', () => {
  const line = 'ATS mode=eczas freq=224 bfo=11 rssi=42 snr=18 vol=42 spk=1 vbat=4080 pct=89 patch=1 panel=ST7789 adc=34 wifi_pause=0';
  const ats = parseSerialLine(line);
  assert.equal(ats.type, 'ATS');
  assert.equal(ats.mode, 'eczas');
  assert.equal(ats.freqKhz, 224);
  assert.equal(ats.bfoHz, 11);
  assert.equal(ats.rssi, 42);
  assert.equal(ats.snr, 18);
  assert.equal(ats.vol, 42);
  assert.equal(ats.spk, true);
  assert.equal(ats.vbatMv, 4080);
  assert.equal(ats.battPct, 89);
  assert.equal(ats.patchLoaded, true);
  assert.equal(ats.panel, 'ST7789');
  assert.equal(ats.adcRmsPct, 34);
  assert.equal(ats.wifiPaused, false);

  const amLine = 'ATS mode=am freq=225 bfo=0 rssi=55 snr=24 vol=30 spk=0 bl=80 rot=180 vbat=4950 pct=100 usb=1 adc=0 si4732=1 patch=0 wifi_pause=1 wifi=1 dnr=1 aud=1 view=eczas panel=GC9307';
  const am = parseAtsLine(amLine);
  assert.equal(am.mode, 'am');
  assert.equal(am.spk, false);
  assert.equal(am.patchLoaded, false);
  assert.equal(am.panel, 'GC9307');
  assert.equal(am.wifiPaused, true);
  assert.equal(am.wifiOn, true);
  assert.equal(am.dnrOn, true);
  assert.equal(am.usbAudioOn, true);
  assert.equal(am.view, 'eczas');
  assert.equal(am.backlightPct, 80);
  assert.equal(am.rotDeg, 180);
  assert.equal(ats.rotDeg, null);
  assert.equal(ats.syncWindow, false);
  assert.equal(ats.syncRemS, 0);

  // ATS-Mini V4 hourly xx:57 time-listen window (Wi-Fi paused, ADC2/IO11 listening)
  const win = parseAtsLine('ATS mode=eczas freq=224 bfo=-11 rssi=48 snr=22 vol=45 spk=0 bl=80 rot=0 vbat=3950 pct=76 usb=0 adc=55 si4732=1 patch=1 wifi_pause=0 wifi=1 dnr=0 aud=0 view=clock panel=ST7789 sync_win=1 sync_rem=165');
  assert.equal(win.syncWindow, true);
  assert.equal(win.syncRemS, 165);
  assert.equal(win.wifiOn, true);
  assert.equal(win.wifiPaused, false);

  assert.equal(parseSerialLine('ATS mode=bad freq=225').type, 'RAW');
});

test('parses NET host= (DHCP hostname eczas-ats-mini-serwer) before the free-form ssid', () => {
  const ap = parseSerialLine('NET state=ap ip=192.168.4.1 rssi=0 tx_dbm=11 ntp=1 host=eczas-ats-mini-serwer ssid=eczas-ats-mini-serwer');
  assert.equal(ap.type, 'NET');
  assert.equal(ap.host, 'eczas-ats-mini-serwer');
  assert.equal(ap.ssid, 'eczas-ats-mini-serwer');
  const sta = parseSerialLine('NET state=connected ip=192.168.1.42 rssi=-54 tx_dbm=11 ntp=1 host=eczas-225khz-serwer ssid=Domowa Siec host=x');
  assert.equal(sta.host, 'eczas-225khz-serwer');
  assert.equal(sta.ssid, 'Domowa Siec host=x');
  assert.equal(parseSerialLine('NET state=off ip=0.0.0.0 rssi=0 tx_dbm=11 ntp=0 ssid=-').host, '');
});

test('validates client-side SSB patch files (C header & raw binary) and builds serial commands', () => {
  // IEEE CRC-32 standard test vector "123456789" -> 0xCBF43926
  const vec = new TextEncoder().encode('123456789');
  assert.equal(crc32Bytes(vec), 0xcbf43926);

  // Synthetic 16-byte valid SI4732 patch structure (zero proprietary content!)
  const headerText = `
    /* synthetic unit-test patch */
    const uint8_t ssb_patch_content[] = {
      0x15, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06,
      0x16, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x11
    };
  `;
  const parsed = parseSsbPatchFile(headerText);
  assert.ok(parsed);
  assert.equal(parsed.length, 16);
  assert.equal(parsed.bytes[0], 0x15);
  assert.equal(parsed.bytes[8], 0x16);
  assert.equal(parsed.crc32Hex.length, 8);

  const cmds = buildSsbPatchCommands(parsed, 8);
  assert.equal(cmds.length, 4);
  assert.equal(cmds[0], `PATCH BEGIN 16 ${parsed.crc32Hex}`);
  assert.equal(cmds[1], 'PATCH DATA 1500010203040506');
  assert.equal(cmds[2], 'PATCH DATA 16AABBCCDDEEFF11');
  assert.equal(cmds[3], 'PATCH END');

  // Reject unaligned or wrong-opcode blobs
  assert.equal(parseSsbPatchFile(new Uint8Array([0x15, 0x00, 0x01])), null);
  assert.equal(parseSsbPatchFile(new Uint8Array([0x99, 0, 0, 0, 0, 0, 0, 0])), null);
});

test('site defaults to ATS-Mini V4 manifest and keeps XIAO manifest intact', () => {
  const html = fs.readFileSync(new URL('../site/index.html', import.meta.url), 'utf8');
  assert.ok(html.includes('manifest="./manifest-ats-mini.json"'));

  // Simulator must be reachable above the fold: topbar nav + flash controls
  const header = html.slice(html.indexOf('<header class="topbar">'), html.indexOf('</header>'));
  assert.match(header, /href="\.\/simulator\.html"[^>]*data-i18n="nav_simulator"/);
  assert.match(header, /data-nav-view="flash"/);
  assert.match(header, /data-nav-view="monitor"/);
  const flashCtlStart = html.indexOf('class="flash-controls"');
  const flashCtl = html.slice(flashCtlStart, html.indexOf('class="steps-strip"', flashCtlStart));
  assert.match(flashCtl, /<esp-web-install-button id="esp-install-btn"/);
  assert.match(flashCtl, /href="\.\/simulator\.html"[^>]*data-i18n="flash_simulator"/);
  assert.match(flashCtl, /id="btn-dl-bin"/);

  // Every element the app binds to must still exist exactly once
  const ids = [...html.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1]);
  assert.equal(new Set(ids).size, ids.length, 'duplicate element IDs in index.html');
  const appJs = fs.readFileSync(new URL('../site/app.js', import.meta.url), 'utf8');
  const bound = new Set([...appJs.matchAll(/\$\('([a-z0-9-]+)'\)/g)].map((m) => m[1]));
  const missing = [...bound].filter((id) => !ids.includes(id));
  assert.deepEqual(missing, [], `app.js references missing IDs: ${missing.join(', ')}`);

  // Details hidden by default: progressive disclosure keeps the flasher clean
  for (const id of ['ats-wiring-preview', 'cli-details', 'xiao-hw-details']) {
    assert.match(html, new RegExp(`<details id="${id}" class="disclosure[^"]*">`));
  }
  for (const tab of ['ats', 'audio', 'wifi', 'diag']) {
    assert.ok(html.includes(`id="mon-panel-${tab}"`));
    assert.ok(html.includes(`data-mon-tab="${tab}"`));
  }

  const atsManifest = JSON.parse(fs.readFileSync(new URL('../site/manifest-ats-mini.json', import.meta.url), 'utf8'));
  assert.equal(atsManifest.builds[0].chipFamily, 'ESP32-S3');
  assert.equal(atsManifest.builds[0].parts[0].path, './firmware/eczas-ats-mini-v4-merged.bin');

  const xiaoManifest = JSON.parse(fs.readFileSync(new URL('../site/manifest.json', import.meta.url), 'utf8'));
  assert.equal(xiaoManifest.builds[0].chipFamily, 'ESP32-S3');
  assert.equal(xiaoManifest.builds[0].parts[0].path, './firmware/eczas-xiao-esp32s3-merged.bin');
});

test('H1: USB Audio toggle never sends MODE RADIO on ATS-Mini V4, keeps XIAO behavior intact', () => {
  // ATS-Mini V4: only AUDIO USB ON / OFF (never MODE RADIO)
  assert.deepEqual(buildUsbAudioToggleCommands(true, true, 'time'), ['AUDIO USB ON']);
  assert.deepEqual(buildUsbAudioToggleCommands(true, false, 'time'), ['AUDIO USB OFF']);

  // XIAO ESP32-S3: switches to MODE RADIO if needed before AUDIO USB ON
  assert.deepEqual(buildUsbAudioToggleCommands(false, true, 'time'), ['MODE RADIO', 'AUDIO USB ON']);
  assert.deepEqual(buildUsbAudioToggleCommands(false, true, 'radio'), ['AUDIO USB ON']);
  assert.deepEqual(buildUsbAudioToggleCommands(false, false, 'radio'), ['AUDIO USB OFF']);
});

test('USB Plug & Play: status / switch / bootloader lines, CFG + ATS usb_mode', () => {
  const st = parseSerialLine('USB mode=radio_time pid=0x4004 vid=0x303A profile=UAC1+CDC-IAD cdc=1 uac=1 product="e-CzasPL 225kHz Radio+Czas"');
  assert.equal(st.type, 'USB');
  assert.deepEqual([st.mode, st.pid, st.vid, st.profile, st.cdc, st.uac, st.product],
    ['radio_time', 0x4004, 0x303a, 'UAC1+CDC-IAD', true, true, 'e-CzasPL 225kHz Radio+Czas']);

  const auto = parseSerialLine('USB MODE TIME (auto after patch; rebooting)\r');
  assert.deepEqual([auto.type, auto.mode, auto.rebooting, auto.autoAfterPatch, auto.already], ['USB_SWITCH', 'time', true, true, false]);
  const sw = parseSerialLine('USB MODE RADIO_TIME (rebooting; new USB PID 0x4004 UAC1+CDC-IAD)');
  assert.deepEqual([sw.mode, sw.rebooting, sw.autoAfterPatch], ['radio_time', true, false]);
  const radio = parseSerialLine('USB MODE RADIO (LCD menu; rebooting)');
  assert.equal(radio.mode, 'radio');
  assert.equal(parseSerialLine('USB MODE MONITOR (already active)').already, true);
  assert.equal(parseSerialLine('USB BOOTLOADER (rebooting into ROM USB download mode, USB JTAG/serial 303A:1001)').type, 'USB_BOOT');
  assert.equal(parseSerialLine('USB mode=bogus pid=0x4001 vid=0x303A profile=X cdc=1 uac=0').type, 'RAW');

  const cfg = parseSerialLine('CFG mode=time audio_pin=0 audio_usb=0 dnr=0 lo_hz=225989 usb_mode=time');
  assert.equal(cfg.usbMode, 'time');
  assert.equal(parseSerialLine('CFG mode=time audio_pin=0 audio_usb=0 dnr=0 lo_hz=225989').usbMode, null, 'older firmware');
  const ats = parseAtsLine('ATS mode=eczas freq=224 bfo=-11 rssi=40 snr=20 vol=45 spk=0 bl=80 rot=0 vbat=3950 pct=76 usb=0 adc=55 si4732=1 patch=1 wifi_pause=0 wifi=0 dnr=0 aud=0 view=clock panel=ST7789 sync_win=0 sync_rem=0 usb_mode=radio');
  assert.equal(ats.usbMode, 'radio');

  assert.deepEqual(USB_MODE_TOKENS.map(buildUsbModeCommand),
    ['USB MODE MONITOR', 'USB MODE TIME', 'USB MODE RADIO', 'USB MODE RADIO_TIME']);
  assert.equal(buildUsbModeCommand('nope'), null);
});

test('SSB patch diagnostics: friendly errors for HTML pages, compressed patches and wrong files', () => {
  const rows = [];
  for (let r = 0; r < 4; r += 1) {
    rows.push(`  ${r === 0 ? '0x15' : '0x16'}, 0x00, 0x0F, 0xE0, 0xF2, 0x73, 0x76, 0x2F,`);
  }
  const header = `/* patch_init.h (local copy) */\nconst uint8_t ssb_patch_content[] = {\n${rows.join('\n')}\n};\n`;
  const ok = diagnoseSsbPatchFile(header, 'patch_init.h');
  assert.equal(ok.ok, true);
  assert.equal(ok.info.length, 32);

  const bin = new Uint8Array([0x15, 0, 0, 0, 0, 0, 0, 0, 0x16, 1, 2, 3, 4, 5, 6, 7]);
  assert.equal(diagnoseSsbPatchFile(bin, 'patch.bin').ok, true);

  assert.equal(diagnoseSsbPatchFile('<!DOCTYPE html><html lang="en"><head><title>SI4735/src/patch_init.h at master</title>', 'patch_init.h').code, 'html');
  const htmlBin = new TextEncoder().encode('\n  <!DOCTYPE html>\n<html data-color-mode="auto">...');
  assert.equal(diagnoseSsbPatchFile(htmlBin, 'patch_full.bin').code, 'html');

  const compressed = '/* Compression strategy */\nconst uint16_t cmd_0x15[] = {0, 34, 99};\nconst uint8_t ssb_patch_content[] = {0x00, 0x03, 0x74, 0x0B, 0xD4, 0x84, 0x60};';
  assert.equal(diagnoseSsbPatchFile(compressed, 'patch_ssb_compressed.h').code, 'compressed');
  assert.equal(diagnoseSsbPatchFile(header, 'patch_ssb_compressed.h').code, 'compressed', 'file name gives it away');
  assert.equal(diagnoseSsbPatchFile('const uint8_t x[] = {0x01, 0x02, 0x03};', 'notes.h').code, 'compressed', 'not 0x15/0x16 blocks');
  assert.equal(diagnoseSsbPatchFile('   \n', 'patch_init.h').code, 'empty');
  assert.equal(diagnoseSsbPatchFile(new Uint8Array(0), 'x.bin').code, 'empty');
  const huge = new Uint8Array(16392);
  for (let i = 0; i < huge.length; i += 8) huge[i] = 0x16;
  assert.equal(diagnoseSsbPatchFile(huge, 'big.bin').code, 'too_large');
});

test('Web Flasher & Monitor expose the USB mode selector, BOOT button and simplified SSB patch step in Flash tab (PL + EN)', () => {
  const html = fs.readFileSync(new URL('../site/index.html', import.meta.url), 'utf8');
  const app = fs.readFileSync(new URL('../site/app.js', import.meta.url), 'utf8');
  for (const tok of USB_MODE_TOKENS) assert.ok(html.includes(`data-usb-mode="${tok}"`), tok);
  for (const id of ['mon-tab-usb', 'mon-panel-usb', 'btn-usb-boot', 'ats-patch-flow', 'btn-patch-download', 'btn-patch-connect', 'patch-dropzone', 'inp-ssb-patch']) {
    assert.ok(html.includes(`id="${id}"`), id);
  }
  const flashIdx = html.indexOf('id="view-flash"');
  const patchIdx = html.indexOf('id="ats-patch-flow"');
  const monitorIdx = html.indexOf('id="view-monitor"');
  assert.ok(flashIdx >= 0 && patchIdx > flashIdx && patchIdx < monitorIdx, 'SSB patch section lives inside #view-flash');
  const rawPatchUrl = 'https://raw.githubusercontent.com/pu2clr/SI4735/700ca41a033bb93f5f9c4cca68d2746d627c8e8a/src/patch_full.h';
  assert.ok(html.includes(rawPatchUrl), 'direct raw patch_full.h download link');
  for (const key of [
    'tab_usb',
    'usb_title',
    'ats_patch_required_badge',
    'ats_patch_required_desc',
    'ats_patch_dl_btn',
    'ats_patch_err_html',
    'ats_patch_err_compressed',
    'ats_patch_auto_time',
  ]) {
    assert.ok((app.match(new RegExp(`\\b${key}:`, 'g')) || []).length >= 2, `${key} in PL and EN`);
  }
  assert.ok(!/fetch\([^)]*patch/i.test(app), 'never downloads a patch blob');
});

test('every data-i18n / data-i18n-attr key in index.html exists in both PL and EN', () => {
  const html = fs.readFileSync(new URL('../site/index.html', import.meta.url), 'utf8');
  const app = fs.readFileSync(new URL('../site/app.js', import.meta.url), 'utf8');
  const start = app.indexOf('const I18N = {');
  const end = app.indexOf('\n};', start) + 3;
  const I18N = new Function(app.slice(start, end).replace('const I18N =', 'return '))();
  const keys = [
    ...[...html.matchAll(/data-i18n="([^"]+)"/g)].map((m) => m[1]),
    ...[...html.matchAll(/data-i18n-attr="([^"]+)"/g)].flatMap((m) => m[1].split(';').map((p) => p.split(':')[1].trim())),
  ];
  assert.ok(keys.length > 100);
  for (const key of keys) {
    assert.ok(key in I18N.pl, `${key} missing in I18N.pl`);
    assert.ok(key in I18N.en, `${key} missing in I18N.en`);
  }
  assert.deepEqual(Object.keys(I18N.en).sort(), Object.keys(I18N.pl).sort(), 'PL/EN key parity');
});
