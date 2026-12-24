// ---------------------------------------------------------------------
// DisplayTheme.h - every colour on the LCD, in one place so they are
// easy to change. Write each as rgb565(red, green, blue), 0-255 each.
// If red and blue look swapped on your module, swap them here.
// ---------------------------------------------------------------------

#pragma once

#include <stdint.h>

constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
  return (uint16_t)(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
}

namespace theme {

constexpr uint16_t background       = rgb565(255, 255, 255);
constexpr uint16_t accent           = rgb565(0, 162, 232);   // frame, lines, big-row fill
constexpr uint16_t bigRowText       = rgb565(255, 255, 255);
constexpr uint16_t tunerBackground  = rgb565(122, 63, 212);  // big row while the tuner is on

constexpr uint16_t statusText       = rgb565(63, 72, 204);
constexpr uint16_t batteryOutline   = rgb565(181, 230, 29);
constexpr uint16_t batteryText      = rgb565(34, 177, 76);

// One colour per footswitch row, top to bottom (FW1 to FW4).
constexpr uint16_t presetText[4] = {
  rgb565(255, 127, 39),
  rgb565(34, 177, 76),
  rgb565(163, 73, 164),
  rgb565(112, 146, 190),
};

// The row of the selected footswitch. Dark with white text, so it stands
// out by brightness and not only by colour.
constexpr uint16_t selectedBackground = rgb565(16, 24, 48);
constexpr uint16_t selectedText       = rgb565(255, 255, 255);

} // namespace theme
