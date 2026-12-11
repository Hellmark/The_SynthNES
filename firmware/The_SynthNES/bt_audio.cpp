// Bluetooth audio out (see bt_audio.h).
//
// Core 1 puts every sample into a ring while headphones are connected. loop() on core 0 resamples
// it from 48 to 44.1 kHz (the only rate the A2DP library offers) and hands it to the library, which
// encodes it to SBC and sends it in the background. The synth and the Bluetooth timer both run from
// the Pico's crystal, so they keep pace; the library's buffer starts half full, and should it still
// run low, a sample is repeated now and then rather than letting it run dry.
#include "bt_audio.h"

#if BT_AUDIO
#include <Arduino.h>
#include <BluetoothAudio.h>
#include <BluetoothLock.h>
#include "sample_ring.h"
#include "resample.h"

static A2DPSource       a2dp;
static SampleRing<1024> ring;                  // 21 ms at 48 kHz
static Resampler48to441 rs;
static volatile bool    listening = false;     // core 1 fills the ring only while this is set

static const int      BUF_FRAMES   = 1024;           // the library's buffer: 23 ms at 44.1 kHz
static const int      CHUNK        = 64;             // frames per write
static const int      LOW_FRAMES   = BUF_FRAMES / 4;
static const uint32_t SLIP_MS      = 10;             // at most one repeated sample per 10 ms
static const uint32_t RECONNECT_MS = 20000;
static const uint32_t BUTTON_MS    = 50;             // reading BOOTSEL pauses core 1 for ~10 us

static int16_t last = 0;                             // the latest sample sent

void btAudioPush(int32_t s) {
  if (listening) ring.push(s);
}

static int bufferedFrames() {                        // frames waiting in the library's buffer
  int freeValues = a2dp.availableForWrite() / (int)sizeof(int16_t);
  return (BUF_FRAMES * 2 - 1 - freeValues) / 2;
}

static void startListening() {
  rs.reset();
  ring.clear();
  last = 0;
  static const int16_t silence[CHUNK * 2] = {0};
  for (int i = 0; i < BUF_FRAMES / 2 / CHUNK; i++) a2dp.write((const uint8_t *)silence, sizeof(silence));
  listening = true;
}

static void feed() {
  int16_t pcm[CHUNK * 2];
  while (a2dp.availableForWrite() >= (int)sizeof(pcm)) {
    int n = 0;
    while (n < CHUNK) {
      while (rs.needed() > 0 && ring.fill() > 0) {
        rs.put(ring.at(ring.r) * (1.0f / 2147483648.0f));
        ring.consume(1);
      }
      if (rs.needed() > 0) break;                    // waiting for the synth
      float y = rs.get() * 32767.0f;
      last = (int16_t)(y >= 32767.0f ? 32767 : y <= -32768.0f ? -32768 : lrintf(y));
      pcm[2 * n] = pcm[2 * n + 1] = last;            // the synth is mono: same on both sides
      n++;
    }
    if (n) a2dp.write((const uint8_t *)pcm, n * 2 * sizeof(int16_t));
    if (n < CHUNK) break;
  }
  static uint32_t lastSlip = 0;
  if (bufferedFrames() < LOW_FRAMES && millis() - lastSlip >= SLIP_MS) {
    lastSlip = millis();
    const int16_t again[2] = {last, last};
    a2dp.write((const uint8_t *)again, sizeof(again));
  }
}

// the headphones paired last: pairing forgets all others, so it is the only key stored
static bool pairedAddress(uint8_t addr[6]) {
  BluetoothLock lock;
  btstack_link_key_iterator_t it;
  if (!gap_link_key_iterator_init(&it)) return false;
  bd_addr_t a; link_key_t key; link_key_type_t type;
  bool found = false;
  while (gap_link_key_iterator_get_next(&it, a, key, &type)) { memcpy(addr, a, 6); found = true; }
  gap_link_key_iterator_done(&it);
  return found;
}

static void reconnect() {
  static uint32_t lastTry = 0;
  static bool     tried = false;
  uint32_t now = millis();
  if (now - lastTry < (tried ? RECONNECT_MS : 3000)) return;   // first try 3 s after power-on
  lastTry = now;
  tried = true;
  uint8_t addr[6];
  if (pairedAddress(addr)) a2dp.connect(addr);                 // returns at once; connects later
}

static bool pairButton() {
  static uint32_t lastPoll = 0;
  if (millis() - lastPoll < BUTTON_MS) return false;
  lastPoll = millis();
  if (!BOOTSEL) return false;
  while (BOOTSEL) delay(10);
  listening = false;
  a2dp.connect();          // forgets the old pairing, scans ~5 s, connects to the first one found
  return true;
}

void btAudioBegin() {
  rs.begin();
  a2dp.setName("The_SynthNES");
  a2dp.setBufferSize(BUF_FRAMES * 2);
  a2dp.begin();
}

bool btAudioTask() {
  static bool was = false;
  bool paired = pairButton();
  bool now = a2dp.connected();
  if (now && !was) startListening();
  if (!now) {
    listening = false;
    reconnect();
  }
  was = now;
  if (now) feed();
  return paired;
}

#else
void btAudioBegin() {}
void btAudioPush(int32_t) {}
bool btAudioTask() { return false; }
#endif
