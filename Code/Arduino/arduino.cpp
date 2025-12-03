/*********
  Combined Sensor Sketch with WiFi, ThingSpeak, and Water Pump Relay
  - 2x Soil Moisture Sensors (Analog)
  - 1x DHT11 Temperature & Humidity Sensor (Digital)
  - 2x DS18B20 Precision Temperature Sensors (OneWire)
  - 1x MQ135 Air Quality Sensor (Analog)
  - 1x Relay Module (Water Pump)
*********/

// === LIBRARIES ===
#include <WiFi.h>
#include <HTTPClient.h>
#include "DHT.h"
#include <OneWire.h>
#include <DallasTemperature.h>

// === WIFI & THINGSPEAK DEFINITIONS ===
const char* ssid = "iQOO Z9 5G";      // Your WiFi SSID
const char* password = "1234567123";  // Your WiFi Password
String apiKey = "HIPU3KVF9HG2M5CG";       // Your ThingSpeak Write API Key
const char* server = "http://api.thingspeak.com/update";

// === ACTUATOR (RELAY / PUMP) DEFINITIONS ===
#define RELAY_PIN 23           // GPIO pin for Relay

// === SENSOR 1 (MQ135 AIR QUALITY) DEFINITIONS ===
#define MQ135_PIN 32            // GPIO pin for the MQ135 sensor
#define RL_VALUE 10.0           // Load resistance in kilo ohms for MQ135
const float Ro = 13.50;         // Calibrated Ro value

// === SENSOR 2 (MOISTURE) DEFINITIONS ===
#define MOISTURE_SENSOR_1_PIN 34 // Bottom Layer
int dryValue1 = 3300;
int wetValue1 = 1000;

// === SENSOR 3 (MOISTURE) DEFINITIONS ===
#define MOISTURE_SENSOR_2_PIN 35 // Top Layer
int dryValue2 = 3250;
int wetValue2 = 1050;

// === SENSOR 4 (DHT11) DEFINITIONS ===
#define DHT_SENSOR_PIN 4
#define DHT_SENSOR_TYPE DHT11

// === SENSOR 5 & 6 (DS18B20) DEFINITIONS ===
#define ONE_WIRE_BUS_PIN_1 5
#define ONE_WIRE_BUS_PIN_2 18

// === OBJECT INITIALIZATIONS ===
DHT dht(DHT_SENSOR_PIN, DHT_SENSOR_TYPE);
OneWire oneWire1(ONE_WIRE_BUS_PIN_1);
DallasTemperature ds18b20_1(&oneWire1);
OneWire oneWire2(ONE_WIRE_BUS_PIN_2);
DallasTemperature ds18b20_2(&oneWire2);

// === HELPER FUNCTION FOR MQ135 ===
float getRS_MQ135() {
  int adcValue = analogRead(MQ135_PIN);
  float voltageAtPin = adcValue * (3.3 / 4095.0);
  if (voltageAtPin == 0) {
    return 0; // Avoid division by zero
  }
  float rs = ((5.0 * RL_VALUE) / voltageAtPin) - RL_VALUE;
  return rs;
}

// === SETUP FUNCTION ===
void setup() {
  Serial.begin(115200);
  Serial.println("Combined Sensor & Pump Control Program");
  Serial.println("--------------------------------");

  // -- RELAY SETUP --
  pinMode(RELAY_PIN, OUTPUT);
  // Initialize Relay to OFF. 
  // NOTE: Most relays are Active LOW. 
  // HIGH = OFF, LOW = ON.
  digitalWrite(RELAY_PIN, HIGH); 

  // -- WIFI SETUP --
  Serial.print("Connecting to WiFi");
  WiFi.begin(ssid, password);
  int wifi_timeout = 0;
  while (WiFi.status() != WL_CONNECTED && wifi_timeout < 20) {
    delay(500);
    Serial.print(".");
    wifi_timeout++;
  }
  if(WiFi.status() == WL_CONNECTED){
    Serial.println("\nWiFi connected!");
  } else {
    Serial.println("\nWiFi Failed to connect. Continuing offline...");
  }

  // -- ADC SETUP --
  analogSetPinAttenuation(MQ135_PIN, ADC_11db);
  analogSetPinAttenuation(MOISTURE_SENSOR_1_PIN, ADC_11db);
  analogSetPinAttenuation(MOISTURE_SENSOR_2_PIN, ADC_11db);

  // -- SENSOR INIT --
  dht.begin();
  ds18b20_1.begin();
  ds18b20_2.begin();
  Serial.println("All sensors initialized.");
}

// === MAIN LOOP ===
void loop() {
  // --- 1. Read MQ135 ---
  float ppmCO2 = 0; 
  float rs_mq135 = getRS_MQ135();
  if (rs_mq135 > 0) {
    float ratio_mq135 = Ro / rs_mq135;
    ppmCO2 = 186.6020682 * pow(ratio_mq135, -0.569034857);
  }

  // --- 2. Read Soil Moisture Sensor 1 (Bottom) ---
  int rawMoistureValue1 = analogRead(MOISTURE_SENSOR_1_PIN);
  int moisturePercentage1 = map(rawMoistureValue1, dryValue1, wetValue1, 0, 100);
  moisturePercentage1 = constrain(moisturePercentage1, 0, 100);

  // --- 3. Read Soil Moisture Sensor 2 (Top) ---
  int rawMoistureValue2 = analogRead(MOISTURE_SENSOR_2_PIN);
  int moisturePercentage2 = map(rawMoistureValue2, dryValue2, wetValue2, 0, 100);
  moisturePercentage2 = constrain(moisturePercentage2, 0, 100);

  // --- 4. Read DHT11 ---
  float humidity = dht.readHumidity() - 5; // Offset correction
  float dht_temp_c = dht.readTemperature();

  // --- 5. Read DS18B20 ---
  ds18b20_1.requestTemperatures();
  float ds18b20_temp_c_1 = ds18b20_1.getTempCByIndex(0);
  ds18b20_2.requestTemperatures();
  float ds18b20_temp_c_2 = ds18b20_2.getTempCByIndex(0);

  // --- 6. PUMP LOGIC (COMPOST SPECIFIC) ---
  int motorStatus = 0; // 0 = OFF, 1 = ON
  
  // A. Determine Dynamic Threshold based on Atmospheric Humidity
  // Adjusted Logic: Standard Target lowered to 30%.
  // If Air Humidity < 60% (Dry Day), boost Target to 40%.
  int currentThreshold = 30; 
  if (!isnan(humidity) && humidity < 60.0) {
    currentThreshold = 40;
  }

  Serial.print("Atmospheric Humidity: "); Serial.print(humidity); Serial.println("%");
  Serial.print("Dynamic Target Threshold: "); Serial.print(currentThreshold); Serial.println("%");

  // B. Check Logic: (Top < Threshold) AND (Bottom < Top)
  // moisturePercentage2 = Top
  // moisturePercentage1 = Bottom
  
  bool topIsDry = (moisturePercentage2 < currentThreshold);
  bool drainageCheck = (moisturePercentage1 < moisturePercentage2);

  if (topIsDry && drainageCheck) {
    // Conditions met: Top needs water AND Bottom isn't wetter than top
    Serial.println("Status: Top Dry & Drainage OK -> Pump ON");
    digitalWrite(RELAY_PIN, LOW); // Active Low Relay: LOW is ON
    motorStatus = 1;
  } else {
    // Conditions NOT met
    Serial.print("Status: Pump OFF. Reasons: ");
    if (!topIsDry) Serial.print("[Top is Wet Enough] ");
    if (!drainageCheck) Serial.print("[Bottom is Wetter than Top - Risk of Pooling] ");
    Serial.println();
    
    digitalWrite(RELAY_PIN, HIGH); // Active Low Relay: HIGH is OFF
    motorStatus = 0;
  }

  // --- 7. Print Data ---
  Serial.print("CO2: "); Serial.print(ppmCO2); Serial.print(" ppm | ");
  Serial.print("Bottom: "); Serial.print(moisturePercentage1); Serial.print("% | ");
  Serial.print("Top: "); Serial.print(moisturePercentage2); Serial.print("% | ");
  
  if (isnan(humidity) || isnan(dht_temp_c)) {
    Serial.print("DHT Error | ");
  } else {
    Serial.print("Hum: "); Serial.print(humidity); Serial.print("% | DHT Temp: "); Serial.print(dht_temp_c); Serial.print("C | ");
  }
  Serial.print("T-Layer Temp: "); Serial.print(ds18b20_temp_c_1); Serial.print("C | ");
  Serial.print("B-Layer Temp: "); Serial.print(ds18b20_temp_c_2); Serial.print("C | ");
  Serial.print("Pump: "); Serial.println(motorStatus == 1 ? "ON" : "OFF");

  // --- 8. Send to ThingSpeak ---
  if (WiFi.status() == WL_CONNECTED) {
    HTTPClient http;
    // Added field8 for motorStatus (1 or 0)
    String url = String(server) + "?api_key=" + apiKey +
                 "&field1=" + String(dht_temp_c) +
                 "&field2=" + String(ds18b20_temp_c_1) +
                 "&field3=" + String(ds18b20_temp_c_2) +
                 "&field4=" + String(humidity) +
                 "&field5=" + String(ppmCO2) +
                 "&field6=" + String(moisturePercentage2) +
                 "&field7=" + String(moisturePercentage1) +
                 "&field8=" + String(motorStatus);

    http.begin(url.c_str());  
    int httpCode = http.GET();
    if (httpCode > 0) {
      Serial.println("ThingSpeak Update Success: " + String(httpCode));
    } else {
      Serial.println("ThingSpeak Error");
    }
    http.end();
  } else {
    Serial.println("WiFi Disconnected. Skipping upload.");
  }

  Serial.println("--------------------------------\n");
  
  // ThingSpeak limit is ~15 seconds. 
  // We delay 15000ms to respect the API limit and allow motor to run for intervals
  delay(15000); 
}