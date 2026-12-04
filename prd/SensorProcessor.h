#pragma once
#include <cmath>
#include <deque>
#include <string>

enum SensorState {
  WARMUP,
  NORMAL,
  ALARM,
  COOLDOWN,
  ERROR,
};

inline const char *sensorStateStr(SensorState s) {
  switch (s) {
  case WARMUP:
    return "Warmup";
  case NORMAL:
    return "Normal";
  case ALARM:
    return "Alarm";
  case COOLDOWN:
    return "Cooldown";
  case ERROR:
    return "Error";
  default:
    return "?";
  }
}

class SensorProcessor {
private:
  double readingSum;
  // Rolling window of recent readings (deque: O(1) pop from the front)
  std::deque<double> readings;
  int numberOfReadings;
  unsigned long warmupTime;
  unsigned long cooldownTime;
  SensorState state;

  // Thresholds
  double absoluteThreshold;
  double relativeThreshold;

  // Last reading minus oldest sample in window (0 during warmup)
  double relativeReading{0};

  // Timers
  unsigned long cooldownTimer;

  // Below ~20 mV the divider/sensor is effectively open or shorted to ground.
  // Clear only above 50 mV so a noisy reading at the edge does not flap ERROR.
  double faultVolts;
  double faultClearVolts;

  void setState(SensorState newState, unsigned long timestamp) {
    switch (newState) {
    case WARMUP:
      state = newState;
      break;
    case NORMAL:
      if (state != ALARM &&
          (state != COOLDOWN || timestamp - cooldownTimer > cooldownTime)) {
        state = newState;
      }
      break;
    case ALARM:
      if (state != COOLDOWN) {
        state = newState;
      } else if (timestamp - cooldownTimer > cooldownTime) {
        state = newState;
      }
      break;
    case COOLDOWN:
      if (state == ALARM) {
        state = newState;
        cooldownTimer = timestamp;
      }
      break;
    case ERROR:
      state = newState;
      break;
    };
  }

public:
  SensorProcessor(unsigned long warmupTime, unsigned long cooldownTime,
                  int numberOfReadings, double absoluteThreshold,
                  double relativeThreshold, double faultVolts = 0.02,
                  double faultClearVolts = 0.05)
      : readingSum(0), numberOfReadings(numberOfReadings),
        warmupTime(warmupTime), cooldownTime(cooldownTime), state(WARMUP),
        absoluteThreshold(absoluteThreshold),
        relativeThreshold(relativeThreshold), cooldownTimer(0),
        faultVolts(faultVolts), faultClearVolts(faultClearVolts) {}

  void setAbsoluteThreshold(double value) { absoluteThreshold = value; }

  void setRelativeThreshold(double value) { relativeThreshold = value; }

  int getNumberOfReadings() const { return numberOfReadings; }

  void setNumberOfReadings(int value) {
    if (value < 1) {
      value = 1;
    }
    numberOfReadings = value;
    while (readings.size() > static_cast<size_t>(numberOfReadings)) {
      readings.pop_front();
    }
  }

  // Milliseconds from boot until warmup ends (compared to millis() in
  // update()).
  unsigned long getWarmupTimeMs() const { return warmupTime; }

  void setWarmupTimeMs(unsigned long ms) { warmupTime = ms; }

  unsigned long getCooldownTimeMs() const { return cooldownTime; }

  void setCooldownTimeMs(unsigned long ms) { cooldownTime = ms; }

  double getFaultVolts() const { return faultVolts; }

  void setFaultVolts(double value) { faultVolts = value; }

  double getFaultClearVolts() const { return faultClearVolts; }

  void setFaultClearVolts(double value) { faultClearVolts = value; }

  void update(double reading, unsigned long timestamp) {
    if (state == WARMUP) {
      relativeReading = 0;
      if (timestamp > warmupTime) {
        setState(NORMAL, timestamp);
      }
      return;
    }

    if (!std::isfinite(reading) || reading < faultVolts) {
      if (state != ERROR) {
        readings.clear();
        relativeReading = 0;
      }
      setState(ERROR, timestamp);
      return;
    }

    if (state == ERROR && reading < faultClearVolts) {
      return;
    }

    readings.push_back(reading);
    while (readings.size() > static_cast<size_t>(numberOfReadings)) {
      readings.pop_front();
    }

    relativeReading = reading - readings.front();

    if (relativeReading > relativeThreshold) {
      setState(ALARM, timestamp);
    } else if (reading > absoluteThreshold) {
      setState(ALARM, timestamp);
    } else {
      setState(NORMAL, timestamp);
    }
  }

  SensorState getState() const { return state; }

  double getRelativeReading() const { return relativeReading; }

  void resetAlarm(unsigned long timestamp) { setState(COOLDOWN, timestamp); }
};

// Creates a single instance globally accessible from anywhere in ESPHome
inline SensorProcessor *get_processor() {
  static SensorProcessor *instance =
      new SensorProcessor(60000, 30000, 300, 1.5, 0.3);
  return instance;
}