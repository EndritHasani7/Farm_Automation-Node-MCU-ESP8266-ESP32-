#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <espnow.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

extern "C" {
  #include <user_interface.h>
}

// ---- OLED config ----
#ifndef OLED_WIDTH
#define OLED_WIDTH 128
#endif
#ifndef OLED_HEIGHT
#define OLED_HEIGHT 64
#endif
#ifndef OLED_I2C_ADDR
#define OLED_I2C_ADDR 0x3C
#endif
#ifndef SDA_OLED
#define SDA_OLED 12
#endif
#ifndef SCL_OLED
#define SCL_OLED 13
#endif

static const uint8_t ESPNOW_CHANNEL = 1;

// NTC voltage display (ESP32 ADC pin is ~0..3.3V)
static const float ADC_MAX_VOLT = 3.3f;
static const float ADC_MAX_CNT  = 4095.0f;

// -------- Water % mapping (YOU TUNE THESE) --------
static const int WATER_RAW_DRY = 500;     // example
static const int WATER_RAW_WET = 3000;    // example

// Flame logic: many flame modules are ACTIVE-LOW (LOW = flame detected)
static const bool FLAME_ACTIVE_LOW = true;

Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);

typedef struct __attribute__((packed)) {
  uint32_t millisStamp;
  float    temperatureC;
  uint16_t ntcRaw;
  uint16_t waterRaw;
  uint8_t  waterDetected;  // not used for % (still available)
  uint8_t  flameState;     // RAW pin state (0/1)
  uint8_t  hallState;      // RAW pin state (0/1)
  uint32_t hallToggleCount;
} SensorPacket;

volatile SensorPacket latest;
volatile bool hasPacket = false;

void onDataRecv(uint8_t* mac, uint8_t* incomingData, uint8_t len) {
  (void)mac;
  if (len == sizeof(SensorPacket)) {
    memcpy((void*)&latest, incomingData, sizeof(SensorPacket));
    hasPacket = true;
  }
}

static int clampi(int v, int lo, int hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

static int waterPercentFromRaw(int raw) {
  int dry = WATER_RAW_DRY;
  int wet = WATER_RAW_WET;
  if (wet == dry) return 0;

  if (wet > dry) {
    raw = clampi(raw, dry, wet);
    return (int)((raw - dry) * 100L / (wet - dry));
  } else {
    raw = clampi(raw, wet, dry);
    return (int)((dry - raw) * 100L / (dry - wet));
  }
}

static bool flameDetectedFromState(uint8_t state) {
  if (FLAME_ACTIVE_LOW) return state == 0;
  return state == 1;
}

void drawScreen() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  // ----- If no packet yet: OLED message + CSV "no data" row -----
  if (!hasPacket) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("Waiting for data...");
    display.display();

    // CSV row while waiting (prevents empty file)
    Serial.print(latest.millisStamp); Serial.print(",");
    Serial.print(-1);       Serial.print(",");  // flame unknown
    Serial.print(-1);       Serial.print(",");  // water unknown
    Serial.print(-1);       Serial.print(",");  // hall unknown
    Serial.println("NaN");                     // temp unknown

    return;
  }

  // ---------- Calculations ----------
  float vNtc = (ADC_MAX_VOLT * (float)latest.ntcRaw) / ADC_MAX_CNT;
  int  waterPct = waterPercentFromRaw((int)latest.waterRaw);
  bool flameYes = flameDetectedFromState(latest.flameState);

  // ---------- Line 1: Temp ----------
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("Temp: ");

  display.setTextSize(2);
  display.print(latest.temperatureC, 0);
  display.print((char)247);
  display.print("C");

  // ---------- Line 2: V_ntc (left) + Hall (right) ----------
  display.setTextSize(1);
  display.setCursor(0, 20);
  display.print("V_n: ");
  display.print(vNtc, 1);
  display.print("V,");

  display.setCursor(65, 20);
  display.print("Hall: ");
  display.print(latest.hallState ? "Low" : "High");

  // ---------- Line 3: Water % (left) + Flame Yes/No (right) ----------
  display.setCursor(0, 40);
  display.print("Water: ");
  display.print(waterPct);
  display.print("%, ");

  display.setCursor(65, 40);
  display.print("Flame: ");
  display.print(flameYes ? "Yes" : "No");

  display.display();

  // ---------- CSV output (REAL DATA) ----------
  Serial.print(millis()); Serial.print(",");
  Serial.print(flameYes ? 1 : 0);          Serial.print(",");
  Serial.print((int)latest.waterRaw);      Serial.print(",");
  Serial.print(latest.hallState ? 1 : 0);  Serial.print(",");
  Serial.println(latest.temperatureC, 2);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("t_ms,flame,water_raw,hall,temp_c");

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  wifi_set_channel(ESPNOW_CHANNEL);
  delay(50);

  Wire.begin(SDA_OLED, SCL_OLED);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR)) {
    while (true) delay(1000);
  }

  if (esp_now_init() != 0) {
    while (true) delay(1000);
  }

  wifi_set_channel(ESPNOW_CHANNEL);
  delay(20);

  esp_now_set_self_role(ESP_NOW_ROLE_SLAVE);
  esp_now_register_recv_cb(onDataRecv);
}

void loop() {
  drawScreen();
  delay(1000);
}
