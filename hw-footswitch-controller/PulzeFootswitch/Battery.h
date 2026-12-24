// ---------------------------------------------------------------------
// Battery.h - 18650 charge level from one ADC pin behind a voltage
// divider (see PIN_BATTERY_ADC and BATTERY_DIVIDER_RATIO in config.h).
//
// The percentage comes from a typical single-cell Li-ion voltage curve.
// It is an estimate: the cell voltage also moves with load and
// temperature.
// ---------------------------------------------------------------------

#pragma once

#include <Arduino.h>

class Battery {
public:
  void begin();
  void update(); // call often; measures at most once per BATTERY_READ_INTERVAL_MS

  int8_t percent() const { return _percent; } // 0-100, or -1 before the first measurement
  uint16_t millivolts() const { return _cellMillivolts; }

private:
  uint16_t _cellMillivolts = 0;
  int8_t _percent = -1;
  unsigned long _lastReadMs = 0;

  uint16_t readCellMillivolts() const;
};

extern Battery battery;
