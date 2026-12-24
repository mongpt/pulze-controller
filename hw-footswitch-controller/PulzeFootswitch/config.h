// ---------------------------------------------------------------------
// config.h - pin map, BLE identifiers, and shared constants.
//
// The BLE UUIDs here are NOT arbitrary - they must exactly match:
//  - MIDI_SERVICE_UUID / MIDI_CHAR_UUID: the official BLE-MIDI spec
//    UUIDs, identical on the Pulze amp and every BLE-MIDI device.
//  - FOOTSWITCH_SERVICE_UUID / FOOTSWITCH_CHAR_UUID: the custom UUIDs
//    already hardcoded in the web app's app.js. If these ever change,
//    they must change in BOTH places together.
// ---------------------------------------------------------------------

#pragma once

#include <Arduino.h>

// ---- pin map (ESP32-S3-N16R8) -----------------------------------------
// See project notes: avoids strapping pins (0,3,45,46), the octal
// PSRAM/flash pins reserved on the N16R8 variant (26-37), native USB
// D-/D+ (19,20), and the onboard RGB LED most S3 DevKitC boards wire
// to GPIO48. Verify against your specific board's silkscreen.

// 1.54" ST7789 colour LCD (240x240) on SPI. MISO is not wired (write-only
// display) and the backlight (BL) pin is tied to 3.3V.
#define PIN_LCD_SCK       12  // module pin SCL / SCK
#define PIN_LCD_MOSI      11  // module pin SDA / MOSI
#define PIN_LCD_CS        10
#define PIN_LCD_DC        21
#define PIN_LCD_RST       47  // module pin RES / RST

// Battery sense: 18650 + -> R -> this pin -> R -> GND (two equal resistors).
// GPIO1 is on ADC1, which has no conflict with BLE.
#define PIN_BATTERY_ADC   1

#define PIN_FW1           4   // preset 1 (bank offset 0)
#define PIN_FW2           5   // preset 2 (bank offset 1)
#define PIN_FW3           6   // preset 3 (bank offset 2)
#define PIN_FW4           7   // preset 4 (bank offset 3)
#define PIN_BANK_UP       15
#define PIN_BANK_DOWN     16
#define PIN_CONNECT       13  // tap: connect to the amp; hold: disconnect from it
#define PIN_TUNER         14  // tap: tuner on / off (MIDI CC 55, same as the web app)

#define PIN_LED1          17
#define PIN_LED2          18
#define PIN_LED3          39
#define PIN_LED4          40

// Onboard WS2812 RGB LED. Change to 38 if your board is marked RGB@IO38.
#define PIN_ONBOARD_RGB   48
#define ONBOARD_RGB_PCT   60   // white brightness, 0-100 (0 = off, saves battery)

// ---- BLE: talking to the amp (central role) ---------------------------
// Official BLE-MIDI UUIDs - identical on every BLE-MIDI device.
#define MIDI_SERVICE_UUID   "03b80e5a-ede8-4b33-a751-6ce34ec4c700"
#define MIDI_CHAR_UUID      "7772e5db-3868-4112-a1a9-f2669d106bf3"

// ---- BLE: talking to the web app (peripheral role, transfer mode) -----
// Custom, made-up UUIDs - must match FOOTSWITCH_SERVICE_UUID /
// FOOTSWITCH_CHAR_UUID in the web app's app.js exactly.
#define FOOTSWITCH_SERVICE_UUID  "e6f80001-b5f0-4eea-9a1e-31b0d6cfa930"
#define FOOTSWITCH_CHAR_UUID     "e6f80002-b5f0-4eea-9a1e-31b0d6cfa930"

// ---- amp protocol constants (same bytes as the Python/web versions) ---
#define PACKET2_LEN       194
#define PACKET3_LEN       88

// Shared across every preset - same as PACKET3_TEMPLATE_HEX in app.js.
// Generated directly from that hex string (not hand-transcribed) to
// avoid transcription errors - verified byte-for-byte against it.
static const uint8_t PACKET3_TEMPLATE[PACKET3_LEN] = {
  0x8f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x0e,
  0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0x03, 0x00, 0x04, 0x00, 0x05, 0x00, 0x06, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x01, 0x0b,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x03, 0x05,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x01, 0x02,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0xd6, 0xf7
};

// Fixed trailer sent after packet2+packet3 - same as PACKET_COMMIT_HEX.
static const uint8_t PACKET_COMMIT[16] = {
  0x80,0x80,0xf0,0x21,0x25,0x41,0x50,0x00,
  0x00,0x02,0x14,0x04,0x01,0x04,0x01,0xf7
};

// ---- footswitch controller constants -----------------------------------
// A "bank" is one page of the web app's Favorites section: up to
// PRESETS_PER_BANK presets, one per preset footswitch.
#define PRESETS_PER_BANK      4
#define MAX_PAGES             64   // must match MAX_FAVORITE_PAGES in favoritePages.js
#define MAX_LIBRARY_PRESETS   256  // distinct presets; a preset on several pages counts once
#define PRESET_NONE           0xFFFF // "no preset": an empty footswitch, or nothing selected
#define MAX_PRESET_NAME_LEN   40   // truncate anything longer on receive
#define PRESETS_FILE_PATH     "/presets.bin"

// ---- transfer protocol (v3) --------------------------------------------
// Every BLE write during a transfer starts with one of these type tags
// as its very first byte - this is what makes control messages
// unambiguous from data, since data payload bytes are arbitrary preset
// content with no restriction on what values they can contain. (v1 of
// this protocol tried to use a magic byte value instead of an explicit
// tag and had a real, if rare, ambiguity bug - a data chunk could
// coincidentally start with the magic byte and get misread as END.)
//
//   START: [FS_MSG_START, countLo, countHi]   (3 bytes total)
//          count = number of DISTINCT presets that follow
//   DATA:  [FS_MSG_DATA, ...up to 17 payload bytes]  (<= 18 bytes total)
//   END:   [FS_MSG_END]                        (1 byte total)
//
// The DATA payload bytes, joined in order, are:
//   [pageCount]
//   per page: [slotCount (0-4)] then slotCount x [presetIndex u16 LE]
//   `count` preset records: [nameLen u16 LE][name][194-byte packet2]
// Slot n of a page is footswitch n+1. A presetIndex points at one of
// the records, so a preset used on several pages is sent once.
// See TransferParser.cpp.
//
// Must match FS_MSG_* / the chunking logic in the web app's app.js
// exactly - if either side changes, both must change together.
#define FS_MSG_START          0x01
#define FS_MSG_DATA           0x02
#define FS_MSG_END            0x03
#define FS_MSG_MAX_WRITE_LEN  18   // total bytes per write, tag included

// Hotone's MIDI Control Change for the tuner (channel 0): 0-63 off,
// 64-127 on. Same values the web app sends from its Tuner tile.
#define TUNER_CC              55
#define TUNER_ON_VALUE        100
#define TUNER_OFF_VALUE       0

#define LCD_SIZE_PX           240
#define LCD_ROTATION          1    // 0-3, quarter turns
#define LCD_SPI_MODE          SPI_MODE0 // try SPI_MODE2 or SPI_MODE3 if the picture is garbled

#define BATTERY_DIVIDER_RATIO     2.0f // (R1 + R2) / R2 - 2.0 for two equal resistors
#define BATTERY_SAMPLES_PER_READ  16   // ADC readings averaged into one measurement
#define BATTERY_READ_INTERVAL_MS  2000

#define DEBOUNCE_MS           30
#define HOLD_TO_DISCONNECT_MS 3000 // hold Connect this long to drop the amp link
#define LAST_USED_SETTLE_MS   5000  // wait this long with no further FW change before persisting
                                     // "last used preset" to NVS - avoids a write on every single
                                     // press during rapid switching. Sending to the amp itself is
                                     // NOT delayed by this - every press still plays instantly.

// Same 100ms/300ms gaps as the Python/web versions - this is inherent
// to how the amp processes a full patch load, not a firmware choice.
#define PRESET_SEND_GAP_1_MS  100
#define PRESET_SEND_GAP_2_MS  300
