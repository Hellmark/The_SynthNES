// Single-producer single-consumer ring of samples, from the audio core (core 1 pushes every
// sample it renders) to an output that runs on core 0 (USB audio, Bluetooth audio).
// A full ring drops new samples: nobody is listening, or the listener has fallen behind.
#pragma once
#include <stdint.h>

template <uint32_t N>
struct SampleRing {
  static_assert((N & (N - 1)) == 0, "ring size must be a power of two");
  int32_t           buf[N];
  volatile uint32_t w = 0, r = 0;          // running counts: written by core 1, read by core 0

  void push(int32_t s) {                   // core 1
    uint32_t i = w;
    if (i - r >= N) return;
    buf[i & (N - 1)] = s;
    __sync_synchronize();
    w = i + 1;
  }
  // the rest is for the consumer
  uint32_t fill() const { return w - r; }
  int32_t  at(uint32_t i) const { return buf[i & (N - 1)]; }   // i is a running count, from r on
  void     consume(uint32_t n) { __sync_synchronize(); r = r + n; }
  void     clear() { r = w; }
};
