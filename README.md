# Environmental Monitor (Arduino Nano ESP32)

PlatformIO firmware for an indoor/outdoor environmental monitor using:
- `SHT45` (temperature + humidity)
- `BMP390` (pressure + altitude)
- `LTR390` (UV + visible light)
- `16x2 I2C LCD`
- Wi-Fi + MQTT (Home Assistant auto-discovery)

## Features

- Reads and reports:
  - Temperature (`C` / `F`)
  - Humidity (`%`)
  - Pressure (`inHg`)
  - Altitude (`m` and `ft`)
  - UV raw (`LTR390`)
  - Visible light raw (`LTR390`)
  - Dew point (`C` / `F`)
- Home Assistant MQTT auto-discovery
- Per-sensor MQTT topics plus JSON state payload
- LCD display rotation independent of sensor read interval
- Optional Arduino IoT Cloud webhook publishing

## Hardware / Platform

- Board: `Arduino Nano ESP32`
- Framework: `Arduino`
- Build system: `PlatformIO`

## Project Setup

1. Copy the example config and create your local config:
```bash
cp include/config.example.h include/config.h
```

2. Edit `include/config.h` with your local values:
- Wi-Fi credentials
- MQTT broker/user/password
- Altitude/pressure calibration values
- LTR390 tuning (optional)

`include/config.h` is ignored by git and should not be committed.

## Build / Upload

Build:
```bash
pio run
```

Upload:
```bash
pio run -t upload
```

Serial monitor:
```bash
pio device monitor
```

## Timing Behavior (Current Defaults)

Defined in `include/config.h`:
- `SENSOR_READ_INTERVAL = 30000` (30 seconds)
- `DISPLAY_UPDATE_INTERVAL = 3000` (3 seconds)
- `MQTT_PUBLISH_INTERVAL = 5000` (5 seconds)

The LCD continues rotating every 3 seconds and shows the most recent sampled values until the next sensor read.

## MQTT / Home Assistant

Key config values (see `include/config.h`):
- `MQTT_DISCOVERY_PREFIX` (default `homeassistant`)
- `MQTT_STATE_TOPIC` (default `env_monitor/state`)
- `MQTT_SENSOR_BASE_TOPIC` (default `env_monitor`)
- `MQTT_AVAILABILITY_TOPIC` (default `env_monitor/status`)

The firmware publishes:
- A JSON state payload to `MQTT_STATE_TOPIC`
- Individual retained sensor values to `MQTT_SENSOR_BASE_TOPIC/<sensor_id>`
- Home Assistant discovery config for each sensor

## LTR390 Notes (UV + Visible Light)

- The firmware switches the LTR390 between `UVS` and `ALS` modes to read both channels.
- Visible light (`ALS`) works well indoors; UV may read `0` indoors, which is normal.
- LTR390 tuning is configurable in `include/config.h`:
  - `LTR390_GAIN_SETTING`
  - `LTR390_RESOLUTION_SETTING`
  - `LTR390_MODE_SWITCH_DELAY_MS`
  - `LTR390_DATA_TIMEOUT_MS`
  - `LTR390_DEBUG_TIMEOUTS`

## Security / Source Control

- `include/config.h` is intentionally git-ignored.
- `include/config.example.h` is the safe template for sharing the project.
- If credentials were ever exposed, rotate them (Wi-Fi, MQTT, cloud secrets).

## Troubleshooting

- `LTR390` returns `UV=0` indoors: usually expected unless near direct sunlight/UV source.
- No `LTR390` data at all:
  - Confirm I2C wiring/address (`0x53`)
  - Enable `LTR390_DEBUG_TIMEOUTS` in `include/config.h`
  - Check serial output for `[LTR390]` diagnostics
- Home Assistant entities not appearing:
  - Verify MQTT broker credentials
  - Confirm MQTT discovery is enabled in Home Assistant
  - Check topic prefixes match your HA config

