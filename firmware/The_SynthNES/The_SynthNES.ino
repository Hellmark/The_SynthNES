/*
  The_SynthNES — Raspberry Pi Pico 2 W (Arduino-Pico core)
  ---------------------------------------------------------------------------
  Emulates four channels of the NES 2A03 APU:
    Pulse 1 & 2 : 4 duty cycles, 4-bit volume + hardware envelope
    Triangle    : 32-step stepped triangle, no volume control (on/off only)
    Noise       : 15-bit LFSR, 16 rates, long ("hiss") and short ("metallic") modes
  Plus: real 11-bit timer pitch quantization, the NES nonlinear mixer, and the
  console's output filters (HP 90 Hz, HP 440 Hz, LP 14 kHz).

  Hardware (matches the board design):
    PCM5102A:  DIN -> GP20, BCK -> GP21, LCK -> GP22, SCK -> GND, VIN -> VSYS   (PCB rev 3)
    MIDI in:   H11L1 output -> GP19 (PIO UART receive), 1k pull-up to 3V3
    Pins were chosen to keep every trace away from the Pico 2 W antenna (BLE MIDI ready).
    USB:       USB MIDI device and USB sound input ("The_SynthNES"): play it from a computer and
               record it in a DAW (mono, 24-bit, 48 kHz). MIDI works alongside the MIDI jack.
    Bluetooth: sound out to headphones or a speaker (delayed ~150-200 ms, as Bluetooth is). To pair,
               put them in pairing mode and press BOOTSEL; it reconnects by itself after that.
               MIDI in over Bluetooth LE too: connect to "The_SynthNES" from a computer's or phone's
               Bluetooth MIDI settings. Works alongside the jack and USB.
    Knobs:     GP26 = Duty (pulses), GP27 = Envelope decay (pulses + noise),
               GP28 = Vibrato rate (pulses + triangle). Only read when USE_KNOBS is 1.

  MIDI channels:
    DUO_MODE 1 : ch 1 -> both pulses (2-note poly)      DUO_MODE 0 : ch 1 -> Pulse 1, ch 2 -> Pulse 2
    ch 3       : Triangle (mono, velocity ignored, like hardware)
    ch 4       : Noise. Notes 36-51 (C2-D#3) = long mode, rate 15 (lowest) .. 0 (highest)
                        Notes 52-67 (E3-G4)   = short mode, same order. Other notes wrap.
  MIDI CCs (per channel):
    CC1 / CC77 vibrato depth   CC70 duty (4 steps)   CC75 decay (top = sustain)
    CC76 vibrato rate          CC120 / CC123 all notes off   Pitch bend +/-2 semitones
    CC7 volume of that channel's voice(s), 127 (full) at power-on
  Master volume: the Universal SysEx message F0 7F <device> 04 01 <lsb> <msb> F7 (full at power-on).
  Output is 32-bit I2S, so turning either volume down costs no resolution.

  Board settings: Tools > Board > "Raspberry Pi Pico 2W", CPU speed 150 MHz,
                  Tools > USB Stack > "Adafruit TinyUSB" (needed for the USB sound input),
                  Tools > IP/Bluetooth Stack > "IPv4 + Bluetooth" (for Bluetooth audio and BLE MIDI;
                  with BT_AUDIO 0 and BLE_MIDI 0 it isn't needed).
  Core 0 handles MIDI (and knobs); core 1 does nothing but render audio.
*/

#include <Arduino.h>
#include <I2S.h>
#include <Adafruit_TinyUSB.h>
#include <math.h>
#include "usb_audio.h"
#include "bt_audio.h"
#include "ble_midi.h"

// ----------------------------------------------------------------- config
#define DUO_MODE        1
#ifndef USE_KNOBS
#define USE_KNOBS       0       // 0 = MIDI CC only (leave the knob pins unconnected), 1 = read the three pots
#endif
#ifndef SPEED_TEST
#define SPEED_TEST      0       // 1 = play all voices and report how busy core 1 is over USB serial
#endif
#define SAMPLE_RATE     48000
#define PIN_BCK         21      // LCK is automatically BCK + 1 = GP22
#define PIN_DIN         20
#define PIN_MIDI_RX     19      // not a hardware-UART RX pin, so a PIO UART receives MIDI
#define PIN_KNOB_DUTY   26
#define PIN_KNOB_DECAY  27
#define PIN_KNOB_VIBR   28
#define OUTPUT_GAIN     1.4f    // full NES mix peaks around 0.63; this keeps it below clipping

static const float CPU_CLOCK = 1789773.0f;            // NTSC 2A03
static const float APU_CLOCK = CPU_CLOCK / 2.0f;      // pulse and noise timers tick at half CPU rate
static const float APU_CYCLES_PER_SAMPLE = APU_CLOCK / SAMPLE_RATE;
static const int   SAMPLES_PER_QUARTER_FRAME = SAMPLE_RATE / 240;   // 200
static const int   DECAY_SUSTAIN = 16;                // decay setting meaning "hold volume"

enum { V_PULSE1 = 0, V_PULSE2 = 1, V_TRI = 2, V_NOISE = 3, NUM_VOICES = 4 };
enum { T_PULSES = -1, T_ALL = -3, T_NONE = -2 };      // setter targets besides a single voice

// --------------------------------------------- shared control (core 0 -> core 1)
struct VoiceCtl {
  volatile uint8_t  note;
  volatile uint8_t  velocity;
  volatile bool     gate;
  volatile uint32_t trigger;      // incremented on every note-on
  volatile float    bend;         // semitones
  volatile uint8_t  duty;         // 0..3 (pulses only)
  volatile uint8_t  decay;        // 0..15 envelope period, 16 = sustain (pulses + noise)
  volatile float    vibDepth;     // semitones (pulses + triangle)
  volatile float    vibRate;      // Hz
  volatile uint8_t  volume;       // CC7, 0..127
};
VoiceCtl ctl[NUM_VOICES];
volatile uint16_t masterVolume = 16383;   // Universal SysEx master volume, 0..16383

// ------------------------------------------------- audio-core state (core 1 only)
static const uint8_t DUTY_TABLE[4][8] = {
  {0, 1, 0, 0, 0, 0, 0, 0},   // 12.5 %
  {0, 1, 1, 0, 0, 0, 0, 0},   // 25 %
  {0, 1, 1, 1, 1, 0, 0, 0},   // 50 %
  {1, 0, 0, 1, 1, 1, 1, 1},   // 25 % negated (sounds like 75 %)
};

static const uint8_t TRI_TABLE[32] = {
  15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

// NTSC noise periods in CPU cycles; the timer runs on APU cycles, so these are halved at use
static const uint16_t NOISE_PERIODS[16] = {
  4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068
};

struct Envelope {
  bool    start = false;
  uint8_t divider = 0;
  uint8_t level = 0;
};

struct Pulse {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  note = 69;
  uint8_t  velLevel = 15;
  uint16_t period = 0;          // 11-bit timer reload value
  uint16_t timer = 0;
  uint8_t  seq = 0;
  Envelope env;
  float    vibPhase = 0.0f;
};

struct Triangle {
  uint32_t lastTrigger = 0;
  bool     active = false;
  uint8_t  note = 45;
  uint16_t period = 0;
  uint16_t timer = 0;
  uint8_t  seq = 0;
  float    vibPhase = 0.0f;
};

struct Noise {
  uint32_t lastTrigger = 0;
  bool     active = false;
  bool     shortMode = false;
  uint8_t  velLevel = 15;
  uint16_t period = 0;          // timer reload value, in APU cycles
  uint16_t timer = 0;
  uint16_t lfsr = 1;
  Envelope env;
};

Pulse    pulse[2];
Triangle tri;
Noise    noise;

I2S i2s(OUTPUT);
SerialPIO midiIn(NOPIN, PIN_MIDI_RX);   // receive-only PIO UART
Adafruit_USBD_MIDI usbMidi;

// ====================================================================== helpers
// divider = 16 for pulse, 32 for triangle
static uint16_t periodForPitch(float semisFromA4, float divider) {
  float freq = 440.0f * powf(2.0f, semisFromA4 / 12.0f);
  long p = lrintf(CPU_CLOCK / (divider * freq)) - 1;
  while (p > 2047) p = (p + 1) / 2 - 1;   // below hardware range: shift up an octave
  if (p < 0) p = 0;
  return (uint16_t)p;
}

static float vibratoSemis(int v, float phase) {
  return ctl[v].vibDepth * sinf(2.0f * (float)M_PI * phase);
}

static void updatePulsePitch(int v) {
  Pulse &p = pulse[v];
  p.period = periodForPitch((float)p.note - 69.0f + ctl[v].bend + vibratoSemis(v, p.vibPhase), 16.0f);
}

static void updateTrianglePitch() {
  tri.period = periodForPitch((float)tri.note - 69.0f + ctl[V_TRI].bend + vibratoSemis(V_TRI, tri.vibPhase), 32.0f);
}

static void clockEnvelope(Envelope &e, uint8_t decay) {
  uint8_t envPeriod = decay > 15 ? 15 : decay;
  if (e.start) {
    e.start = false;
    e.level = 15;
    e.divider = envPeriod;
  } else if (e.divider == 0) {
    e.divider = envPeriod;
    if (e.level > 0) e.level--;
  } else {
    e.divider--;
  }
}

static inline uint8_t envVolume(bool active, const Envelope &e, uint8_t velLevel, uint8_t decay) {
  if (!active) return 0;
  if (decay >= DECAY_SUSTAIN) return velLevel;
  return (uint8_t)((e.level * velLevel + 7) / 15);
}

static inline uint8_t velTo4bit(uint8_t vel) { return (uint8_t)((vel * 15 + 126) / 127); }

// volume controls follow the usual MIDI square law: half way is a quarter of the level (-12 dB)
static inline float volGain(uint8_t cc)        { float x = cc / 127.0f;   return x * x; }
static inline float masterGain(uint16_t vol)   { float x = vol / 16383.0f; return x * x; }

// NES nonlinear mixer (DMC = 0). Inputs are the 0..15 channel levels, here already scaled by CC7.
static inline float pulseMix(float p) { return p <= 0.0f ? 0.0f : 95.88f / (8128.0f / p + 100.0f); }
static inline float tndMix(float t, float n) {
  float d = t / 8227.0f + n / 12241.0f;
  return d <= 0.0f ? 0.0f : 159.79f / (1.0f / d + 100.0f);
}

#if SPEED_TEST
// core 1 fills these in once per second of audio, then bumps stReport
volatile uint32_t stAvg, stMax, stOver, stReport;   // cycles per sample (average, worst), samples over budget
volatile uint32_t stUnderruns;                      // times the audio buffer ran dry, since power-on
#endif
volatile uint32_t midiMessages = 0;

// ================================================================ core 1: audio
void setup1() {
  i2s.setBCLK(PIN_BCK);
  i2s.setDATA(PIN_DIN);
  i2s.setBitsPerSample(32);
  i2s.begin(SAMPLE_RATE);
}

static void pollNoteEvents() {
  for (int v = 0; v < 2; v++) {
    Pulse &p = pulse[v];
    uint32_t trig = ctl[v].trigger;
    if (trig != p.lastTrigger) {
      p.lastTrigger = trig;
      __sync_synchronize();
      p.note = ctl[v].note;
      p.velLevel = velTo4bit(ctl[v].velocity);
      p.active = true;
      p.env.start = true;
      p.seq = 0;                 // writing $4003 resets the sequencer: authentic click
      updatePulsePitch(v);
      p.timer = p.period;
    }
    if (!ctl[v].gate) p.active = false;
  }

  uint32_t trig = ctl[V_TRI].trigger;
  if (trig != tri.lastTrigger) {
    tri.lastTrigger = trig;
    __sync_synchronize();
    tri.note = ctl[V_TRI].note;
    tri.active = true;           // triangle keeps its phase between notes, like hardware
    updateTrianglePitch();
  }
  if (!ctl[V_TRI].gate) tri.active = false;   // sequencer halts and holds its level

  trig = ctl[V_NOISE].trigger;
  if (trig != noise.lastTrigger) {
    noise.lastTrigger = trig;
    __sync_synchronize();
    uint8_t slot = (uint8_t)((ctl[V_NOISE].note + 28) % 32);  // note 36 -> slot 0, wraps every 32
    noise.shortMode = slot >= 16;
    noise.period = NOISE_PERIODS[15 - (slot & 15)] / 2 - 1;              // higher note = faster; timer counts period + 1
    noise.velLevel = velTo4bit(ctl[V_NOISE].velocity);
    noise.active = true;
    noise.env.start = true;
  }
  if (!ctl[V_NOISE].gate) noise.active = false;
}

static int32_t renderSample() {
  static float    cycleAcc = 0.0f;
  static int      qfCounter = 0;
  static int      qfIndex = 0;
  // output filter state
  static float hp1x = 0, hp1y = 0, hp2x = 0, hp2y = 0, lpY = 0;
  static const float dt = 1.0f / SAMPLE_RATE;
  static const float rcHp1 = 1.0f / (2.0f * (float)M_PI * 90.0f);
  static const float rcHp2 = 1.0f / (2.0f * (float)M_PI * 440.0f);
  static const float rcLp  = 1.0f / (2.0f * (float)M_PI * 14000.0f);
  static const float aHp1 = rcHp1 / (rcHp1 + dt);
  static const float aHp2 = rcHp2 / (rcHp2 + dt);
  static const float bLp  = dt / (rcLp + dt);

  pollNoteEvents();

  // ---- frame sequencer: envelopes at 240 Hz, pitch/vibrato at 60 Hz
  if (++qfCounter >= SAMPLES_PER_QUARTER_FRAME) {
    qfCounter = 0;
    for (int v = 0; v < 2; v++) clockEnvelope(pulse[v].env, ctl[v].decay);
    clockEnvelope(noise.env, ctl[V_NOISE].decay);
    if (++qfIndex >= 4) {
      qfIndex = 0;
      for (int v = 0; v < 2; v++) {
        pulse[v].vibPhase += ctl[v].vibRate / 60.0f;
        if (pulse[v].vibPhase >= 1.0f) pulse[v].vibPhase -= 1.0f;
        updatePulsePitch(v);
      }
      tri.vibPhase += ctl[V_TRI].vibRate / 60.0f;
      if (tri.vibPhase >= 1.0f) tri.vibPhase -= 1.0f;
      updateTrianglePitch();
    }
  }

  // ---- per-sample channel settings
  uint8_t pvol[2], duty[2];
  for (int v = 0; v < 2; v++) {
    duty[v] = ctl[v].duty & 3;
    pvol[v] = (pulse[v].period >= 8) ? envVolume(pulse[v].active, pulse[v].env, pulse[v].velLevel, ctl[v].decay) : 0;
  }
  uint8_t nvol = envVolume(noise.active, noise.env, noise.velLevel, ctl[V_NOISE].decay);
  bool triRun = tri.active && tri.period >= 2;   // ultrasonic periods are muted, as drivers do
  uint8_t noiseTap = noise.shortMode ? 6 : 1;

  // ---- mixer outputs for this sample's levels, worked out again only when a level changes
  static float pmix[4];            // [pulse 2 high << 1 | pulse 1 high]
  static float tmix[2][16];        // [noise high][triangle step]
  static float pKey[2] = {-1.0f, -1.0f}, tKey = -1.0f, nKey = -1.0f;
  float pl[2];
  for (int v = 0; v < 2; v++) pl[v] = pvol[v] * volGain(ctl[v].volume);
  if (pl[0] != pKey[0] || pl[1] != pKey[1]) {
    pKey[0] = pl[0]; pKey[1] = pl[1];
    pmix[0] = 0.0f; pmix[1] = pulseMix(pl[0]); pmix[2] = pulseMix(pl[1]); pmix[3] = pulseMix(pl[0] + pl[1]);
  }
  float tg = volGain(ctl[V_TRI].volume);
  float nl = nvol * volGain(ctl[V_NOISE].volume);
  if (tg != tKey || nl != nKey) {
    bool triChanged = tg != tKey;
    tKey = tg; nKey = nl;
    for (int t = 0; t < 16; t++) {
      if (triChanged) tmix[0][t] = tndMix(t * tg, 0.0f);
      tmix[1][t] = tndMix(t * tg, nl);
    }
  }

  // ---- run the APU cycle-by-cycle and average (box filter = cheap anti-aliasing)
  cycleAcc += APU_CYCLES_PER_SAMPLE;
  int cycles = (int)cycleAcc;
  cycleAcc -= cycles;

  float sum = 0.0f;
  for (int c = 0; c < cycles; c++) {
    // pulses (APU clock)
    uint8_t pbits = 0;
    for (int v = 0; v < 2; v++) {
      Pulse &p = pulse[v];
      if (p.timer == 0) { p.timer = p.period; p.seq = (p.seq + 1) & 7; }
      else p.timer--;
      if (DUTY_TABLE[duty[v]][p.seq]) pbits |= (uint8_t)(1 << v);
    }
    // triangle (CPU clock = twice per APU cycle)
    for (int k = 0; k < 2; k++) {
      if (tri.timer == 0) { tri.timer = tri.period; if (triRun) tri.seq = (tri.seq + 1) & 31; }
      else tri.timer--;
    }
    // noise (APU clock)
    if (noise.timer == 0) {
      noise.timer = noise.period;
      uint16_t fb = (noise.lfsr ^ (noise.lfsr >> noiseTap)) & 1;
      noise.lfsr = (noise.lfsr >> 1) | (fb << 14);
    } else noise.timer--;
    uint8_t nhigh = (noise.lfsr & 1) ^ 1;

    sum += pmix[pbits] + tmix[nhigh][TRI_TABLE[tri.seq]];
  }
  float x = sum / (float)cycles;

  // ---- NES output filters
  float y1 = aHp1 * (hp1y + x - hp1x);   hp1x = x;  hp1y = y1;
  float y2 = aHp2 * (hp2y + y1 - hp2x);  hp2x = y1; hp2y = y2;
  lpY += bLp * (y2 - lpY);

  float s = lpY * OUTPUT_GAIN * masterGain(masterVolume);
  if (s > 1.0f) s = 1.0f;
  if (s < -1.0f) s = -1.0f;
  return (int32_t)lrintf(s * 8388607.0f) * 256;   // 24 bits, left-aligned in the 32-bit frame
}

void loop1() {
#if SPEED_TEST
  static uint32_t n = 0, worst = 0, over = 0;
  static uint64_t total = 0;
  uint32_t start = rp2040.getCycleCount();
  int32_t s = renderSample();
  uint32_t used = rp2040.getCycleCount() - start;
  total += used;
  if (used > worst) worst = used;
  if (used > (uint32_t)(F_CPU / SAMPLE_RATE)) over++;
  if (++n >= SAMPLE_RATE) {
    stAvg = (uint32_t)(total / n); stMax = worst; stOver = over;
    __sync_synchronize();
    stReport = stReport + 1;
    n = 0; worst = 0; over = 0; total = 0;
  }
#else
  int32_t s = renderSample();
#endif
  usbAudioPush(s);     // the USB sound input and Bluetooth get the same samples
  btAudioPush(s);
  i2s.write32(s, s);   // blocks until the DMA buffer has room
#if SPEED_TEST
  if (i2s.getUnderflow()) stUnderruns = stUnderruns + 1;
#endif
}

// ======================================================= core 0: MIDI + knobs
// target: a voice index, T_PULSES (both pulses) or T_ALL (every voice)
#define FOR_TARGET(t, body) \
  do { int lo = (t) >= 0 ? (t) : 0; \
       int hi = (t) >= 0 ? (t) : ((t) == T_PULSES ? 1 : NUM_VOICES - 1); \
       for (int i = lo; i <= hi; i++) { body; } } while (0)

static void setDuty(int t, uint8_t d)   { FOR_TARGET(t, ctl[i].duty = d); }
static void setDecay(int t, uint8_t d)  { FOR_TARGET(t, ctl[i].decay = d); }
static void setVibRate(int t, float r)  { FOR_TARGET(t, ctl[i].vibRate = r); }
static void setVibDepth(int t, float d) { FOR_TARGET(t, ctl[i].vibDepth = d); }
static void setBend(int t, float b)     { FOR_TARGET(t, ctl[i].bend = b); }
static void setVolume(int t, uint8_t v) { FOR_TARGET(t, ctl[i].volume = v); }

// ---- voice allocation
uint32_t voiceAge[2] = {0, 0};
uint32_t ageCounter = 0;

static void voiceOn(int v, uint8_t note, uint8_t vel) {
  ctl[v].note = note;
  ctl[v].velocity = vel;
  ctl[v].gate = true;
  __sync_synchronize();
  ctl[v].trigger = ctl[v].trigger + 1;   // publish last
  if (v < 2) voiceAge[v] = ++ageCounter;
}

static void voiceOff(int v) { ctl[v].gate = false; }

// which voice (or group) a MIDI channel controls
static int targetVoice(uint8_t ch) {
  switch (ch) {
#if DUO_MODE
    case 0: return T_PULSES;
#else
    case 0: return V_PULSE1;
    case 1: return V_PULSE2;
#endif
    case 2: return V_TRI;
    case 3: return V_NOISE;
    default: return T_NONE;
  }
}

static void noteOn(uint8_t ch, uint8_t note, uint8_t vel) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  if (t == T_PULSES) {
    int v = -1;
    for (int i = 0; i < 2; i++) if (!ctl[i].gate) { v = i; break; }
    if (v < 0) v = (voiceAge[0] <= voiceAge[1]) ? 0 : 1;   // steal the oldest
    voiceOn(v, note, vel);
  } else {
    voiceOn(t, note, vel);
  }
}

static void noteOff(uint8_t ch, uint8_t note) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  int lo = (t == T_PULSES) ? 0 : t, hi = (t == T_PULSES) ? 1 : t;
  for (int i = lo; i <= hi; i++) if (ctl[i].gate && ctl[i].note == note) voiceOff(i);
}

static void controlChange(uint8_t ch, uint8_t cc, uint8_t val) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  switch (cc) {
    case 7:  setVolume(t, val); break;
    case 1:  case 77: setVibDepth(t, val / 127.0f); break;            // up to 1 semitone
    case 70: setDuty(t, val >> 5); break;
    case 75: setDecay(t, (uint8_t)((val * 17) >> 7)); break;          // 0..16
    case 76: setVibRate(t, val * (12.0f / 127.0f)); break;            // 0..12 Hz
    case 120: case 123: FOR_TARGET(t, voiceOff(i)); break;            // this channel only
  }
}

static void pitchBend(uint8_t ch, uint8_t lsb, uint8_t msb) {
  int t = targetVoice(ch);
  if (t == T_NONE) return;
  int raw = ((int)msb << 7 | lsb) - 8192;
  setBend(t, raw * (2.0f / 8192.0f));
}

// ---- MIDI byte parser (running status, ignores realtime; of sysex only reads master volume),
//      one per input so the jack, USB and BLE can't mix up each other's half-received messages
struct MidiParser {
  uint8_t status = 0, data[2] = {0, 0}, count = 0;
  uint8_t sx[6];                 // the first sysex bytes after F0
  int8_t  sxLen = -1;            // -1 = not in a sysex; stops counting at 7 (too long to matter)
  void byte(uint8_t b);
  void sysexEnd();
};

// Universal Real Time master volume: F0 7F <device, any> 04 01 <lsb> <msb> F7
void MidiParser::sysexEnd() {
  if (sxLen == 6 && sx[0] == 0x7F && sx[2] == 0x04 && sx[3] == 0x01) {
    masterVolume = (uint16_t)(sx[4] | (sx[5] << 7));
    midiMessages = midiMessages + 1;
  }
  sxLen = -1;
}
MidiParser jackParser, usbParser, bleParser;

void MidiParser::byte(uint8_t b) {
  if (b >= 0xF8) return;                         // realtime: clock, start, stop...
  if (b == 0xF0) { status = 0; sxLen = 0; return; }
  if (b == 0xF7) { if (sxLen >= 0) sysexEnd(); return; }
  if (b >= 0xF0) { status = 0; sxLen = -1; return; }   // system common
  if (b & 0x80) { status = b; count = 0; sxLen = -1; return; }
  if (sxLen >= 0) {
    if (sxLen < 6) sx[sxLen] = b;
    if (sxLen < 7) sxLen++;
    return;
  }
  if (!status) return;

  data[count++] = b;
  uint8_t type = status & 0xF0, ch = status & 0x0F;
  uint8_t needed = (type == 0xC0 || type == 0xD0) ? 1 : 2;
  if (count < needed) return;
  count = 0;
  midiMessages = midiMessages + 1;

  switch (type) {
    case 0x90: if (data[1]) noteOn(ch, data[0], data[1]); else noteOff(ch, data[0]); break;
    case 0x80: noteOff(ch, data[0]); break;
    case 0xB0: controlChange(ch, data[0], data[1]); break;
    case 0xE0: pitchBend(ch, data[0], data[1]); break;
  }
}

#if USE_KNOBS
// ---- knobs: smoothed, and only take over from MIDI CC when actually moved
struct Knob {
  uint8_t pin;
  float   smooth;
  int     applied;
};
Knob knobs[3] = { {PIN_KNOB_DUTY, 0, -1000}, {PIN_KNOB_DECAY, 0, -1000}, {PIN_KNOB_VIBR, 0, -1000} };
static const int KNOB_MOVE_THRESHOLD = 40;     // out of 4095

static void applyKnob(int i, int value) {
  switch (i) {
    case 0: setDuty(T_PULSES, (uint8_t)(value >> 10)); break;           // 4 zones
    case 1: setDecay(T_ALL, (uint8_t)((value * 17) >> 12)); break;      // 0..16
    case 2: setVibRate(T_ALL, value * (12.0f / 4095.0f)); break;
  }
}

static void readKnobs() {
  for (int i = 0; i < 3; i++) {
    int raw = analogRead(knobs[i].pin);
    knobs[i].smooth += 0.15f * ((float)raw - knobs[i].smooth);
    int value = (int)knobs[i].smooth;
    if (abs(value - knobs[i].applied) > KNOB_MOVE_THRESHOLD) {
      knobs[i].applied = value;
      applyKnob(i, value);
    }
  }
}
#endif

#if SPEED_TEST
// hardest case: every voice at a high pitch, vibrato on, so no MIDI is needed
static void speedTestStart() {
  for (int v = 0; v < NUM_VOICES; v++) {
    ctl[v].decay = DECAY_SUSTAIN; ctl[v].vibDepth = 1.0f; ctl[v].vibRate = 12.0f;
  }
  voiceOn(V_PULSE1, 110, 127);
  voiceOn(V_PULSE2, 115, 127);
  voiceOn(V_TRI, 100, 127);
  voiceOn(V_NOISE, 51, 127);
}

static void speedTestReport() {
  static uint32_t seen = 0;
  uint32_t report = stReport;
  if (report == seen) return;
  seen = report;
  __sync_synchronize();
  const uint32_t budget = F_CPU / SAMPLE_RATE;
  Serial.printf("core 1 busy: average %lu%%, worst sample %lu%%, samples over budget %lu, buffer ran dry %lu times, MIDI messages %lu\n",
                (unsigned long)(stAvg * 100 / budget), (unsigned long)(stMax * 100 / budget), (unsigned long)stOver,
                (unsigned long)stUnderruns, (unsigned long)midiMessages);
}
#endif

void setup() {
  for (int v = 0; v < NUM_VOICES; v++) {
    ctl[v].gate = false; ctl[v].trigger = 0; ctl[v].bend = 0;
    ctl[v].duty = 2; ctl[v].decay = 8; ctl[v].vibDepth = 0; ctl[v].vibRate = 5; ctl[v].volume = 127;
  }

#if USE_KNOBS
  analogReadResolution(12);
  for (int i = 0; i < 3; i++) {
    knobs[i].smooth = analogRead(knobs[i].pin);   // start from the real position
  }
#endif

  midiIn.begin(31250);
  // USB has already started with just the serial port: add MIDI and audio, then let the
  // computer see the device again
  if (!TinyUSBDevice.isInitialized()) TinyUSBDevice.begin(0);
  TinyUSBDevice.setProductDescriptor("The_SynthNES");
  usbAudioBegin();
  usbMidi.setStringDescriptor("The_SynthNES");
  usbMidi.begin();
  if (TinyUSBDevice.mounted()) {
    TinyUSBDevice.detach();
    delay(10);
    TinyUSBDevice.attach();
  }
  btAudioBegin();
  bleMidiBegin();

#if SPEED_TEST
  Serial.begin(115200);
  speedTestStart();
#endif
}

void loop() {
  while (midiIn.available()) jackParser.byte((uint8_t)midiIn.read());
  int b;
  while ((b = usbMidi.read()) >= 0) usbParser.byte((uint8_t)b);
  while ((b = bleMidiRead()) >= 0) bleParser.byte((uint8_t)b);
  if (bleMidiLost()) {               // the BLE host went away: don't leave its notes playing
    bleParser = MidiParser();
    FOR_TARGET(T_ALL, voiceOff(i));
  }
#ifdef TINYUSB_NEED_POLLING_TASK
  TinyUSBDevice.task();
#endif
  if (btAudioTask()) {               // pairing kept MIDI waiting: note-offs may have been missed
    FOR_TARGET(T_ALL, voiceOff(i));
  }

#if SPEED_TEST
  speedTestReport();
#endif

#if USE_KNOBS
  static uint32_t lastKnobMs = 0;
  uint32_t now = millis();
  if (now - lastKnobMs >= 5) {
    lastKnobMs = now;
    readKnobs();
  }
#endif
}
