// USB audio input for recording in a DAW (see usb_audio.h).
//
// A USB Audio Class 1 device: driverless on Windows, macOS, Linux, iPadOS and Android.
// One line-level input, mono, 24-bit, 48 kHz, sent over an asynchronous isochronous endpoint.
// Core 1 puts every sample it renders into a ring buffer; the USB interrupt on core 0 sends
// one packet per 1 ms frame, normally 48 samples. The synth's clock and the computer's never
// match exactly, so a packet carries 47 or 49 samples when the buffer drifts more than 1 ms from
// 4 ms full. (Core 1 renders in bursts of 64 samples, one I2S DMA buffer, hence the margins.)
//
// TinyUSB has no ready-made class for this, so this file holds a small class driver of its
// own, plugged in through usbd_app_driver_get_cb().

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include "device/usbd_pvt.h"
#include "usb_audio.h"

#ifndef USE_TINYUSB
#error "USB audio needs Tools > USB Stack > Adafruit TinyUSB"
#endif

static const uint32_t SAMPLES_PER_MS = 48;
static const uint16_t MAX_PACKET     = (SAMPLES_PER_MS + 1) * 3;   // 49 samples x 3 bytes
static const uint32_t RING           = 1024;                       // samples, power of two
static const uint32_t TARGET         = 4 * SAMPLES_PER_MS;         // keep about 4 ms ready

// ring buffer: core 1 writes, core 0 (USB interrupt) reads
static int32_t           ring[RING];
static volatile uint32_t ringW = 0, ringR = 0;

void usbAudioPush(int32_t s) {
  uint32_t w = ringW;
  if (w - ringR >= RING) return;            // full: nobody is recording, drop it
  ring[w & (RING - 1)] = s;
  __sync_synchronize();
  ringW = w + 1;
}

// ------------------------------------------------------------------ descriptors
static uint8_t        acItf = 0xFF;         // audio control interface; streaming is acItf + 1
static uint8_t        epIn  = 0;            // endpoint address, IN bit included
static const uint8_t *epDesc = nullptr;     // our endpoint descriptor, inside the configuration

enum { AUDIO_DESC_LEN = 8 + 9 + 9 + 12 + 9 + 9 + 9 + 7 + 11 + 9 + 7 };

class UsbAudioInterface : public Adafruit_USBD_Interface {
public:
  uint16_t getInterfaceDescriptor(uint8_t, uint8_t *buf, uint16_t bufsize) override {
    if (!buf) return AUDIO_DESC_LEN;
    if (bufsize < AUDIO_DESC_LEN) return 0;
    acItf = TinyUSBDevice.allocInterface(2);
    epIn  = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);
    const uint8_t as = acItf + 1;
    const uint8_t d[] = {
      // interface association: audio control + audio streaming
      8, TUSB_DESC_INTERFACE_ASSOCIATION, acItf, 2, 0x01, 0x01, 0x00, 0,
      // audio control interface
      9, TUSB_DESC_INTERFACE, acItf, 0, 0, 0x01, 0x01, 0x00, _strid,
      // AC header: UAC 1.00, total length of the AC class descriptors, one streaming interface
      9, 0x24, 0x01, 0x00, 0x01, U16_TO_U8S_LE(9 + 12 + 9), 1, as,
      // input terminal 1: line connector, mono
      12, 0x24, 0x02, 1, U16_TO_U8S_LE(0x0603), 0, 1, U16_TO_U8S_LE(0x0000), 0, 0,
      // output terminal 2: USB streaming, fed by terminal 1
      9, 0x24, 0x03, 2, U16_TO_U8S_LE(0x0101), 0, 1, 0,
      // audio streaming interface, alternate setting 0: no endpoint (not recording)
      9, TUSB_DESC_INTERFACE, as, 0, 0, 0x01, 0x02, 0x00, 0,
      // alternate setting 1: one isochronous endpoint
      9, TUSB_DESC_INTERFACE, as, 1, 1, 0x01, 0x02, 0x00, 0,
      // AS general: linked to terminal 2, PCM
      7, 0x24, 0x01, 2, 1, U16_TO_U8S_LE(0x0001),
      // format type I: 1 channel, 3 bytes per sample, 24 bits, one rate: 48 kHz
      11, 0x24, 0x02, 0x01, 1, 3, 24, 1, 0x80, 0xBB, 0x00,
      // isochronous IN endpoint, asynchronous, every frame (UAC1 endpoints are 9 bytes)
      9, TUSB_DESC_ENDPOINT, epIn, 0x05, U16_TO_U8S_LE(MAX_PACKET), 1, 0, 0,
      // class-specific endpoint: no sample rate control, no pitch control
      7, 0x25, 0x01, 0x00, 0, U16_TO_U8S_LE(0),
    };
    static_assert(sizeof(d) == AUDIO_DESC_LEN, "audio descriptor length");
    memcpy(buf, d, sizeof(d));
    return sizeof(d);
  }
};
static UsbAudioInterface audioItf;

// ------------------------------------------------------------------ streaming
static volatile bool streaming = false;
static uint8_t       altSetting = 0;
static bool          primed = false;      // buffer has filled to TARGET since streaming began
static uint8_t       packet[MAX_PACKET] __attribute__((aligned(4)));

static uint16_t buildPacket() {
  uint32_t r = ringR, fill = ringW - r;
  if (!primed && fill >= TARGET) primed = true;
  if (!primed || fill < SAMPLES_PER_MS - 1) {        // starting, or ran dry: send silence and refill
    primed = false;
    memset(packet, 0, SAMPLES_PER_MS * 3);
    return SAMPLES_PER_MS * 3;
  }
  uint32_t n = SAMPLES_PER_MS;
  if (fill > TARGET + SAMPLES_PER_MS) n++;            // synth running fast: catch up
  else if (fill < TARGET - SAMPLES_PER_MS) n--;       // synth running slow: let it refill
  if (n > fill) n = fill;
  uint8_t *p = packet;
  for (uint32_t i = 0; i < n; i++) {
    int32_t s = ring[(r + i) & (RING - 1)];
    *p++ = (uint8_t)(s >> 8);
    *p++ = (uint8_t)(s >> 16);
    *p++ = (uint8_t)(s >> 24);
  }
  __sync_synchronize();
  ringR = r + n;
  return (uint16_t)(n * 3);
}

static void sendPacket(uint8_t rhport) {
  uint16_t len = buildPacket();
  usbd_edpt_xfer(rhport, epIn, packet, len, false);
}

static void setAlt(uint8_t rhport, uint8_t alt) {
  altSetting = alt;
  if (alt == 1 && epDesc) {
    usbd_edpt_iso_activate(rhport, (tusb_desc_endpoint_t const *)epDesc);
    ringR = ringW;                 // drop whatever sat in the buffer while nobody listened
    primed = false;
    streaming = true;
    sendPacket(rhport);
  } else {
    streaming = false;             // the host stops asking; the last queued packet is dropped
  }
}

// ------------------------------------------------------------------ class driver
static void ua_init(void) {}
static bool ua_deinit(void) { return true; }
static void ua_reset(uint8_t) { streaming = false; altSetting = 0; }

static uint16_t ua_open(uint8_t rhport, tusb_desc_interface_t const *itf, uint16_t max_len) {
  // the MIDI port is audio control too: only take our own interface number
  TU_VERIFY(itf->bInterfaceClass == 0x01 && itf->bInterfaceSubClass == 0x01 && itf->bInterfaceNumber == acItf, 0);
  const uint8_t *start = (const uint8_t *)itf, *end = start + max_len;
  const uint8_t *p = tu_desc_next(start);
  epDesc = nullptr;
  while (p < end && p[0]) {
    uint8_t type = tu_desc_type(p);
    if (type == TUSB_DESC_INTERFACE_ASSOCIATION) break;
    if (type == TUSB_DESC_INTERFACE && ((const tusb_desc_interface_t *)p)->bInterfaceNumber != acItf + 1) break;
    if (type == TUSB_DESC_ENDPOINT) epDesc = p;
    p = tu_desc_next(p);
  }
  TU_VERIFY(epDesc, 0);
  TU_VERIFY(usbd_edpt_iso_alloc(rhport, epIn, MAX_PACKET), 0);
  return (uint16_t)(p - start);
}

static bool ua_control(uint8_t rhport, uint8_t stage, tusb_control_request_t const *req) {
  if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD &&
      req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_INTERFACE) {
    uint8_t itf = tu_u16_low(req->wIndex);
    if (req->bRequest == TUSB_REQ_SET_INTERFACE) {
      if (stage == CONTROL_STAGE_SETUP) {
        if (itf == acItf + 1) setAlt(rhport, (uint8_t)req->wValue);
        tud_control_status(rhport, req);
      }
      return true;
    }
    if (req->bRequest == TUSB_REQ_GET_INTERFACE) {
      static uint8_t alt;
      if (stage == CONTROL_STAGE_SETUP) {
        alt = (itf == acItf + 1) ? altSetting : 0;
        tud_control_xfer(rhport, req, &alt, 1);
      }
      return true;
    }
    return false;
  }
  // some hosts set or read the sample rate on the endpoint anyway: 48 kHz is the only one
  if (req->bmRequestType_bit.type == TUSB_REQ_TYPE_CLASS &&
      req->bmRequestType_bit.recipient == TUSB_REQ_RCPT_ENDPOINT) {
    static uint8_t freq[3];
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (req->bRequest == 0x81) {                         // GET_CUR
      freq[0] = 0x80; freq[1] = 0xBB; freq[2] = 0x00;
      return tud_control_xfer(rhport, req, freq, 3);
    }
    if (req->bRequest == 0x01) return tud_control_xfer(rhport, req, freq, 3);   // SET_CUR: ignored
    return false;
  }
  return false;
}

static bool ua_xfer(uint8_t rhport, uint8_t ep_addr, xfer_result_t, uint32_t) {
  if (ep_addr == epIn && streaming) sendPacket(rhport);
  return true;
}

static const usbd_class_driver_t uaDriver = {
  .name            = "UAC1",
  .init            = ua_init,
  .deinit          = ua_deinit,
  .reset           = ua_reset,
  .open            = ua_open,
  .control_xfer_cb = ua_control,
  .xfer_cb         = ua_xfer,
  .xfer_isr        = NULL,
  .sof             = NULL,
};

extern "C" usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count) {
  *driver_count = 1;
  return &uaDriver;
}

void usbAudioBegin() {
  static uint8_t cfgBuf[512];               // CDC + MIDI + audio is more than the default 256 bytes
  TinyUSBDevice.setConfigurationBuffer(cfgBuf, sizeof(cfgBuf));
  audioItf.setStringDescriptor("The_SynthNES");
  TinyUSBDevice.addInterface(audioItf);
}
