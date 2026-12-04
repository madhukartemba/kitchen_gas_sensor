// Host-side unit tests for prd/SensorProcessor.h (no ESP32 needed).
//
//   c++ -std=c++17 -Wall -Wextra -I prd test/sensor_processor_test.cpp \
//       -o /tmp/sensor_processor_test && /tmp/sensor_processor_test

#include "SensorProcessor.h"

#include <cmath>
#include <cstdio>

static int failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
      ++failures;                                                              \
    }                                                                          \
  } while (0)

// warmup 10 s, cooldown 20 s, window 5, abs 1.5 V, rel 0.3 V,
// fault trip 0.02 V / clear 0.05 V, warmup alarm 2.0 V
static SensorProcessor make() {
  return SensorProcessor(10000, 20000, 5, 1.5f, 0.3f, 0.02f, 0.05f, 2.0f);
}

// Feed `value` once a second from `t` for `seconds`; returns the new time.
static unsigned long feed(SensorProcessor &p, float value, unsigned long t,
                          int seconds) {
  for (int i = 0; i < seconds; ++i) {
    t += 1000;
    p.update(value, t);
  }
  return t;
}

static void test_warmup_then_normal() {
  std::puts("warmup then normal");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 5);
  CHECK(p.getState() == WARMUP);
  t = feed(p, 0.8f, t, 6);
  CHECK(p.getState() == NORMAL);
}

static void test_warmup_ignores_drift_and_low_readings() {
  std::puts("warmup ignores cold drift and near-zero readings");
  auto p = make();
  unsigned long t = feed(p, 1.8f, 0, 3); // above normal threshold, below 2.0
  CHECK(p.getState() == WARMUP);
  feed(p, 0.0f, t, 3); // cold sensor near 0 V: no fault during warmup
  CHECK(p.getState() == WARMUP);
  CHECK(!p.isSensorFault());
}

static void test_warmup_high_reading_alarms() {
  std::puts("very high reading during warmup alarms");
  auto p = make();
  feed(p, 2.3f, 0, 2);
  CHECK(p.getState() == ALARM);
}

static void test_absolute_alarm_latches_until_reset() {
  std::puts("absolute alarm latches, reset -> cooldown -> normal");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 1.6f, t, 1);
  CHECK(p.getState() == ALARM);
  t = feed(p, 0.8f, t, 10); // gas gone, still latched
  CHECK(p.getState() == ALARM);
  p.resetAlarm(t);
  CHECK(p.getState() == COOLDOWN);
  t = feed(p, 0.8f, t, 10);
  CHECK(p.getState() == COOLDOWN);
  feed(p, 0.8f, t, 11);
  CHECK(p.getState() == NORMAL);
}

static void test_cooldown_suppresses_then_realarms() {
  std::puts("cooldown suppresses alarm, re-alarms after it expires");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 1.6f, t, 1);
  p.resetAlarm(t);
  t = feed(p, 1.6f, t, 15);
  CHECK(p.getState() == COOLDOWN);
  feed(p, 1.6f, t, 6);
  CHECK(p.getState() == ALARM);
}

static void test_relative_alarm() {
  std::puts("relative rise alarms");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 0.9f, t, 1);
  CHECK(p.getState() == NORMAL);
  feed(p, 1.2f, t, 1); // +0.4 V over window start, below 1.5 V absolute
  CHECK(p.getState() == ALARM);
}

static void test_fault_and_hysteresis() {
  std::puts("fault trips below trip voltage, clears only above clear voltage");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 0.0f, t, 1);
  CHECK(p.getState() == ERROR);
  CHECK(p.isSensorFault());
  t = feed(p, 0.03f, t, 1); // between trip and clear
  CHECK(p.getState() == ERROR);
  feed(p, 0.8f, t, 1);
  CHECK(p.getState() == NORMAL);
  CHECK(!p.isSensorFault());
}

static void test_fault_during_alarm_keeps_alarm() {
  std::puts("fault during alarm keeps alarm loud but reports fault");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 1.6f, t, 1);
  t = feed(p, 0.0f, t, 3);
  CHECK(p.getState() == ALARM);
  CHECK(p.isSensorFault());
  p.resetAlarm(t);
  feed(p, 0.0f, t, 1);
  CHECK(p.getState() == ERROR);
}

static void test_stale_readings_fault() {
  std::puts("no readings for > 5 s reports a fault");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  p.tick(t + 3000);
  CHECK(p.getState() == NORMAL);
  p.tick(t + 6000);
  CHECK(p.getState() == ERROR);
  p.update(0.8f, t + 7000); // readings resume
  CHECK(p.getState() == NORMAL);
}

static void test_no_readings_at_all_faults_after_warmup() {
  std::puts("ADC never reporting faults once warmup ends");
  auto p = make();
  for (unsigned long t = 1000; t <= 20000; t += 1000) {
    p.tick(t);
  }
  CHECK(p.getState() == ERROR);
}

static void test_thresholds_are_clamped() {
  std::puts("thresholds clamp to 2.5 V; fault clear never below trip");
  auto p = make();
  p.setAbsoluteThreshold(3.3f);
  CHECK(p.getAbsoluteThreshold() == SensorProcessor::kMaxThresholdVolts);
  p.setRelativeThreshold(NAN);
  CHECK(p.getRelativeThreshold() == 0.0f);
  p.setFaultVolts(0.1f);
  p.setFaultClearVolts(0.05f);
  CHECK(p.getFaultClearVolts() == 0.1f);

  // With the cap, a reading the ADC can still report alarms
  unsigned long t = feed(p, 0.8f, 0, 11);
  p.setRelativeThreshold(2.5f);
  feed(p, 2.6f, t, 1);
  CHECK(p.getState() == ALARM);
}

static void test_shrinking_window() {
  std::puts("shrinking the window keeps the newest readings");
  auto p = make();
  unsigned long t = feed(p, 0.8f, 0, 11);
  t = feed(p, 0.9f, t, 4);
  p.setNumberOfReadings(1);
  feed(p, 0.9f, t, 1);
  CHECK(std::fabs(p.getRelativeReading()) < 1e-6f);
}

int main() {
  test_warmup_then_normal();
  test_warmup_ignores_drift_and_low_readings();
  test_warmup_high_reading_alarms();
  test_absolute_alarm_latches_until_reset();
  test_cooldown_suppresses_then_realarms();
  test_relative_alarm();
  test_fault_and_hysteresis();
  test_fault_during_alarm_keeps_alarm();
  test_stale_readings_fault();
  test_no_readings_at_all_faults_after_warmup();
  test_thresholds_are_clamped();
  test_shrinking_window();

  if (failures) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::puts("all tests passed");
  return 0;
}
