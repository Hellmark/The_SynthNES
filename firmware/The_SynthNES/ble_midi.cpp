// MIDI in over Bluetooth LE (see ble_midi.h).
//
// Bluetooth audio (bt_audio.cpp) has already started the Bluetooth stack, so this only adds a GATT
// server with the BLE MIDI service and advertises it. It talks to BTstack directly rather than
// through the core's BLE library, because that library starts the stack over again, which would
// wipe out what the audio library set up. The host writes BLE MIDI packets to the one
// characteristic; the stack hands them over in the background, and loop() reads the MIDI bytes.
#include "ble_midi.h"
#include "bt_audio.h"

#if BLE_MIDI
#include <Arduino.h>
#include <_needsbt.h>
#include <BluetoothLock.h>
#include <btstack.h>
#include "ble_midi_packet.h"

static BleMidiIn     in;
static volatile bool lost = false;
static uint16_t      midiHandle = 0, cccHandle = 0, cccValue = 0;
static btstack_packet_callback_registration_t smEvents;

static const char NAME[] = "The_SynthNES";
// the BLE MIDI service and its MIDI I/O characteristic
static const uint8_t MIDI_SERVICE[16] = {0x03, 0xB8, 0x0E, 0x5A, 0xED, 0xE8, 0x4B, 0x33,
                                         0xA7, 0x51, 0x6C, 0xE3, 0x4E, 0xC4, 0xC7, 0x00};
static const uint8_t MIDI_IO[16]      = {0x77, 0x72, 0xE5, 0xDB, 0x38, 0x68, 0x41, 0x12,
                                         0xA1, 0xA9, 0xF2, 0x66, 0x9D, 0x10, 0x6B, 0xF3};
static uint8_t advData[] = {
  2, BLUETOOTH_DATA_TYPE_FLAGS, 0x06,            // LE only, discoverable
  17, BLUETOOTH_DATA_TYPE_COMPLETE_LIST_OF_128_BIT_SERVICE_CLASS_UUIDS,
  0x00, 0xC7, 0xC4, 0x4E, 0xE3, 0x6C, 0x51, 0xA7, 0x33, 0x4B, 0xE8, 0xED, 0x5A, 0x0E, 0xB8, 0x03,
};
static uint8_t scanData[] = {                    // the name doesn't fit beside the service
  13, BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME, 'T', 'h', 'e', '_', 'S', 'y', 'n', 't', 'h', 'N', 'E', 'S',
};
static_assert(sizeof(scanData) == 2 + sizeof(NAME) - 1, "scan response name length");

static uint16_t onRead(hci_con_handle_t, uint16_t handle, uint16_t offset, uint8_t *buffer, uint16_t size) {
  if (handle == cccHandle) return att_read_callback_handle_little_endian_16(cccValue, offset, buffer, size);
  return 0;                                      // MIDI I/O reads as empty, as the spec says
}

static int onWrite(hci_con_handle_t, uint16_t handle, uint16_t mode, uint16_t offset, uint8_t *buffer, uint16_t size) {
  if (mode != ATT_TRANSACTION_MODE_NONE || offset) return 0;
  if (handle == midiHandle) in.packet(buffer, size);
  else if (handle == cccHandle && size >= 2) cccValue = little_endian_read_16(buffer, 0);   // the synth never sends
  return 0;
}

static void onEvent(uint8_t type, uint16_t, uint8_t *packet, uint16_t) {
  if (type != HCI_EVENT_PACKET) return;
  switch (hci_event_packet_get_type(packet)) {
    case ATT_EVENT_CONNECTED:
      // ask for a short connection interval (11.25-15 ms), so notes wait less for their turn
      gap_request_connection_parameter_update(att_event_connected_get_handle(packet), 9, 12, 0, 200);
      break;
    case ATT_EVENT_DISCONNECTED:
      cccValue = 0;
      lost = true;
      break;
    case SM_EVENT_JUST_WORKS_REQUEST:            // a host that wants to pair: there's no code to check
      sm_just_works_confirm(sm_event_just_works_request_get_handle(packet));
      break;
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST:    // nor a screen to show one on
      sm_numeric_comparison_confirm(sm_event_numeric_comparison_request_get_handle(packet));
      break;
  }
}

void bleMidiBegin() {
  BluetoothLock lock;
#if !BT_AUDIO
  l2cap_init();                                  // otherwise the audio library has done this
  sm_init();
#endif
  att_db_util_init();
  att_db_util_add_service_uuid16(GAP_SERVICE_UUID);
  att_db_util_add_characteristic_uuid16(GAP_DEVICE_NAME_UUID, ATT_PROPERTY_READ, ATT_SECURITY_NONE, ATT_SECURITY_NONE,
                                        (uint8_t *)NAME, sizeof(NAME) - 1);
  att_db_util_add_service_uuid128(MIDI_SERVICE);
  midiHandle = att_db_util_add_characteristic_uuid128(
    MIDI_IO, ATT_PROPERTY_READ | ATT_PROPERTY_WRITE_WITHOUT_RESPONSE | ATT_PROPERTY_NOTIFY | ATT_PROPERTY_DYNAMIC,
    ATT_SECURITY_NONE, ATT_SECURITY_NONE, nullptr, 0);
  cccHandle = midiHandle + 1;                    // the notify switch, added right after the value
  att_server_init(att_db_util_get_address(), onRead, onWrite);
  att_server_register_packet_handler(onEvent);
  smEvents.callback = onEvent;
  sm_add_event_handler(&smEvents);

  bd_addr_t none = {0};
  gap_advertisements_set_params(0x0050, 0x00A0, 0, 0, none, 0x07, 0x00);   // every 50-100 ms
  gap_advertisements_set_data(sizeof(advData), advData);
  gap_scan_response_set_data(sizeof(scanData), scanData);
  gap_advertisements_enable(1);                  // BTstack starts it again after each disconnect
#if !BT_AUDIO
  hci_power_control(HCI_POWER_ON);
#endif
}

int bleMidiRead() {
  return in.read();
}

bool bleMidiLost() {
  if (!lost) return false;
  lost = false;
  return true;
}

#else
void bleMidiBegin() {}
int  bleMidiRead() { return -1; }
bool bleMidiLost() { return false; }
#endif
