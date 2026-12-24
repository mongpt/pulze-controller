// ---------------------------------------------------------------------
// Display.h - 240x240 SPI ST7789 colour LCD, via Adafruit_ST7789 +
// Adafruit_GFX (install both via Library Manager).
//
// Performance screen, top to bottom:
//   status row  - amp connection and battery percentage
//   big row     - page and footswitch last played, e.g. "1A"
//   4 name rows - the presets on the page being viewed (FW1 to FW4)
// Colours are in DisplayTheme.h.
// ---------------------------------------------------------------------

#pragma once

#include <Arduino.h>
#include "BleAmp.h"
#include "config.h"

struct PerformanceView {
  AmpConnState ampState = AmpConnState::DISCONNECTED;
  int8_t batteryPercent = -1;   // -1 = not measured yet

  // The footswitch last played. It stays put while the user browses
  // other pages, so it can differ from the page whose names are shown.
  bool haveActive = false;
  uint16_t activePage = 0;      // 0-based
  uint8_t activeSlot = 0;       // 0-based footswitch (0 = FW1 = "A")
  bool tunerOn = false;         // the big row shows TUNER instead

  // Preset names of the viewed page, one per footswitch. nullptr = empty.
  const char* names[PRESETS_PER_BANK] = {};
  int8_t selectedRow = -1;      // name row to highlight, -1 = none
};

class Display {
public:
  bool begin();

  void showBoot();
  // Safe to call every loop: only the parts that changed are redrawn.
  void showPerformance(const PerformanceView& view);
  void showReceiving();
  void showTransferDone(uint16_t count);
  void showError(const char* message);
};

extern Display display;
