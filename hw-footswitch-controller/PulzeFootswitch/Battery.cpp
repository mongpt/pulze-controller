#include "Battery.h"
#include "config.h"

Battery battery;

namespace {

struct CurvePoint {
  uint16_t millivolts;
  uint8_t percent;
};

// Typical 18650 (4.2V full) discharge curve at a light load, every 10%.
const CurvePoint DISCHARGE_CURVE[] = {
  { 3270, 0 },   { 3690, 10 },  { 3730, 20 },  { 3770, 30 },  { 3800, 40 },
  { 3840, 50 },  { 3870, 60 },  { 3950, 70 },  { 4020, 80 },  { 4110, 90 },
  { 4200, 100 },
};
const size_t CURVE_LENGTH = sizeof(DISCHARGE_CURVE) / sizeof(DISCHARGE_CURVE[0]);

// Each new reading counts for 1/SMOOTHING_WEIGHT, so one noisy
// reading cannot make the percentage jump.
const uint8_t SMOOTHING_WEIGHT = 5;

int8_t percentFromMillivolts(uint16_t millivolts) {
  if (millivolts <= DISCHARGE_CURVE[0].millivolts) return 0;
  if (millivolts >= DISCHARGE_CURVE[CURVE_LENGTH - 1].millivolts) return 100;

  for (size_t i = 1; i < CURVE_LENGTH; i++) {
    const CurvePoint& upper = DISCHARGE_CURVE[i];
    if (millivolts > upper.millivolts) continue;

    const CurvePoint& lower = DISCHARGE_CURVE[i - 1];
    uint32_t span = upper.millivolts - lower.millivolts;
    uint32_t above = millivolts - lower.millivolts;
    return (int8_t)(lower.percent + (upper.percent - lower.percent) * above / span);
  }
  return 100;
}

} // namespace

void Battery::begin() {
  analogReadResolution(12);
  // 11 dB reads up to about 3.1V; a 4.2V cell behind a 1:2 divider is 2.1V.
  analogSetPinAttenuation(PIN_BATTERY_ADC, ADC_11db);
  _lastReadMs = millis() - BATTERY_READ_INTERVAL_MS; // measure on the first update()
}

void Battery::update() {
  if (millis() - _lastReadMs < BATTERY_READ_INTERVAL_MS) return;
  _lastReadMs = millis();

  uint16_t measured = readCellMillivolts();
  if (_percent < 0) {
    _cellMillivolts = measured; // first reading: nothing to smooth yet
  } else {
    _cellMillivolts =
      (_cellMillivolts * (SMOOTHING_WEIGHT - 1) + measured) / SMOOTHING_WEIGHT;
  }
  _percent = percentFromMillivolts(_cellMillivolts);
}

uint16_t Battery::readCellMillivolts() const {
  uint32_t sum = 0;
  for (uint8_t i = 0; i < BATTERY_SAMPLES_PER_READ; i++) {
    sum += analogReadMilliVolts(PIN_BATTERY_ADC); // uses the chip's factory calibration
  }
  float pinMillivolts = (float)sum / BATTERY_SAMPLES_PER_READ;
  return (uint16_t)(pinMillivolts * BATTERY_DIVIDER_RATIO);
}
