// MIDI in over Bluetooth LE (the standard BLE MIDI service), alongside the MIDI jack and USB.
// Needs Tools > IP/Bluetooth Stack > "IPv4 + Bluetooth".
//
// The synth shows up as "The_SynthNES" in Bluetooth MIDI settings: on a Mac, Audio MIDI Setup >
// MIDI Studio > Bluetooth; on iOS, the Bluetooth MIDI page of a music app; on Android, a BLE MIDI
// app or the DAW's MIDI device list. No pairing code. One computer or phone at a time.
#pragma once

#ifndef BLE_MIDI
#define BLE_MIDI 1      // 0 = no BLE MIDI (with BT_AUDIO 0 too, no need for the Bluetooth stack setting)
#endif

void bleMidiBegin();    // core 0, in setup(), after btAudioBegin()
int  bleMidiRead();     // core 0: the next MIDI byte from the BLE host, or -1
bool bleMidiLost();     // core 0: true once after the BLE host disconnects (its held notes would stick)
