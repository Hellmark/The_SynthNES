#pragma once
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <deque>
using std::abs;
extern std::deque<uint8_t> fakeMidi; extern uint32_t fakeMs;
#define NOPIN 0xff
struct FakeSerial{ FakeSerial(){} FakeSerial(int,int){} void setRX(int){} void setTX(int){} void begin(int){}
 int available(){return !fakeMidi.empty();} int read(){int b=fakeMidi.front();fakeMidi.pop_front();return b;} };
extern FakeSerial Serial1; typedef FakeSerial SerialPIO;
inline int analogRead(int pin){ return pin==26?2600:pin==27?1500:300; }
inline void analogReadResolution(int){}
inline uint32_t millis(){return fakeMs;}
inline void delay(uint32_t){}
#define OUTPUT 1
