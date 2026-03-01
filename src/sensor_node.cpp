#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <math.h>

// ====================== USER SETTINGS ======================
static const float V_SUPPLY_NTC = 5.0f;   // divider supply (5V)
static const float V_ADC_MAX    = 3.3f;   // ADC max at pin

// Wiring mode (keep what works for you)
// 1 = 5V -> NTC -> ADC -> R_FIXED -> GND
// 0 = 5V -> R_FIXED -> ADC -> NTC -> GND
#define NTC_TOP_IS_NTC 1
// ===========================================================

// ---------------- PIN MAP (ESP32) ----------------
static const int PIN_NTC   = 34;   // ADC1 input-only
static const int PIN_WATER = 35;   // ADC1 input-only
static const int PIN_FLAME = 27;   // digital
static const int PIN_HALL  = 26;   // digital + interrupt

// ------------- NTC CONFIG ----------
static const float R_FIXED = 100000.0f;
static const float R0      = 100000.0f;
static const float T0_K    = 298.15f;
static const float BETA    = 3950.0f;
static const float TEMP_OFFSET_C = 0.0f;
static const int   N_ADC_SAMPLES  = 16;

// --------- WATER THRESHOLD (tune later) ----------
static const uint16_t WATER_THRESHOLD = 1800;

// --------- ESPNOW SETTINGS ----------
static const uint8_t ESPNOW_CHANNEL = 1;

// ESP8266 display node MAC:
static const uint8_t PEER_MAC[6] = { 0xC8, 0xC9, 0xA3, 0x39, 0x07, 0x8C };

// --------- PACKET (must match ESP8266) ----------
typedef struct __attribute__((packed)) {
  uint32_t millisStamp;
  float    temperatureC;
  uint16_t ntcRaw;
  uint16_t waterRaw;
  uint8_t  waterDetected;   // 0/1
  uint8_t  flameState;      // 0/1  <-- RAW pin state now
  uint8_t  hallState;       // 0/1
  uint32_t hallToggleCount;
} SensorPacket;

volatile uint32_t hallToggles = 0;
volatile bool lastHall = false;

void IRAM_ATTR hallISR() {
  bool nowState = digitalRead(PIN_HALL);
  if (nowState != lastHall) {
    hallToggles++;
    lastHall = nowState;
  }
}

uint16_t readADC_Averaged(int pin) {
  uint32_t sum = 0;
  for (int i = 0; i < N_ADC_SAMPLES; i++) {
    sum += analogRead(pin);
    delay(2);
  }
  return (uint16_t)(sum / N_ADC_SAMPLES);
}

float rawToAdcVoltage(uint16_t raw, uint16_t adcMax) {
  return (V_ADC_MAX * (float)raw) / (float)adcMax;
}

float computeNTC_TemperatureC_FromRaw(uint16_t raw, uint16_t adcMax) {
  float vOut = rawToAdcVoltage(raw, adcMax);
  if (vOut < 0.01f) vOut = 0.01f;
  if (vOut > V_ADC_MAX - 0.01f) vOut = V_ADC_MAX - 0.01f;

  float rNTC;

#if NTC_TOP_IS_NTC
  rNTC = R_FIXED * ((V_SUPPLY_NTC / vOut) - 1.0f);
#else
  rNTC = R_FIXED * (vOut / (V_SUPPLY_NTC - vOut));
#endif

  float invT = (1.0f / T0_K) + (1.0f / BETA) * logf(rNTC / R0);
  float tempK = 1.0f / invT;
  return (tempK - 273.15f) + TEMP_OFFSET_C;
}

void onDataSent(const uint8_t *mac, esp_now_send_status_t status) {
  Serial.print("ESP-NOW send status: ");
  Serial.println(status == ESP_NOW_SEND_SUCCESS ? "OK" : "FAIL");
}

// Robust WiFi init + channel set
static void initWiFiStaAndChannel(uint8_t channel) {
  esp_wifi_stop();
  esp_wifi_deinit();

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  esp_err_t r;

  r = esp_wifi_init(&cfg);
  Serial.print("esp_wifi_init: "); Serial.println((int)r);

  r = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  Serial.print("set_storage: "); Serial.println((int)r);

  r = esp_wifi_set_mode(WIFI_MODE_STA);
  Serial.print("set_mode(STA): "); Serial.println((int)r);

  r = esp_wifi_start();
  Serial.print("esp_wifi_start: "); Serial.println((int)r);

  esp_wifi_set_promiscuous(true);
  r = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  Serial.print("set_channel: "); Serial.println((int)r);

  uint8_t primary = 0;
  wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
  r = esp_wifi_get_channel(&primary, &second);
  Serial.print("get_channel: "); Serial.print((int)r);
  Serial.print("  primary="); Serial.println(primary);
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_FLAME, INPUT);
  pinMode(PIN_HALL, INPUT_PULLUP);
  lastHall = digitalRead(PIN_HALL);
  attachInterrupt(digitalPinToInterrupt(PIN_HALL), hallISR, CHANGE);

  analogReadResolution(12);
  analogSetPinAttenuation(PIN_NTC, ADC_11db);
  analogSetPinAttenuation(PIN_WATER, ADC_11db);

  WiFi.mode(WIFI_STA);
  Serial.print("ESP32 Sensor MAC: ");
  Serial.println(WiFi.macAddress());

  initWiFiStaAndChannel(ESPNOW_CHANNEL);

  esp_err_t nowRes = esp_now_init();
  Serial.print("esp_now_init: ");
  Serial.println((int)nowRes);
  if (nowRes != ESP_OK) while (true) delay(1000);

  esp_now_register_send_cb(onDataSent);

  esp_now_peer_info_t peerInfo{};
  memcpy(peerInfo.peer_addr, PEER_MAC, 6);
  peerInfo.channel = ESPNOW_CHANNEL;
  peerInfo.encrypt = false;
  peerInfo.ifidx = WIFI_IF_STA;

  Serial.print("esp_now_add_peer: ");
  Serial.println((int)esp_now_add_peer(&peerInfo));
}

void loop() {
  uint16_t ntcRaw   = readADC_Averaged(PIN_NTC);
  uint16_t waterRaw = readADC_Averaged(PIN_WATER);

  float tempC = computeNTC_TemperatureC_FromRaw(ntcRaw, 4095);

  uint8_t flameState = digitalRead(PIN_FLAME) ? 1 : 0; // RAW state
  uint8_t hallState  = digitalRead(PIN_HALL)  ? 1 : 0;

  uint8_t waterDetected = (waterRaw > WATER_THRESHOLD) ? 1 : 0;

  SensorPacket pkt{};
  pkt.millisStamp = millis();
  pkt.temperatureC = tempC;
  pkt.ntcRaw = ntcRaw;
  pkt.waterRaw = waterRaw;
  pkt.waterDetected = waterDetected;
  pkt.flameState = flameState;
  pkt.hallState = hallState;
  pkt.hallToggleCount = hallToggles;

  esp_err_t res = esp_now_send(PEER_MAC, (uint8_t*)&pkt, sizeof(pkt));
  Serial.print("send res="); Serial.println((int)res);

  delay(500);
}
