#pragma once
#include <algorithm>
#include <cmath>
#include <deque>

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
public:
  // The ESP32-C3 ADC (12 dB attenuation) is only accurate up to ~2.5 V.
  // Thresholds are capped here so a setting can never disable detection by
  // asking for a voltage the ADC cannot report.
  static constexpr float kMaxThresholdVolts = 2.5f;

  // No new reading for this long is treated as a sensor fault.
  static constexpr unsigned long kStaleTimeoutMs = 5000;

private:
  // Rolling window of recent readings (deque: O(1) pop from the front)
  std::deque<float> readings;
  int numberOfReadings;
  unsigned long warmupTime;
  unsigned long cooldownTime;
  SensorState state;

  // Thresholds
  float absoluteThreshold;
  float relativeThreshold;
  // Used while the sensor is still warming up: only a very high reading
  // alarms, so a cold-sensor drift does not, but a real leak present at
  // power-on is not ignored.
  float warmupAlarmThreshold;

  // Last reading minus oldest sample in window (0 during warmup)
  float relativeReading{0};

  // Timers
  unsigned long cooldownTimer{0};
  unsigned long lastReadingTime{0};
  bool haveReading{false};

  bool warmedUp{false};

  // True while the latest reading looks like an open/shorted sensor. Tracked
  // separately from state so a fault during an alarm keeps the alarm loud
  // while still being reported.
  bool sensorFault{false};

  // Below ~20 mV the divider/sensor is effectively open or shorted to ground.
  // Clear only above the clear voltage so a noisy reading at the edge does not
  // flap ERROR.
  float faultVolts;
  float faultClearVolts;

  static float clampThreshold(float v) {
    if (!std::isfinite(v) || v < 0.0f) {
      return 0.0f;
    }
    return std::min(v, kMaxThresholdVolts);
  }

  // State the processor settles in when nothing is wrong.
  SensorState restState() const { return warmedUp ? NORMAL : WARMUP; }

  bool cooldownExpired(unsigned long timestamp) const {
    return timestamp - cooldownTimer > cooldownTime;
  }

  void enterAlarm(unsigned long timestamp) {
    if (state != COOLDOWN || cooldownExpired(timestamp)) {
      state = ALARM;
    }
  }

  // ALARM is latched until resetAlarm(); COOLDOWN holds until it expires.
  void enterRest(unsigned long timestamp) {
    if (state == ALARM) {
      return;
    }
    if (state == COOLDOWN && !cooldownExpired(timestamp)) {
      return;
    }
    state = restState();
  }

  void handleFault() {
    if (!sensorFault) {
      readings.clear();
      relativeReading = 0;
    }
    sensorFault = true;
    // An active alarm stays loud until reset by hand; a wiring fault must not
    // quietly downgrade it to the fault beep.
    if (state != ALARM) {
      state = ERROR;
    }
  }

public:
  SensorProcessor(unsigned long warmupTime, unsigned long cooldownTime,
                  int numberOfReadings, float absoluteThreshold,
                  float relativeThreshold, float faultVolts = 0.02f,
                  float faultClearVolts = 0.05f,
                  float warmupAlarmThreshold = 2.0f)
      : numberOfReadings(std::max(numberOfReadings, 1)),
        warmupTime(warmupTime), cooldownTime(cooldownTime), state(WARMUP),
        absoluteThreshold(clampThreshold(absoluteThreshold)),
        relativeThreshold(clampThreshold(relativeThreshold)),
        warmupAlarmThreshold(clampThreshold(warmupAlarmThreshold)),
        faultVolts(faultVolts), faultClearVolts(faultClearVolts) {}

  void setAbsoluteThreshold(float value) {
    absoluteThreshold = clampThreshold(value);
  }
  float getAbsoluteThreshold() const { return absoluteThreshold; }

  void setRelativeThreshold(float value) {
    relativeThreshold = clampThreshold(value);
  }
  float getRelativeThreshold() const { return relativeThreshold; }

  void setWarmupAlarmThreshold(float value) {
    warmupAlarmThreshold = clampThreshold(value);
  }
  float getWarmupAlarmThreshold() const { return warmupAlarmThreshold; }

  int getNumberOfReadings() const { return numberOfReadings; }

  void setNumberOfReadings(int value) {
    numberOfReadings = std::max(value, 1);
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

  float getFaultVolts() const { return faultVolts; }
  void setFaultVolts(float value) { faultVolts = value; }

  // Never below the trip voltage, otherwise ERROR would flap on and off.
  float getFaultClearVolts() const {
    return std::max(faultClearVolts, faultVolts);
  }
  void setFaultClearVolts(float value) { faultClearVolts = value; }

  // Feed one new ADC reading (volts).
  void update(float reading, unsigned long timestamp) {
    lastReadingTime = timestamp;
    haveReading = true;

    if (!warmedUp && timestamp > warmupTime) {
      warmedUp = true;
    }

    if (!warmedUp) {
      // No fault check while cold: an unheated MQ sensor can legitimately
      // read near 0 V.
      relativeReading = 0;
      if (std::isfinite(reading) && reading > warmupAlarmThreshold) {
        enterAlarm(timestamp);
      } else {
        enterRest(timestamp);
      }
      return;
    }

    if (!std::isfinite(reading) || reading < faultVolts) {
      handleFault();
      return;
    }

    if (sensorFault) {
      if (reading < getFaultClearVolts()) {
        return;
      }
      sensorFault = false;
      if (state == ERROR) {
        state = restState();
      }
    }

    readings.push_back(reading);
    while (readings.size() > static_cast<size_t>(numberOfReadings)) {
      readings.pop_front();
    }

    relativeReading = reading - readings.front();

    if (relativeReading > relativeThreshold || reading > absoluteThreshold) {
      enterAlarm(timestamp);
    } else {
      enterRest(timestamp);
    }
  }

  // Call periodically (e.g. every second). Reports a fault if the ADC has
  // stopped delivering readings, and finishes warmup even with no readings.
  void tick(unsigned long timestamp) {
    const unsigned long since =
        haveReading ? timestamp - lastReadingTime : timestamp;
    if (since > kStaleTimeoutMs) {
      update(NAN, timestamp);
    }
  }

  SensorState getState() const { return state; }

  bool isSensorFault() const { return sensorFault || state == ERROR; }

  float getRelativeReading() const { return relativeReading; }

  void resetAlarm(unsigned long timestamp) {
    if (state == ALARM) {
      state = COOLDOWN;
      cooldownTimer = timestamp;
    }
  }
};

// Creates a single instance globally accessible from anywhere in ESPHome
inline SensorProcessor *get_processor() {
  static SensorProcessor *instance =
      new SensorProcessor(60000, 30000, 300, 1.5f, 0.3f);
  return instance;
}
