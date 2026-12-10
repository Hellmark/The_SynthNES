#pragma once
// PC stand-ins for the parts of Adafruit TinyUSB that the sketch and usb_audio.cpp use
#include "Arduino.h"
#include <cstring>
#define USE_TINYUSB 1
#define U16_TO_U8S_LE(x) (uint8_t)((x) & 0xFF), (uint8_t)(((x) >> 8) & 0xFF)
#define TU_VERIFY(cond, ret) do { if (!(cond)) return ret; } while (0)
enum { TUSB_DIR_OUT = 0, TUSB_DIR_IN = 0x80 };
enum { TUSB_DESC_INTERFACE = 4, TUSB_DESC_ENDPOINT = 5, TUSB_DESC_INTERFACE_ASSOCIATION = 0x0B };
enum { TUSB_REQ_TYPE_STANDARD = 0, TUSB_REQ_TYPE_CLASS = 1 };
enum { TUSB_REQ_RCPT_DEVICE = 0, TUSB_REQ_RCPT_INTERFACE = 1, TUSB_REQ_RCPT_ENDPOINT = 2 };
enum { TUSB_REQ_GET_INTERFACE = 10, TUSB_REQ_SET_INTERFACE = 11 };
enum { CONTROL_STAGE_SETUP = 1, CONTROL_STAGE_DATA, CONTROL_STAGE_ACK };
typedef enum { XFER_RESULT_SUCCESS = 0 } xfer_result_t;
#pragma pack(push, 1)
struct tusb_desc_interface_t { uint8_t bLength, bDescriptorType, bInterfaceNumber, bAlternateSetting, bNumEndpoints,
                               bInterfaceClass, bInterfaceSubClass, bInterfaceProtocol, iInterface; };
struct tusb_desc_endpoint_t { uint8_t bLength, bDescriptorType, bEndpointAddress, bmAttributes; uint16_t wMaxPacketSize; uint8_t bInterval; };
struct tusb_control_request_t { struct { uint8_t recipient : 5, type : 2, direction : 1; } bmRequestType_bit;
                                uint8_t bRequest; uint16_t wValue, wIndex, wLength; };
#pragma pack(pop)
inline const uint8_t *tu_desc_next(const void *d) { const uint8_t *p = (const uint8_t *)d; return p + p[0]; }
inline uint8_t tu_desc_type(const void *d) { return ((const uint8_t *)d)[1]; }
inline uint8_t tu_u16_low(uint16_t v) { return (uint8_t)v; }
struct usbd_class_driver_t {
  const char *name; void (*init)(void); bool (*deinit)(void); void (*reset)(uint8_t);
  uint16_t (*open)(uint8_t, tusb_desc_interface_t const *, uint16_t);
  bool (*control_xfer_cb)(uint8_t, uint8_t, tusb_control_request_t const *);
  bool (*xfer_cb)(uint8_t, uint8_t, xfer_result_t, uint32_t);
  bool (*xfer_isr)(uint8_t, uint8_t, xfer_result_t, uint32_t);
  void (*sof)(uint8_t, uint32_t);
};
bool tud_control_status(uint8_t rhport, tusb_control_request_t const *req);
bool tud_control_xfer(uint8_t rhport, tusb_control_request_t const *req, void *buf, uint16_t len);

class Adafruit_USBD_Interface {
protected:
  uint8_t _strid = 0;
public:
  virtual uint16_t getInterfaceDescriptor(uint8_t itfnum, uint8_t *buf, uint16_t bufsize) = 0;
  void setStringDescriptor(const char *) { _strid = 4; }
};

// The configuration starts as the library leaves it: header + serial port (75 bytes, interfaces 0-1),
// in a 256-byte buffer unless the sketch supplies a bigger one. Blocks record where each class sits.
struct FakeTinyUSBDevice {
  std::vector<uint8_t> cfg = std::vector<uint8_t>(75, 0);
  size_t cfgMax = 256;
  uint8_t itfCount = 2, epIn = 3, epOut = 2;
  struct Block { size_t off, len; }; std::vector<Block> blocks;
  bool isInitialized() { return true; } bool begin(int) { return true; } void setProductDescriptor(const char *) {}
  bool mounted() { return false; } void detach() {} void attach() {} void task() {}
  uint8_t allocInterface(uint8_t n) { uint8_t r = itfCount; itfCount += n; return r; }
  uint8_t allocEndpoint(uint8_t in) { return in ? (uint8_t)(0x80 | epIn++) : epOut++; }
  void setConfigurationBuffer(uint8_t *, uint32_t n) { if (n >= cfgMax) cfgMax = n; }
  bool addBlock(const uint8_t *d, size_t len) {
    if (!len || cfg.size() + len > cfgMax) return false;
    blocks.push_back({cfg.size(), len}); cfg.insert(cfg.end(), d, d + len); return true;
  }
  bool addInterface(Adafruit_USBD_Interface &i) {
    uint8_t buf[512]; uint16_t len = i.getInterfaceDescriptor(0, buf, (uint16_t)(cfgMax - cfg.size()));
    return addBlock(buf, len);
  }
};
extern FakeTinyUSBDevice TinyUSBDevice;

extern std::deque<uint8_t> fakeUsbMidi;
struct Adafruit_USBD_MIDI {
  void setStringDescriptor(const char *) {}
  bool begin() {   // the real MIDI class takes 92 bytes, two interfaces, one endpoint each way
    std::vector<uint8_t> d(92, 0); uint8_t itf = TinyUSBDevice.allocInterface(2);
    const uint8_t ac[9] = {9, TUSB_DESC_INTERFACE, itf, 0, 0, 1, 1, 0, 0}; memcpy(d.data(), ac, 9);
    TinyUSBDevice.allocEndpoint(TUSB_DIR_IN); TinyUSBDevice.allocEndpoint(TUSB_DIR_OUT);
    return TinyUSBDevice.addBlock(d.data(), d.size());
  }
  int read() { if (fakeUsbMidi.empty()) return -1; int b = fakeUsbMidi.front(); fakeUsbMidi.pop_front(); return b; }
};
