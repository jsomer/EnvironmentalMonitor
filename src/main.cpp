#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_SHT4x.h>
#include <Adafruit_BMP3XX.h>
#include <Adafruit_LTR390.h>
#include "config.h"

// Forward declarations
float celsiusToFahrenheit(float celsius);
float fahrenheitToCelsius(float fahrenheit);
float hPaToInHg(float hPa);
float calculateDewPoint(float tempC, float humidity);
float calculateSeaLevelPressure(float currentPressure, float knownAltitude, float temperature);
void calibrateAltitude();
void connectWiFi();
void connectMQTT();
bool diagnoseMQTTConnectivity();
bool probeTcpPort(const IPAddress& ip, uint16_t port, uint16_t timeoutMs = 2000);
void publishMQTTAvailability(bool online);
void setupHomeAssistantDiscovery();
void publishToMQTT();
void publishSensorValueTopics();
void publishToArduinoCloud();
void readSensors();
void updateDisplay();
bool waitForLTR390Data(uint32_t timeoutMs = 250);
bool ltr390ReadRegister8(uint8_t reg, uint8_t &value);
void printLTR390Diagnostics(const char* context);

// LCD setup
LiquidCrystal_I2C lcd(0x27, 16, 2);

// Sensor objects
Adafruit_SHT4x sht45;
Adafruit_BMP3XX bmp390;
Adafruit_LTR390 ltr390;

// WiFi and MQTT clients
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

// Timing variables
unsigned long lastSensorRead = 0;
unsigned long lastDisplayUpdate = 0;
unsigned long lastMqttPublish = 0;
unsigned long lastCloudPublish = 0;
uint8_t displayMode = 0;

// Calibration variables
float seaLevelPressure = SEALEVELPRESSURE_HPA;
bool calibrationComplete = false;

// Sensor data structure
struct SensorData {
  float temperatureC = 0;
  float temperatureF = 0;
  float humidity = 0;
  float pressure = 0;
  float altitude = 0;
  uint32_t uvRaw = 0;
  uint32_t visibleRaw = 0;
  float dewPointC = 0;
  float dewPointF = 0;
} sensorData;

bool ltr390Initialized = false;
uint32_t ltr390ReadTimeoutCount = 0;

// Convert Celsius to Fahrenheit
float celsiusToFahrenheit(float celsius) {
  return (celsius * 9.0 / 5.0) + 32.0;
}

// Convert Fahrenheit to Celsius
float fahrenheitToCelsius(float fahrenheit) {
  return (fahrenheit - 32.0) * 5.0 / 9.0;
}

// Convert pressure from hPa to inHg
float hPaToInHg(float hPa) {
  return hPa * 0.0295299830714f;
}

bool ltr390ReadRegister8(uint8_t reg, uint8_t &value) {
  Wire.beginTransmission(LTR390_I2CADDR_DEFAULT);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) {
    return false;
  }

  if (Wire.requestFrom((uint8_t)LTR390_I2CADDR_DEFAULT, (uint8_t)1) != 1) {
    return false;
  }

  value = Wire.read();
  return true;
}

void printLTR390Diagnostics(const char* context) {
  Serial.printf("[LTR390] %s\n", context);

  uint8_t partId = 0;
  uint8_t status = 0;
  bool partOk = ltr390ReadRegister8(LTR390_PART_ID, partId);
  bool statusOk = ltr390ReadRegister8(LTR390_MAIN_STATUS, status);
  int readyBit = statusOk ? ((status >> 3) & 0x01) : -1;

  Serial.printf("[LTR390] init=%s enabled=%s mode=%s gain=%d res=%d ready=%s timeouts=%lu\n",
                ltr390Initialized ? "yes" : "no",
                (ltr390Initialized && ltr390.enabled()) ? "yes" : "no",
                (ltr390Initialized && ltr390.getMode() == LTR390_MODE_UVS) ? "UVS" : "ALS",
                ltr390Initialized ? (int)ltr390.getGain() : -1,
                ltr390Initialized ? (int)ltr390.getResolution() : -1,
                (readyBit == 1) ? "yes" : ((readyBit == 0) ? "no" : "unknown"),
                (unsigned long)ltr390ReadTimeoutCount);

  if (partOk) {
    Serial.printf("[LTR390] PART_ID=0x%02X (expect 0xBx)\n", partId);
  } else {
    Serial.println("[LTR390] PART_ID read failed");
  }

  if (statusOk) {
    Serial.printf("[LTR390] STATUS=0x%02X (bit3 dataReady=%d, bit4 int=%d)\n",
                  status, (status >> 3) & 0x01, (status >> 4) & 0x01);
  } else {
    Serial.println("[LTR390] STATUS read failed");
  }

  if (ltr390Initialized) {
    Serial.printf("[LTR390] raw ALS=%lu raw UVS=%lu\n",
                  (unsigned long)ltr390.readALS(),
                  (unsigned long)ltr390.readUVS());
  }
}

// Calculate dew point in Celsius
float calculateDewPoint(float tempC, float humidity) {
  if (humidity <= 0) return 0;
  
  float a = 17.27;
  float b = 237.7;
  float alpha = ((a * tempC) / (b + tempC)) + log(humidity / 100.0);
  return (b * alpha) / (a - alpha);
}

// Calculate sea level pressure from known altitude
float calculateSeaLevelPressure(float currentPressure, float knownAltitude, float temperature) {
  // Barometric formula
  return currentPressure / pow(1.0 - (knownAltitude / 44330.0), 5.255);
}

// Calibrate altitude using known altitude
void calibrateAltitude() {
  if (USE_KNOWN_ALTITUDE && !calibrationComplete) {
    Serial.println("\n=== Altitude Calibration ===");
    Serial.printf("Known altitude: %.1f meters (%.1f feet)\n", 
                  KNOWN_ALTITUDE_METERS, KNOWN_ALTITUDE_METERS * 3.28084);
    
    float avgPressure = 0;
    float avgTemp = 0;
    int samples = 10;
    
    Serial.println("Taking calibration readings...");
    lcd.setCursor(0, 1);
    lcd.print("Sampling...");
    
    for (int i = 0; i < samples; i++) {
      if (bmp390.performReading()) {
        avgPressure += bmp390.pressure / 100.0;
        avgTemp += bmp390.temperature;
      }
      delay(100);
    }
    
    avgPressure /= samples;
    avgTemp /= samples;
    
    seaLevelPressure = calculateSeaLevelPressure(avgPressure, KNOWN_ALTITUDE_METERS, avgTemp);
    
    Serial.printf("Measured pressure: %.2f hPa\n", avgPressure);
    Serial.printf("Calculated sea level pressure: %.2f hPa\n", seaLevelPressure);
    Serial.println("✓ Calibration complete!\n");
    
    calibrationComplete = true;
  } else {
    Serial.println("Using manual sea level pressure setting.");
    Serial.printf("Sea level pressure: %.2f hPa\n", SEALEVELPRESSURE_HPA);
    seaLevelPressure = SEALEVELPRESSURE_HPA;
    calibrationComplete = true;
  }
}

// WiFi connection
void connectWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);
  lcd.clear();
  lcd.print("Connecting WiFi");
  
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    lcd.setCursor(attempts % 16, 1);
    lcd.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✓ WiFi Connected!");
    Serial.print("IP Address: ");
    Serial.println(WiFi.localIP());
    Serial.print("Signal Strength: ");
    Serial.print(WiFi.RSSI());
    Serial.println(" dBm");
    
    lcd.clear();
    lcd.print("WiFi Connected!");
    lcd.setCursor(0, 1);
    lcd.print(WiFi.localIP());
    delay(2000);
  } else {
    Serial.println("\n✗ WiFi Connection Failed!");
    lcd.clear();
    lcd.print("WiFi Failed!");
    lcd.setCursor(0, 1);
    lcd.print("Check config.h");
    delay(3000);
  }
}

// MQTT Connection
bool probeTcpPort(const IPAddress& ip, uint16_t port, uint16_t timeoutMs) {
  WiFiClient client;
  client.setTimeout(timeoutMs);
  bool ok = client.connect(ip, port);
  if (ok) {
    client.stop();
  }
  return ok;
}

bool diagnoseMQTTConnectivity() {
  IPAddress brokerIp;
  if (!WiFi.hostByName(MQTT_SERVER, brokerIp)) {
    Serial.printf("MQTT DNS/resolve failed for host: %s\n", MQTT_SERVER);
    return false;
  }

  Serial.printf("MQTT broker resolved to: %s:%d\n", brokerIp.toString().c_str(), MQTT_PORT);

  bool tcpOk = probeTcpPort(brokerIp, MQTT_PORT, 2000);
  if (tcpOk) {
    Serial.println("MQTT TCP probe: OK");
    return true;
  }

  Serial.println("MQTT TCP probe: FAILED");
  if (MQTT_PORT != 8123) {
    bool haUiReachable = probeTcpPort(brokerIp, 8123, 2000);
    Serial.printf("Host probe on port 8123: %s\n", haUiReachable ? "OK (host reachable, MQTT listener likely blocked/down)" : "FAILED (host likely unreachable from this VLAN/subnet)");
  }
  return false;
}

void connectMQTT() {
  if (!mqttClient.connected()) {
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("✗ MQTT skipped: WiFi not connected");
      return;
    }

    Serial.printf("WiFi IP: %s | Gateway: %s | RSSI: %d dBm\n",
                  WiFi.localIP().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str(),
                  WiFi.RSSI());

    Serial.print("Connecting to MQTT broker: ");
    Serial.print(MQTT_SERVER);
    Serial.print(":");
    Serial.println(MQTT_PORT);

    diagnoseMQTTConnectivity();
    
    lcd.clear();
    lcd.print("Connecting MQTT");
    
    if (mqttClient.connect(
          MQTT_CLIENT_ID,
          MQTT_USER,
          MQTT_PASSWORD,
          MQTT_AVAILABILITY_TOPIC,
          1,
          true,
          MQTT_PAYLOAD_OFFLINE)) {
      Serial.println("✓ MQTT Connected!");
      Serial.printf("MQTT client id: %s\n", MQTT_CLIENT_ID);
      Serial.printf("MQTT state topic: %s\n", MQTT_STATE_TOPIC);
      Serial.printf("MQTT availability topic: %s\n", MQTT_AVAILABILITY_TOPIC);
      lcd.setCursor(0, 1);
      lcd.print("Connected!");
      delay(1000);

      publishMQTTAvailability(true);
      
      // Send Home Assistant MQTT Discovery messages
      setupHomeAssistantDiscovery();
    } else {
      Serial.print("✗ MQTT Connection Failed, rc=");
      Serial.println(mqttClient.state());
      if (mqttClient.state() == -2) {
        Serial.println("Hint: rc=-2 is a TCP connect failure (host/port/firewall/router/broker listener).");
      }
      Serial.println("Error codes:");
      Serial.println("  -4 : Connection timeout");
      Serial.println("  -3 : Connection lost");
      Serial.println("  -2 : Connect failed");
      Serial.println("  -1 : Disconnected");
      Serial.println("   1 : Bad protocol");
      Serial.println("   2 : Bad client ID");
      Serial.println("   3 : Unavailable");
      Serial.println("   4 : Bad credentials");
      Serial.println("   5 : Unauthorized");
      
      lcd.setCursor(0, 1);
      lcd.print("Failed! rc=");
      lcd.print(mqttClient.state());
      delay(2000);
    }
  }
}

void publishMQTTAvailability(bool online) {
  if (!mqttClient.connected()) {
    return;
  }

  const char* payload = online ? MQTT_PAYLOAD_ONLINE : MQTT_PAYLOAD_OFFLINE;
  if (mqttClient.publish(MQTT_AVAILABILITY_TOPIC, payload, true)) {
    Serial.printf("✓ MQTT availability: %s\n", payload);
  } else {
    Serial.println("✗ MQTT availability publish failed");
  }
}

// Home Assistant MQTT Auto-Discovery
void setupHomeAssistantDiscovery() {
  Serial.println("\n=== Setting up Home Assistant Auto-Discovery ===");
  
  char topic[128];
  char payload[600];
  
  // Define sensors array
  struct SensorConfig {
    const char* name;
    const char* id;
    const char* unit;
    const char* deviceClass;
    const char* icon;
  };
  
  SensorConfig sensors[] = {
    {"Temperature", "temperature", USE_FAHRENHEIT ? "°F" : "°C", "temperature", "mdi:thermometer"},
    {"Humidity", "humidity", "%", "humidity", "mdi:water-percent"},
    {"Pressure", "pressure", "inHg", "pressure", "mdi:gauge"},
    {"Altitude", "altitude", "m", "distance", "mdi:altimeter"},
    {"Altitude (ft)", "altitude_ft", "ft", "distance", "mdi:altimeter"},
    {"UV Raw", "uv_raw", "", "illuminance", "mdi:white-balance-sunny"},
    {"Visible Light Raw", "visible_raw", "", nullptr, "mdi:brightness-6"},
    {"Dew Point", "dew_point", USE_FAHRENHEIT ? "°F" : "°C", "temperature", "mdi:water"}
  };
  
  for (auto& sensor : sensors) {
    DynamicJsonDocument doc(600);
    
    // Build discovery topic
    snprintf(topic, sizeof(topic), "%s/sensor/%s/%s/config", 
             MQTT_DISCOVERY_PREFIX, MQTT_DEVICE_NAME, sensor.id);
    
    // Build discovery payload
    doc["name"] = sensor.name;
    doc["unique_id"] = String(MQTT_DEVICE_NAME) + "_" + sensor.id;
    doc["state_topic"] = String(MQTT_SENSOR_BASE_TOPIC) + "/" + sensor.id;
    doc["availability_topic"] = MQTT_AVAILABILITY_TOPIC;
    doc["payload_available"] = MQTT_PAYLOAD_ONLINE;
    doc["payload_not_available"] = MQTT_PAYLOAD_OFFLINE;
    
    if (strlen(sensor.unit) > 0) {
      doc["unit_of_measurement"] = sensor.unit;
    }
    
    if (sensor.deviceClass) {
      doc["device_class"] = sensor.deviceClass;
    }
    
    doc["icon"] = sensor.icon;
    
    // Device info
    JsonObject device = doc["device"].to<JsonObject>();
    device["identifiers"][0] = MQTT_DEVICE_NAME;
    device["name"] = "Environmental Monitor";
    device["model"] = "Arduino Nano ESP32";
    device["manufacturer"] = "Custom";
    device["sw_version"] = "1.0.0";
    
    serializeJson(doc, payload, sizeof(payload));
    
    if (mqttClient.publish(topic, payload, true)) {
      Serial.printf("  ✓ Published discovery for: %s\n", sensor.name);
    } else {
      Serial.printf("  ✗ Failed to publish discovery for: %s\n", sensor.name);
    }
    
    delay(100); // Small delay between publishes
  }
  
  Serial.println("✓ Home Assistant Auto-Discovery complete!\n");
}

// Publish sensor data to Home Assistant MQTT
void publishToMQTT() {
  if (!mqttClient.connected()) {
    connectMQTT();
    if (!mqttClient.connected()) {
      Serial.println("✗ MQTT publish skipped: not connected after reconnect attempt");
      return;
    }
  }
  
  if (mqttClient.connected()) {
    DynamicJsonDocument doc(300);
    char payload[300];
    
    // Build JSON payload with sensor data
    doc["temperature"] = round((USE_FAHRENHEIT ? sensorData.temperatureF : sensorData.temperatureC) * 100) / 100.0;
    doc["humidity"] = round(sensorData.humidity * 100) / 100.0;
    doc["pressure"] = round(sensorData.pressure * 100) / 100.0;
    doc["altitude"] = round(sensorData.altitude * 10) / 10.0;
    doc["altitude_ft"] = round(sensorData.altitude * 3.28084 * 10) / 10.0;
    doc["uv_raw"] = sensorData.uvRaw;
    doc["visible_raw"] = sensorData.visibleRaw;
    doc["dew_point"] = round((USE_FAHRENHEIT ? sensorData.dewPointF : sensorData.dewPointC) * 100) / 100.0;
    
    serializeJson(doc, payload, sizeof(payload));
    
    if (mqttClient.publish(MQTT_STATE_TOPIC, payload, true)) {
      Serial.printf("✓ Published MQTT state to topic: %s\n", MQTT_STATE_TOPIC);
      publishSensorValueTopics();
    } else {
      Serial.println("✗ MQTT publish failed");
      Serial.printf("  Connected: %s | WiFi: %s | MQTT state(): %d\n",
                    mqttClient.connected() ? "yes" : "no",
                    WiFi.status() == WL_CONNECTED ? "connected" : "disconnected",
                    mqttClient.state());
      diagnoseMQTTConnectivity();
      if (mqttClient.connected()) {
        mqttClient.disconnect();
      }
    }
  }
}

void publishSensorValueTopics() {
  if (!mqttClient.connected()) {
    return;
  }

  struct SensorValueTopic {
    const char* id;
    float value;
    uint8_t decimals;
  };

  SensorValueTopic values[] = {
    {"temperature", USE_FAHRENHEIT ? sensorData.temperatureF : sensorData.temperatureC, 2},
    {"humidity", sensorData.humidity, 2},
    {"pressure", sensorData.pressure, 2},
    {"altitude", sensorData.altitude, 1},
    {"altitude_ft", sensorData.altitude * 3.28084f, 1},
    {"uv_raw", static_cast<float>(sensorData.uvRaw), 0},
    {"visible_raw", static_cast<float>(sensorData.visibleRaw), 0},
    {"dew_point", USE_FAHRENHEIT ? sensorData.dewPointF : sensorData.dewPointC, 2}
  };

  char topic[128];
  char value[32];
  bool allOk = true;

  for (auto& v : values) {
    snprintf(topic, sizeof(topic), "%s/%s", MQTT_SENSOR_BASE_TOPIC, v.id);

    if (v.decimals == 0) {
      snprintf(value, sizeof(value), "%lu", static_cast<unsigned long>(v.value));
    } else {
      dtostrf(v.value, 0, v.decimals, value);
    }

    if (!mqttClient.publish(topic, value, true)) {
      allOk = false;
      Serial.printf("  ✗ Failed sensor topic publish: %s\n", topic);
    }
  }

  if (allOk) {
    Serial.println("✓ Published per-sensor MQTT topics");
  }
}

// Publish to Arduino IoT Cloud (via HTTP webhook)
void publishToArduinoCloud() {
  if (WiFi.status() != WL_CONNECTED || !ARDUINO_CLOUD_ENABLED) {
    return;
  }
  
  HTTPClient http;
  String url = String(ARDUINO_CLOUD_API_URL);
  
  DynamicJsonDocument doc(300);
  doc["temperature"] = USE_FAHRENHEIT ? sensorData.temperatureF : sensorData.temperatureC;
  doc["humidity"] = sensorData.humidity;
  doc["pressure"] = sensorData.pressure;
  doc["altitude"] = sensorData.altitude;
  doc["uv_index"] = sensorData.uvRaw;
  doc["visible_light_raw"] = sensorData.visibleRaw;
  doc["dew_point"] = USE_FAHRENHEIT ? sensorData.dewPointF : sensorData.dewPointC;
  
  String payload;
  serializeJson(doc, payload);
  
  http.begin(url);
  http.addHeader("Content-Type", "application/json");
  
  // Add authentication if needed
  // http.addHeader("Authorization", "Bearer " + String(ARDUINO_CLOUD_CLIENT_ID));
  
  int httpCode = http.POST(payload);
  
  if (httpCode > 0) {
    Serial.printf("✓ Arduino Cloud HTTP Response: %d\n", httpCode);
    if (httpCode == 200 || httpCode == 201) {
      Serial.println("  Data sent successfully!");
    }
  } else {
    Serial.printf("✗ Arduino Cloud HTTP Error: %s\n", http.errorToString(httpCode).c_str());
  }
  
  http.end();
}

bool waitForLTR390Data(uint32_t timeoutMs) {
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    if (ltr390.newDataAvailable()) {
      return true;
    }
    delay(5);
  }
  return false;
}

// Read all sensors
void readSensors() {
  // Read SHT45 (Temperature & Humidity)
  sensors_event_t humidityEvent, tempEvent;
  sht45.getEvent(&humidityEvent, &tempEvent);
  sensorData.temperatureC = tempEvent.temperature;
  sensorData.temperatureF = celsiusToFahrenheit(sensorData.temperatureC);
  sensorData.humidity = humidityEvent.relative_humidity;
  
  // Read BMP390 (Pressure & Altitude)
  if (bmp390.performReading()) {
    float pressureHpa = (bmp390.pressure / 100.0f) + PRESSURE_OFFSET_HPA;
    sensorData.pressure = hPaToInHg(pressureHpa);
    sensorData.altitude = bmp390.readAltitude(seaLevelPressure);
  }
  
  // Read LTR390 (UV + visible light)
  if (ltr390Initialized) {
    ltr390.enable(true);

    ltr390.setMode(LTR390_MODE_UVS);
    delay(LTR390_MODE_SWITCH_DELAY_MS);
    if (waitForLTR390Data(LTR390_DATA_TIMEOUT_MS)) {
      sensorData.uvRaw = ltr390.readUVS();
    } else {
      ltr390ReadTimeoutCount++;
      sensorData.uvRaw = ltr390.readUVS(); // fallback read for diagnostics
      if (LTR390_DEBUG_TIMEOUTS &&
          (ltr390ReadTimeoutCount <= 5 || (ltr390ReadTimeoutCount % 20 == 0))) {
        printLTR390Diagnostics("UVS data-ready timeout");
      }
    }

    ltr390.setMode(LTR390_MODE_ALS);
    delay(LTR390_MODE_SWITCH_DELAY_MS);
    if (waitForLTR390Data(LTR390_DATA_TIMEOUT_MS)) {
      sensorData.visibleRaw = ltr390.readALS();
    } else {
      ltr390ReadTimeoutCount++;
      sensorData.visibleRaw = ltr390.readALS(); // fallback read for diagnostics
      if (LTR390_DEBUG_TIMEOUTS &&
          (ltr390ReadTimeoutCount <= 5 || (ltr390ReadTimeoutCount % 20 == 0))) {
        printLTR390Diagnostics("ALS data-ready timeout");
      }
    }

    // Keep UV mode as default for next cycle
    ltr390.setMode(LTR390_MODE_UVS);
  }
  
  // Calculate dew point
  sensorData.dewPointC = calculateDewPoint(sensorData.temperatureC, sensorData.humidity);
  sensorData.dewPointF = celsiusToFahrenheit(sensorData.dewPointC);
}

// Update LCD display
void updateDisplay() {
  lcd.clear();
  
  switch(displayMode) {
    case 0:
      // Temperature & Humidity
      lcd.setCursor(0, 0);
      lcd.print("Temp:");
      if (USE_FAHRENHEIT) {
        lcd.print(sensorData.temperatureF, 1);
        lcd.print((char)223);
        lcd.print("F");
      } else {
        lcd.print(sensorData.temperatureC, 1);
        lcd.print((char)223);
        lcd.print("C");
      }
      lcd.setCursor(0, 1);
      lcd.print("Humi:");
      lcd.print(sensorData.humidity, 1);
      lcd.print("%");
      break;
      
    case 1:
      // Pressure & Altitude
      lcd.setCursor(0, 0);
      lcd.print("P:");
      lcd.print(sensorData.pressure, 2);
      lcd.print("inHg");
      lcd.setCursor(0, 1);
      lcd.print("Alt:");
      lcd.print(sensorData.altitude * 3.28084, 0);
      lcd.print("ft");
      break;
      
    case 2:
      // UV & Visible Light
      lcd.setCursor(0, 0);
      lcd.print("UV:");
      lcd.print(sensorData.uvRaw);
      lcd.setCursor(0, 1);
      lcd.print("Vis:");
      lcd.print(sensorData.visibleRaw);
      break;
      
    case 3:
      // WiFi & MQTT Status
      lcd.setCursor(0, 0);
      lcd.print("WiFi:");
      lcd.print(WiFi.status() == WL_CONNECTED ? "OK" : "ERR");
      lcd.print(" ");
      lcd.print(WiFi.RSSI());
      lcd.print("dBm");
      lcd.setCursor(0, 1);
      lcd.print("MQTT:");
      lcd.print(mqttClient.connected() ? "Connected" : "Disc");
      break;
  }
  
  displayMode = (displayMode + 1) % 4;
}

void setup() {
  Serial.begin(115200);
  delay(2000);
  
  Serial.println("\n\n====================================");
  Serial.println("   Environmental Monitor v1.0");
  Serial.println("====================================\n");
  
  // Initialize I2C
  Wire.begin();
  Serial.println("✓ I2C initialized");
  
  // Initialize LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Env Monitor v1.0");
  lcd.setCursor(0, 1);
  lcd.print("Initializing...");
  delay(2000);
  
  // Connect WiFi
  connectWiFi();
  
  // Setup MQTT
  if (WiFi.status() == WL_CONNECTED) {
    mqttClient.setServer(MQTT_SERVER, MQTT_PORT);
    mqttClient.setBufferSize(600);
    connectMQTT();
  } else {
    Serial.println("⚠ Skipping MQTT setup - WiFi not connected");
  }
  
  // Initialize SHT45
  Serial.print("Initializing SHT45... ");
  lcd.clear();
  lcd.print("Init SHT45...");
  if (!sht45.begin()) {
    Serial.println("FAILED!");
    Serial.println("  Check I2C connection (address 0x44)");
    lcd.setCursor(0, 1);
    lcd.print("FAILED!");
    delay(3000);
    // Continue anyway for testing
  } else {
    Serial.println("OK");
    sht45.setPrecision(SHT4X_HIGH_PRECISION);
    sht45.setHeater(SHT4X_NO_HEATER);
  }
  
  // Initialize BMP390
  Serial.print("Initializing BMP390... ");
  lcd.clear();
  lcd.print("Init BMP390...");
  if (!bmp390.begin_I2C()) {
    Serial.println("FAILED!");
    Serial.println("  Check I2C connection (address 0x77)");
    lcd.setCursor(0, 1);
    lcd.print("FAILED!");
    delay(3000);
    // Continue anyway for testing
  } else {
    Serial.println("OK");
    bmp390.setTemperatureOversampling(BMP3_OVERSAMPLING_8X);
    bmp390.setPressureOversampling(BMP3_OVERSAMPLING_4X);
    bmp390.setIIRFilterCoeff(BMP3_IIR_FILTER_COEFF_3);
    bmp390.setOutputDataRate(BMP3_ODR_50_HZ);
    
    // Calibrate altitude
    lcd.clear();
    lcd.print("Calibrating...");
    calibrateAltitude();
  }
  
  // Initialize LTR390
  Serial.print("Initializing LTR390... ");
  lcd.clear();
  lcd.print("Init LTR390...");
  if (!ltr390.begin()) {
    Serial.println("FAILED!");
    Serial.println("  Check I2C connection (address 0x53)");
    lcd.setCursor(0, 1);
    lcd.print("FAILED!");
    delay(3000);
    // Continue anyway for testing
  } else {
    Serial.println("OK");
    ltr390Initialized = true;
    ltr390.setGain(LTR390_GAIN_SETTING);
    ltr390.setResolution(LTR390_RESOLUTION_SETTING);
    ltr390.setMode(LTR390_MODE_UVS);
    ltr390.enable(true);
    delay(50);
    if (LTR390_DEBUG_TIMEOUTS) {
      printLTR390Diagnostics("Post-init");
    }
  }
  
  Serial.println("\n====================================");
  Serial.println("✓ All systems ready!");
  Serial.println("====================================\n");
  Serial.printf("Temperature unit: %s\n", USE_FAHRENHEIT ? "Fahrenheit" : "Celsius");
  Serial.printf("MQTT broker: %s:%d\n", MQTT_SERVER, MQTT_PORT);
  Serial.printf("MQTT state topic: %s\n", MQTT_STATE_TOPIC);
  Serial.printf("Sea level pressure: %.2f hPa\n", seaLevelPressure);
  Serial.printf("Sensor read interval: %d ms\n", SENSOR_READ_INTERVAL);
  Serial.printf("MQTT publish interval: %d ms\n", MQTT_PUBLISH_INTERVAL);
  Serial.printf("Cloud publish interval: %d ms\n\n", CLOUD_PUBLISH_INTERVAL);

  // Prime sensor values before entering the timed loop intervals
  readSensors();
  lastSensorRead = millis();
  
  lcd.clear();
  lcd.print("Ready!");
  delay(2000);
}

void loop() {
  unsigned long now = millis();
  
  // Maintain WiFi connection
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("⚠ WiFi disconnected! Attempting to reconnect...");
    connectWiFi();
  }
  
  // Maintain MQTT connection
  if (WiFi.status() == WL_CONNECTED && !mqttClient.connected()) {
    Serial.println("⚠ MQTT disconnected! Attempting to reconnect...");
    connectMQTT();
  }
  mqttClient.loop();
  
  // Read sensors at specified interval
  if (now - lastSensorRead >= SENSOR_READ_INTERVAL) {
    lastSensorRead = now;
    readSensors();

    // Print to Serial
    if (USE_FAHRENHEIT) {
      Serial.printf(
        "SENSORS | T=%.2fF (%.2fC) | H=%.2f%% | P=%.2finHg | Alt=%.1fm (%.1fft) | UV=%lu | Vis=%lu | Dew=%.2fF (%.2fC)\n",
        sensorData.temperatureF, sensorData.temperatureC, sensorData.humidity, sensorData.pressure,
        sensorData.altitude, sensorData.altitude * 3.28084, sensorData.uvRaw, sensorData.visibleRaw, sensorData.dewPointF, sensorData.dewPointC);
    } else {
      Serial.printf(
        "SENSORS | T=%.2fC (%.2fF) | H=%.2f%% | P=%.2finHg | Alt=%.1fm (%.1fft) | UV=%lu | Vis=%lu | Dew=%.2fC (%.2fF)\n",
        sensorData.temperatureC, sensorData.temperatureF, sensorData.humidity, sensorData.pressure,
        sensorData.altitude, sensorData.altitude * 3.28084, sensorData.uvRaw, sensorData.visibleRaw, sensorData.dewPointC, sensorData.dewPointF);
    }
    Serial.printf(
      "LINK    | WiFi=%s (%d dBm) | MQTT=%s\n\n",
      WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected",
      WiFi.RSSI(),
      mqttClient.connected() ? "Connected" : "Disconnected");
  }

  // Update display independently of sensor reads
  if (now - lastDisplayUpdate >= DISPLAY_UPDATE_INTERVAL) {
    lastDisplayUpdate = now;
    updateDisplay();
  }
  
  // Publish to Home Assistant MQTT
  if (now - lastMqttPublish >= MQTT_PUBLISH_INTERVAL) {
    lastMqttPublish = now;
    if (WiFi.status() == WL_CONNECTED) {
      publishToMQTT();
    }
  }
  
  // Publish to Arduino Cloud
  if (now - lastCloudPublish >= CLOUD_PUBLISH_INTERVAL) {
    lastCloudPublish = now;
    if (WiFi.status() == WL_CONNECTED && ARDUINO_CLOUD_ENABLED) {
      publishToArduinoCloud();
    }
  }
}
