// Bluetooth audio out to headphones or a speaker (A2DP source), with Bluetooth's usual delay of
// about 150-200 ms. Needs Tools > IP/Bluetooth Stack > "IPv4 + Bluetooth".
//
// Pairing: put the headphones in pairing mode, then press and release BOOTSEL on the Pico. The synth
// scans for about 5 s and connects to the first headphones or speaker it finds (MIDI is not read
// meanwhile, and all notes are stopped afterwards). After that it reconnects to them by itself, at
// power-on and whenever they are back in range.
#pragma once
#include <stdint.h>

#ifndef BT_AUDIO
#define BT_AUDIO 1      // 0 = no Bluetooth audio, and no need for the Bluetooth stack setting
#endif

void btAudioBegin();            // core 0, in setup()
void btAudioPush(int32_t s);    // core 1, once per sample (24 bits, left-aligned in 32)
bool btAudioTask();             // core 0, in loop(); true when it has just paired (MIDI went unread)
