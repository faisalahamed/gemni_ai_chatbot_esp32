#pragma once

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <DNSServer.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <math.h>

// ==================== WIFI CONFIGURATION =================
// Optional hardcoded fallback credentials (used if no Wi-Fi is saved in NVS flash yet)
#define DEFAULT_WIFI_SSID ""
#define DEFAULT_WIFI_PASS ""

// Setup Hotspot (Access Point) settings for http://192.168.4.1
#define SETUP_AP_SSID           "ESP32-S3-Setup"
#define WIFI_CONNECT_TIMEOUT_MS 12000UL
#define DNS_PORT                53

// ==================== PIN DEFINITIONS ====================
// 1. SH1106G I2C OLED
#define DEFAULT_OLED_SDA 8
#define DEFAULT_OLED_SCL 9
#define SCREEN_WIDTH     128
#define SCREEN_HEIGHT    64
#define OLED_RESET       -1

// 2. INMP441 Microphone (I2S_NUM_0)
#define MIC_WS_PIN       4
#define MIC_SCK_PIN      5
#define MIC_SD_PIN       6

// 3. MAX98357A Amplifier (I2S_NUM_1)
#define SPK_DIN_PIN      7
#define SPK_BCLK_PIN     15
#define SPK_LRC_PIN      16
#define SPK_SD_MODE_PIN  17 // Driven HIGH: connect MAX98357A 'SD' here (or to 3V3) if clone board stays muted

// 4. Onboard Controls & RGB LED
#define BOOT_BTN_PIN     0
#ifdef RGB_BUILTIN
const uint8_t RGB_PIN = RGB_BUILTIN;
#else
const uint8_t RGB_PIN = 48;
#endif

// ==================== AUDIO & FEATURE FLAGS ==============
#define SAMPLE_RATE       16000
#define REC_SECONDS       2.5f
#define MIC_ALWAYS_LISTEN 0 // Set to 1 to re-enable continuous live mic listening & VU meter
#define WAKE_WORD_ENABLED 0 // Reserved for Stage 7 (ESP_SR offline wake-word activation)
const size_t REC_SAMPLES = (size_t)(SAMPLE_RATE * REC_SECONDS);

// ==================== PERIPHERAL INSTANCES ===============
Adafruit_SH1106G display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET, 100000UL, 100000UL);
I2SClass i2sMic(I2S_NUM_0);
I2SClass i2sSpk(I2S_NUM_1);

WebServer webServer(80);
DNSServer dnsServer;
Preferences prefs;

// ==================== HARDWARE RUNTIME STATE =============
bool oledOk       = false;
int activeSda     = DEFAULT_OLED_SDA;
int activeScl     = DEFAULT_OLED_SCL;
uint8_t activeAddr = 0x3C;

bool micInitOk    = false;
bool micActive    = false;
bool spkInitOk    = false;
int16_t *recBuffer = nullptr;

// ==================== WIFI RUNTIME STATE =================
String savedSsid      = "";
String savedPass      = "";
String lastWifiNotice = "";
String cachedScanHtml = "";

bool wifiConnecting         = false;
bool apPortalActive         = false;
bool pendingStaSwitch       = false;
uint32_t wifiConnectStartMs = 0;
uint32_t pendingSwitchMs    = 0;
uint32_t lastWifiRetryMs    = 0;

// ==================== RGB BLINK STATE ====================
const uint8_t BRIGHTNESS = 64;
const uint32_t BLINK_MS  = 3000;

struct Color {
  uint8_t r, g, b;
  const char *name;
};

const Color COLORS[] = {
  {BRIGHTNESS, 0,          0,          "Red"    },
  {0,          BRIGHTNESS, 0,          "Green"  },
  {0,          0,          BRIGHTNESS, "Blue"   },
  {BRIGHTNESS, BRIGHTNESS, 0,          "Yellow" },
  {0,          BRIGHTNESS, BRIGHTNESS, "Cyan"   },
  {BRIGHTNESS, 0,          BRIGHTNESS, "Magenta"},
  {BRIGHTNESS, BRIGHTNESS, BRIGHTNESS, "White"  }
};
const size_t NUM_COLORS  = sizeof(COLORS) / sizeof(COLORS[0]);
size_t colorIndex        = 0;
bool ledIsOn             = true;
uint32_t lastBlinkMs     = 0;
uint32_t lastOledRetryMs = 0;

// ==================== MIC LIVE METRICS ===================
int32_t dcOffset           = 0;
bool micSignalAlive        = false;
const char *micChannelNote = "L";
int micLevelPct            = 0;
int micPeakPct             = 0;
uint32_t lastSerialLogMs   = 0;

inline void restoreRgbState() {
  if (ledIsOn) {
    const Color &c = COLORS[colorIndex];
    rgbLedWrite(RGB_PIN, c.r, c.g, c.b);
  } else {
    rgbLedWrite(RGB_PIN, 0, 0, 0);
  }
}
