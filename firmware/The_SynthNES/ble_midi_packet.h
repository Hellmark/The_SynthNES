// BLE MIDI packets to plain MIDI bytes, and a ring that carries them from the Bluetooth stack to
// loop().
//
// A BLE MIDI packet (MIDI over Bluetooth LE spec, 2015) starts with a header byte, and every status
// byte in it comes after a timestamp byte. Header, timestamp and status bytes all have the top bit
// set, so after a timestamp a top-bit byte is a status, and anywhere else it is a timestamp. A
// SysEx that runs on into the next packet carries on straight after that packet's header. The
// timestamps are dropped: notes play as they arrive.
#pragma once
#include <stdint.h>

struct BleMidiIn {
  static const uint32_t N = 1024;                // bytes; a power of two
  uint8_t           buf[N];
  volatile uint32_t w = 0, r = 0;                // running counts

  // Bluetooth side: one packet as the host wrote it. A packet that doesn't fit is dropped whole,
  // so a message is never cut in half.
  void packet(const uint8_t *p, uint16_t len) {
    if (len < 2 || (p[0] & 0xC0) != 0x80) return;          // not a BLE MIDI header
    uint32_t i = w;
    if (N - (i - r) < len) return;
    bool afterStamp = false;
    for (uint16_t k = 1; k < len; k++) {
      uint8_t b = p[k];
      if ((b & 0x80) && !afterStamp) { afterStamp = true; continue; }   // a timestamp
      afterStamp = false;
      buf[i++ & (N - 1)] = b;
    }
    __sync_synchronize();
    w = i;
  }

  // loop() side
  int read() {
    uint32_t i = r;
    if (i == w) return -1;
    __sync_synchronize();
    uint8_t b = buf[i & (N - 1)];
    __sync_synchronize();
    r = i + 1;
    return b;
  }
};
