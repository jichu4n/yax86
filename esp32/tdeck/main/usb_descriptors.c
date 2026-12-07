// USB descriptors for T-Deck USB OTG mass storage mode: a composite device
// with CDC-ACM (interfaces 0 and 1, keeping the debug console reachable while
// exporting) and Mass Storage Class (interface 2, exporting the SD card or a
// disk image).
#include <stdint.h>
#include <stdio.h>

#include "esp_mac.h"
#include "tusb.h"

enum {
  // Espressif VID and TinyUSB composite CDC+MSC PID.
  kVendorID = 0x303A,
  kProductID = 0x4005,
  kDeviceRelease = 0x0100,
  kUSBVersion = 0x0200,
  kMaxPowerMilliamps = 500,

  kInterfaceCDC = 0,
  kInterfaceMSC = 2,
  kNumInterfaces = 3,

  kEndpointCDCNotify = 0x81,
  kEndpointCDCOut = 0x02,
  kEndpointCDCIn = 0x82,
  kEndpointMSCOut = 0x03,
  kEndpointMSCIn = 0x83,
  kCDCNotifySize = 8,
  kBulkPacketSize = 64,

  kStringLanguage = 0,
  kStringManufacturer,
  kStringProduct,
  kStringSerial,
  kStringCDC,
  kStringMSC,
  kNumStrings,

  kLanguageEnglishUS = 0x0409,
  kStringMaxLength = 31,

  kConfigurationLength = TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN +
      TUD_MSC_DESC_LEN,
};

static const tusb_desc_device_t kDevice = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = kUSBVersion,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = kVendorID,
    .idProduct = kProductID,
    .bcdDevice = kDeviceRelease,
    .iManufacturer = kStringManufacturer,
    .iProduct = kStringProduct,
    .iSerialNumber = kStringSerial,
    .bNumConfigurations = 1,
};

static const uint8_t kConfiguration[kConfigurationLength] = {
    TUD_CONFIG_DESCRIPTOR(
        1, kNumInterfaces, 0, kConfigurationLength, 0, kMaxPowerMilliamps),
    TUD_CDC_DESCRIPTOR(
        kInterfaceCDC, kStringCDC, kEndpointCDCNotify, kCDCNotifySize,
        kEndpointCDCOut, kEndpointCDCIn, kBulkPacketSize),
    TUD_MSC_DESCRIPTOR(
        kInterfaceMSC, kStringMSC, kEndpointMSCOut, kEndpointMSCIn,
        kBulkPacketSize),
};

// Chip base MAC formatted as AA:BB:CC:DD:EE:FF, matching USB Serial/JTAG's
// serial number format so host tools identify the same board in both modes.
static char g_serial[18];

static const char* const kStringText[kNumStrings] = {
    [kStringManufacturer] = "yax86", [kStringProduct] = "T-Deck",
    [kStringSerial] = g_serial,      [kStringCDC] = "T-Deck CDC",
    [kStringMSC] = "T-Deck SD",
};

const uint8_t* tud_descriptor_device_cb(void) {
  return (const uint8_t*)&kDevice;
}

const uint8_t* tud_descriptor_configuration_cb(uint8_t index) {
  (void)index;
  return kConfiguration;
}

const uint16_t* tud_descriptor_string_cb(uint8_t index, uint16_t language) {
  (void)language;
  static uint16_t descriptor[1 + kStringMaxLength];
  uint8_t length = 0;
  if (index == kStringLanguage) {
    descriptor[1] = kLanguageEnglishUS;
    length = 1;
  } else {
    if (index >= kNumStrings || kStringText[index] == NULL) {
      return NULL;
    }
    if (g_serial[0] == '\0') {
      uint8_t mac[6] = {0};
      esp_read_mac(mac, ESP_MAC_BASE);
      snprintf(
          g_serial, sizeof(g_serial), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0],
          mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    const char* text = kStringText[index];
    while (length < kStringMaxLength && text[length] != '\0') {
      descriptor[1 + length] = (uint8_t)text[length];
      ++length;
    }
  }
  descriptor[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * length + 2));
  return descriptor;
}
