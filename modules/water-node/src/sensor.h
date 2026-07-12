// ============================================================
//  LandYacht — water tank sensor interface
//  readTankPct() returns the tank level 0-100%.
//
//  STUB — replace with the ultrasonic driver when the hardware
//  is chosen (DECISIONS §2: each water node = fuel-node clone +
//  ultrasonic sensor; wiring TBD). The stub sweeps a slow sine
//  20-80% (~10 min period) so the CYD tanks visibly move on the
//  bench.
// ============================================================
#pragma once
#include <Arduino.h>
#include <math.h>

inline float readTankPct() {
  // STUB — replace with ultrasonic driver when hardware chosen.
  float phase = (millis() % 600000UL) / 600000.0f * 2.0f * PI;
  return 50.0f + 30.0f * sinf(phase);   // 20..80%
}
