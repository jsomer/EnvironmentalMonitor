#ifndef CONFIG_H
#define CONFIG_H

// ==========================================
// WiFi Credentials
// ==========================================
#define WIFI_SSID "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"

// ==========================================
// Home Assistant MQTT Settings
// ==========================================
#define MQTT_SERVER "192.168.1.100"  // Your Home Assistant IP / hostname
#define MQTT_PORT 1883
#define MQTT_USER "mqtt_user"
#define MQTT_PASSWORD "mqtt_password"
#define MQTT_CLIENT_ID "environmental_monitor"

// MQTT Topics (Home Assistant Auto-Discovery format)
#define MQTT_DISCOVERY_PREFIX "homeassistant"
#define MQTT_DEVICE_NAME "environmental_monitor"
#define MQTT_STATE_TOPIC "env_monitor/state"
#define MQTT_SENSOR_BASE_TOPIC "env_monitor"
#define MQTT_AVAILABILITY_TOPIC "env_monitor/status"
#define MQTT_PAYLOAD_ONLINE "online"
#define MQTT_PAYLOAD_OFFLINE "offline"

// ==========================================
// Arduino IoT Cloud Settings
// ==========================================
#define ARDUINO_CLOUD_ENABLED false  // Set to true when you have webhook URL
#define ARDUINO_CLOUD_API_URL "https://your-webhook-url-here"
#define ARDUINO_CLOUD_CLIENT_ID "your-client-id"
#define ARDUINO_CLOUD_CLIENT_SECRET "your-client-secret"

// ==========================================
// Update Intervals (milliseconds)
// ==========================================
#define SENSOR_READ_INTERVAL 30000   // Read sensors every 30 seconds
#define DISPLAY_UPDATE_INTERVAL 3000 // Update LCD every 3 seconds
#define MQTT_PUBLISH_INTERVAL 5000   // Publish to MQTT every 5 seconds
#define CLOUD_PUBLISH_INTERVAL 15000 // Publish to cloud every 15 seconds

// ==========================================
// Temperature Unit
// ==========================================
#define USE_FAHRENHEIT true  // Set to false for Celsius

// ==========================================
// Altitude Calibration
// ==========================================
// Option 1: Use your known altitude (RECOMMENDED)
// Find your altitude at: https://www.whatismyelevation.com/
#define USE_KNOWN_ALTITUDE true
#define KNOWN_ALTITUDE_METERS 100.0  // Replace with your actual altitude in meters

// Option 2: Use sea level pressure (if you don't know altitude)
// This is used when USE_KNOWN_ALTITUDE is false
#define SEALEVELPRESSURE_HPA 1013.25

// ==========================================
// Pressure Offset Calibration (Fine-tuning)
// ==========================================
#define PRESSURE_OFFSET_HPA 0.0  // Positive = add, Negative = subtract

// ==========================================
// LTR390 Tuning / Diagnostics
// ==========================================
// Increase gain/resolution for low indoor light, but expect slower conversions
#define LTR390_MODE_SWITCH_DELAY_MS 120
#define LTR390_DATA_TIMEOUT_MS 700
#define LTR390_DEBUG_TIMEOUTS false
#define LTR390_GAIN_SETTING LTR390_GAIN_9
#define LTR390_RESOLUTION_SETTING LTR390_RESOLUTION_18BIT

#endif
