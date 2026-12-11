#pragma once
// PC stand-ins for Arduino-Pico's A2DP source, BTstack's link-key store and BOOTSEL.
// The fake headphones take frames out of the library's buffer when main.cpp calls pull().
#include "Arduino.h"
#include <cstring>
#include <array>
#define ENABLE_CLASSIC 1
typedef uint8_t bd_addr_t[6];
typedef uint8_t link_key_t[16];
typedef int link_key_type_t;
struct btstack_link_key_iterator_t { size_t i; };
extern std::vector<std::array<uint8_t, 6>> fakeLinkKeys;   // paired devices, as BTstack keeps them
inline int gap_link_key_iterator_init(btstack_link_key_iterator_t *it) { it->i = 0; return 1; }
inline int gap_link_key_iterator_get_next(btstack_link_key_iterator_t *it, bd_addr_t a, link_key_t, link_key_type_t *) {
  if (it->i >= fakeLinkKeys.size()) return 0;
  memcpy(a, fakeLinkKeys[it->i++].data(), 6); return 1;
}
inline void gap_link_key_iterator_done(btstack_link_key_iterator_t *) {}

extern int fakeBootselReads;            // BOOTSEL reads as pressed this many more times
struct FakeBootsel { operator bool() { if (fakeBootselReads > 0) { fakeBootselReads--; return true; } return false; } };
extern FakeBootsel BOOTSEL;

class A2DPSource;
extern A2DPSource *fakeA2dp;
class A2DPSource {
public:
  // what the test sees and controls
  bool linked = false;
  int  pairScans = 0, connectsTo = 0; std::array<uint8_t, 6> lastConnectAddr{};
  std::vector<int16_t> received;        // left channel of every frame the headphones took
  int  underflows = 0;                  // pulls that found the buffer short
  std::array<uint8_t, 6> pairWith{{0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33}};

  A2DPSource() { fakeA2dp = this; }
  bool setName(const char *) { return true; }
  bool setBufferSize(size_t n) { size = n; return true; }
  bool begin() { buf.assign(size, 0); return true; }
  bool connected() { return linked; }
  bool connect(const uint8_t *addr = nullptr) {
    if (addr) { connectsTo++; memcpy(lastConnectAddr.data(), addr, 6); return true; }
    pairScans++; linked = false; fakeLinkKeys.clear(); fakeLinkKeys.push_back(pairWith); linked = true; return true;
  }
  int availableForWrite() { return (int)((size - 1 - used) * sizeof(int16_t)); }
  size_t write(const uint8_t *b, size_t bytes) {
    size_t n = std::min(bytes, (size_t)availableForWrite()) / 2;
    const int16_t *s = (const int16_t *)b;
    for (size_t i = 0; i < n; i++) { buf[(rd + used) % size] = s[i]; used++; }
    return n * 2;
  }
  void pull(size_t frames) {
    for (size_t f = 0; f < frames; f++) {
      if (used < 2) { underflows++; return; }
      received.push_back(buf[rd]); rd = (rd + 2) % size; used -= 2;
    }
  }
  size_t frames() const { return used / 2; }
private:
  size_t size = 4096, used = 0, rd = 0;
  std::vector<int16_t> buf;
};
