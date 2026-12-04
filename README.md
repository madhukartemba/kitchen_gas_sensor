# kitchen_gas_sensor

This is a kitchen gas sensor using ESPHome. It detects gas leaks using an MQ-6 sensor and triggers an active buzzer alarm.

---

## 🔧 Hardware
- ESP32-C3
- MQ-6 Gas Sensor (analog output)
- Active buzzer
- 1x NeoPixel (status LED)
- Push button (reset)

---

## 🚀 Setup & Build

ESPHome version used: 2026.11.2
Python version used: 3.12.10

### 📴 Offline operation
The alarm runs entirely on the device. Gas detection, buzzer, LED and the
physical reset button all work without WiFi or Home Assistant, and the device
does not reboot when WiFi / Home Assistant is unavailable. While WiFi is down
the periodic status blink is amber instead of green.

### 🧪 Unit tests (detection logic, runs on your computer)
```bash
c++ -std=c++17 -Wall -Wextra -I prd test/sensor_processor_test.cpp -o /tmp/sensor_processor_test && /tmp/sensor_processor_test
```

### ✅ Build & flash
```bash
./build.py prd/gas_sensor.yaml --device-id 0
```

### ✅ Run (manual)
```bash
python -m esphome -s device_id 0 run prd/gas_sensor.yaml
```



### ✅ Repair (Windows)
```bash
Remove-Item -Recurse -Force $env:USERPROFILE\.platformio -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force .\.esphome -ErrorAction SilentlyContinue
```





