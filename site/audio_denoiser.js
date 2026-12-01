/**
 * Eksperymentalny tor odsłuchu i odszumiania Web Audio API (100% po stronie przeglądarki).
 *
 * - 0% obciążenia CPU Seeed Studio XIAO ESP32-S3 (zero wpływu na pętlę fazy 225 kHz).
 * - Dwa niezależne przełączniki, domyślnie oba WYŁĄCZONE (checked = false):
 *     1. DSP (DNR): filtr pasmowy mowy 300–3100 Hz + Auto-Notch (100 Hz, 989 Hz, 4,2 kHz)
 *        + delikatna kompresja/kształtowanie pasma.
 *     2. AI mowy (eksperymentalne): lekka bramka aktywności mowy w dziedzinie widmowej
 *        (AnalyserNode + dynamiczne tłumienie szumu między sylabami i poza pasmem formantów).
 * - Wbudowany generator „Demo szumu 225 kHz” pozwala od razu usłyszeć działanie obu przełączników.
 */

function createNoisy225kHzBuffer(audioCtx) {
  const sampleRate = audioCtx.sampleRate;
  const durationSec = 4.0;
  const length = Math.floor(sampleRate * durationSec);
  const buffer = audioCtx.createBuffer(1, length, sampleRate);
  const data = buffer.getChannelData(0);

  // Deterministyczny PRNG (xorshift32) dla powtarzalnego szumu atmosferycznego
  let seed = 0x225e1a5;
  const nextRand = () => {
    seed ^= seed << 13;
    seed ^= seed >>> 17;
    seed ^= seed << 5;
    return ((seed >>> 0) / 0xffffffff) * 2 - 1;
  };

  // Prosty 1-biegunowy filtr do uzyskania różowego szumu fal długich
  let pink = 0;
  for (let i = 0; i < length; i += 1) {
    const t = i / sampleRate;
    const white = nextRand();
    pink = 0.94 * pink + 0.06 * white;

    // Symulowane sylaby mowy (z wyraźnymi przerwami na usłyszenie szumu tła)
    const syllablePhase = (t % 1.0);
    let voiceEnv = 0;
    if (syllablePhase > 0.12 && syllablePhase < 0.42) {
      voiceEnv = Math.sin(((syllablePhase - 0.12) / 0.30) * Math.PI);
    } else if (syllablePhase > 0.50 && syllablePhase < 0.78) {
      voiceEnv = 0.85 * Math.sin(((syllablePhase - 0.50) / 0.28) * Math.PI);
    }

    const f0 = 155 + 22 * Math.sin(2 * Math.PI * 0.5 * t);
    const speech =
      voiceEnv *
      (0.24 * Math.sin(2 * Math.PI * f0 * t) +
        0.22 * Math.sin(2 * Math.PI * (f0 * 3.4) * t) +
        0.16 * Math.sin(2 * Math.PI * (f0 * 7.8) * t) +
        0.09 * Math.sin(2 * Math.PI * (f0 * 11.5) * t));

    // Szum atmosferyczny 225 kHz + brum 100 Hz + gwizd IF 989 Hz + pisk przetwornicy 4,2 kHz
    const atmosNoise = 0.14 * white + 0.22 * pink;
    const mainsHum = 0.11 * Math.sin(2 * Math.PI * 100 * t);
    const ifWhistle = 0.09 * Math.sin(2 * Math.PI * 989 * t);
    const smpsWhine = 0.07 * Math.sin(2 * Math.PI * 4200 * t);

    data[i] = Math.max(-0.95, Math.min(0.95, speech + atmosNoise + mainsHum + ifWhistle + smpsWhine));
  }
  return buffer;
}

export function createAudioMonitor({ onStateChange } = {}) {
  let ctx = null;
  let running = false;
  let mode = 'idle'; // 'idle' | 'demo' | 'live'
  let dspEnabled = false;
  let aiEnabled = false;
  let aiTimer = null;
  let nextPlayTime = 0;

  // Węzły grafu audio
  let inputBus = null;
  let demoSource = null;
  let dspBypassGain = null;
  let dspWetGain = null;
  let aiBypassGain = null;
  let aiWetGain = null;
  let aiGateGain = null;
  let aiAnalyser = null;
  let aiFreqBuf = null;
  let masterGain = null;

  function notify() {
    if (typeof onStateChange === 'function') {
      onStateChange({ running, mode, dspEnabled, aiEnabled });
    }
  }

  function applyRouting() {
    if (!ctx || !running) return;
    const now = ctx.currentTime;
    const tau = 0.025;

    dspBypassGain.gain.setTargetAtTime(dspEnabled ? 0.0 : 1.0, now, tau);
    dspWetGain.gain.setTargetAtTime(dspEnabled ? 1.0 : 0.0, now, tau);

    aiBypassGain.gain.setTargetAtTime(aiEnabled ? 0.0 : 1.0, now, tau);
    aiWetGain.gain.setTargetAtTime(aiEnabled ? 1.0 : 0.0, now, tau);
    if (!aiEnabled) {
      aiGateGain.gain.setTargetAtTime(1.0, now, tau);
    }
  }

  function stepAiDenoiser() {
    if (!ctx || !running || !aiEnabled || !aiAnalyser || !aiFreqBuf) return;
    aiAnalyser.getByteFrequencyData(aiFreqBuf);

    const binHz = ctx.sampleRate / aiAnalyser.fftSize;
    let voiceSum = 0;
    let voiceCount = 0;
    let noiseSum = 0;
    let noiseCount = 0;

    for (let i = 1; i < aiFreqBuf.length; i += 1) {
      const hz = i * binHz;
      const val = aiFreqBuf[i];
      if (hz >= 300 && hz <= 2500) {
        voiceSum += val;
        voiceCount += 1;
      } else if (hz > 3200 && hz <= 7500) {
        noiseSum += val;
        noiseCount += 1;
      }
    }

    const voiceAvg = voiceCount > 0 ? voiceSum / voiceCount : 0;
    const noiseAvg = noiseCount > 0 ? noiseSum / noiseCount : 1;
    // Prosta metryka aktywności mowy: stosunek pasma formantów do pasma syku + próg bezwzględny
    const ratio = voiceAvg / (noiseAvg + 8);
    const speechProb = Math.max(0, Math.min(1, (ratio - 1.35) / 1.4));
    // Między sylabami silnie tłumimy szum (do ~0.12 = -18 dB), na mowie otwieramy tor do 1.05
    const targetGain = 0.12 + 0.93 * speechProb;
    aiGateGain.gain.setTargetAtTime(targetGain, ctx.currentTime, 0.03);
  }

  async function ensureGraph() {
    if (ctx && inputBus) {
      if (ctx.state === 'suspended') {
        await ctx.resume();
      }
      return;
    }
    const AudioCtx = window.AudioContext || window.webkitAudioContext;
    if (!AudioCtx) {
      throw new Error('Web Audio API is not supported in this browser');
    }

    ctx = new AudioCtx();
    if (ctx.state === 'suspended') {
      await ctx.resume();
    }

    inputBus = ctx.createGain();
    inputBus.gain.value = 1.0;

    // --- Stopień 1: DSP (DNR: pasmo mowy + Auto-Notch + redukcja szumu) ---
    dspBypassGain = ctx.createGain();
    dspWetGain = ctx.createGain();
    const stage1Out = ctx.createGain();

    const hp = ctx.createBiquadFilter();
    hp.type = 'highpass';
    hp.frequency.value = 300;
    hp.Q.value = 0.8;

    const lp = ctx.createBiquadFilter();
    lp.type = 'lowpass';
    lp.frequency.value = 3100;
    lp.Q.value = 0.8;

    const notch100 = ctx.createBiquadFilter();
    notch100.type = 'notch';
    notch100.frequency.value = 100;
    notch100.Q.value = 12;

    const notch989 = ctx.createBiquadFilter();
    notch989.type = 'notch';
    notch989.frequency.value = 989;
    notch989.Q.value = 18;

    const notch4200 = ctx.createBiquadFilter();
    notch4200.type = 'notch';
    notch4200.frequency.value = 4200;
    notch4200.Q.value = 12;

    const presence = ctx.createBiquadFilter();
    presence.type = 'peaking';
    presence.frequency.value = 1400;
    presence.Q.value = 1.2;
    presence.gain.value = 2.5;

    const comp = ctx.createDynamicsCompressor();
    comp.threshold.value = -24;
    comp.knee.value = 18;
    comp.ratio.value = 3.5;
    comp.attack.value = 0.01;
    comp.release.value = 0.15;

    inputBus.connect(dspBypassGain);
    dspBypassGain.connect(stage1Out);

    inputBus.connect(hp);
    hp.connect(lp);
    lp.connect(notch100);
    notch100.connect(notch989);
    notch989.connect(notch4200);
    notch4200.connect(presence);
    presence.connect(comp);
    comp.connect(dspWetGain);
    dspWetGain.connect(stage1Out);

    // --- Stopień 2: Eksperymentalne odszumianie AI mowy (przeglądarkowe) ---
    aiBypassGain = ctx.createGain();
    aiWetGain = ctx.createGain();
    aiGateGain = ctx.createGain();
    aiGateGain.gain.value = 1.0;

    aiAnalyser = ctx.createAnalyser();
    aiAnalyser.fftSize = 512;
    aiAnalyser.smoothingTimeConstant = 0.5;
    aiFreqBuf = new Uint8Array(aiAnalyser.frequencyBinCount);

    const aiHp = ctx.createBiquadFilter();
    aiHp.type = 'highpass';
    aiHp.frequency.value = 280;
    aiHp.Q.value = 1.1;

    const aiLp = ctx.createBiquadFilter();
    aiLp.type = 'lowpass';
    aiLp.frequency.value = 2600;
    aiLp.Q.value = 1.1;

    const aiHissCut = ctx.createBiquadFilter();
    aiHissCut.type = 'highshelf';
    aiHissCut.frequency.value = 2200;
    aiHissCut.gain.value = -9;

    masterGain = ctx.createGain();
    masterGain.gain.value = 0.45;

    stage1Out.connect(aiAnalyser);
    stage1Out.connect(aiBypassGain);
    aiBypassGain.connect(masterGain);

    stage1Out.connect(aiHp);
    aiHp.connect(aiLp);
    aiLp.connect(aiHissCut);
    aiHissCut.connect(aiGateGain);
    aiGateGain.connect(aiWetGain);
    aiWetGain.connect(masterGain);

    masterGain.connect(ctx.destination);

    if (aiTimer === null) {
      aiTimer = window.setInterval(stepAiDenoiser, 35);
    }
  }

  function stopDemoSource() {
    if (demoSource) {
      try {
        demoSource.stop();
      } catch {
        // już zatrzymane
      }
      demoSource.disconnect();
      demoSource = null;
    }
  }

  async function closeGraph() {
    if (aiTimer !== null) {
      window.clearInterval(aiTimer);
      aiTimer = null;
    }
    stopDemoSource();
    if (ctx) {
      try {
        await ctx.close();
      } catch {
        // ignoruj przy zamykaniu
      }
      ctx = null;
    }
    inputBus = null;
    running = false;
    mode = 'idle';
    nextPlayTime = 0;
    notify();
  }

  async function startDemo() {
    if (mode === 'demo' && running) return;
    await ensureGraph();
    stopDemoSource();
    demoSource = ctx.createBufferSource();
    demoSource.buffer = createNoisy225kHzBuffer(ctx);
    demoSource.loop = true;
    demoSource.connect(inputBus);
    running = true;
    mode = 'demo';
    applyRouting();
    demoSource.start(0);
    notify();
  }

  async function stopDemo() {
    if (mode === 'demo') {
      await closeGraph();
    }
  }

  async function startLive() {
    if (mode === 'live' && running) return;
    await ensureGraph();
    stopDemoSource();
    running = true;
    mode = 'live';
    nextPlayTime = ctx.currentTime + 0.08;
    applyRouting();
    notify();
  }

  async function stopLive() {
    if (mode === 'live') {
      await closeGraph();
    }
  }

  function pushLivePcm(pcmFloat32, sampleRate = 8000) {
    if (!ctx || !inputBus || mode !== 'live' || !running || !pcmFloat32 || pcmFloat32.length === 0) {
      return;
    }
    const buf = ctx.createBuffer(1, pcmFloat32.length, sampleRate);
    buf.getChannelData(0).set(pcmFloat32);

    const src = ctx.createBufferSource();
    src.buffer = buf;
    src.connect(inputBus);

    const now = ctx.currentTime;
    if (nextPlayTime < now + 0.015 || nextPlayTime > now + 0.35) {
      nextPlayTime = now + 0.06;
    }
    src.start(nextPlayTime);
    nextPlayTime += buf.duration;
  }

  function setDspEnabled(val) {
    dspEnabled = Boolean(val);
    applyRouting();
    notify();
  }

  function setAiEnabled(val) {
    aiEnabled = Boolean(val);
    applyRouting();
    notify();
  }

  return {
    startDemo,
    stopDemo,
    startLive,
    stopLive,
    pushLivePcm,
    setDspEnabled,
    setAiEnabled,
    getState: () => ({ running, mode, dspEnabled, aiEnabled }),
  };
}
