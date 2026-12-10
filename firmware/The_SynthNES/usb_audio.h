// USB audio input for recording in a DAW: the synth shows up as a USB sound input,
// mono, 24-bit, 48 kHz, next to its USB MIDI port. Needs Tools > USB Stack > Adafruit TinyUSB.
#pragma once
#include <stdint.h>

void usbAudioBegin();             // core 0, in setup(), before USB enumerates again
void usbAudioPush(int32_t s);     // core 1, once per sample (24 bits, left-aligned in 32)
