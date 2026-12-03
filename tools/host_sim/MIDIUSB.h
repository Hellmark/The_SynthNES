#pragma once
#include "Arduino.h"
extern std::deque<uint8_t> fakeUsbMidi;
struct FakeMidiUSB{ bool setName(const char*){return true;} bool begin(){return true;}
 int read(){ if(fakeUsbMidi.empty())return -1; int b=fakeUsbMidi.front();fakeUsbMidi.pop_front();return b;} };
extern FakeMidiUSB MidiUSB;
