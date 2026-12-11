#pragma once

#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <Arduino.h>
#include <DNSServer.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <math.h>
#include <mbedtls/base64.h>

// ==================== WIFI CONFIGURATION =================
// Optional hardcoded fallback credentials (used if no Wi-Fi is saved in NVS
// flash yet)
#define DEFAULT_WIFI_SSID ""
#define DEFAULT_WIFI_PASS ""

// Setup Hotspot (Access Point) settings for http://192.168.4.1
#define SETUP_AP_SSID "ESP32-S3-Setup"
#define WIFI_CONNECT_TIMEOUT_MS 12000UL
#define DNS_PORT 53

// ==================== PIN DEFINITIONS ====================
// 1. SH1106G I2C OLED
#define DEFAULT_OLED_SDA 8
#define DEFAULT_OLED_SCL 9
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1

// 2. INMP441 Microphone (I2S_NUM_0)
#define MIC_WS_PIN 4
#define MIC_SCK_PIN 5
#define MIC_SD_PIN 6

// 3. MAX98357A Amplifier (I2S_NUM_1)
#define SPK_DIN_PIN 7
#define SPK_BCLK_PIN 15
#define SPK_LRC_PIN 16
#define SPK_SD_MODE_PIN                                                        \
  17 // Driven HIGH: connect MAX98357A 'SD' here (or to 3V3) if clone board
     // stays muted

// 4. Onboard Controls & RGB LED
#define BOOT_BTN_PIN 0
#ifdef RGB_BUILTIN
const uint8_t RGB_PIN = RGB_BUILTIN;
#else
const uint8_t RGB_PIN = 48;
#endif

// ==================== GEMINI API DEFAULTS ==============
#define DEFAULT_CHAT_MODEL "gemini-3.1-flash-lite"
#define DEFAULT_TTS_MODEL  "gemini-3.8-flash-lite-tts"
#define DEFAULT_VOICE_NAME "Kore"
#define DEFAULT_GROQ_TTS_MODEL "canopylabs/orpheus-v1-english"
#define DEFAULT_GROQ_TTS_VOICE "troy"

enum BackendMode : uint8_t {
  BACKEND_V1_DIRECT = 0,
  BACKEND_V2_RELAY  = 1
};
#define DEFAULT_BACKEND_MODE BACKEND_V2_RELAY
#define DEFAULT_RELAY_URL    "https://amarbusiness.net/voice-relay/voice-relay"
#define DEFAULT_RELAY_TOKEN  ""

// ==================== AUDIO & FEATURE FLAGS ==============
#define SAMPLE_RATE 16000
#define REC_SECONDS 8.0f
#define WAV_HEADER_SIZE 44
#define MIN_REC_MS 400UL
#define VAD_SPEECH_RMS_THRESHOLD 350
#define MIN_SPEECH_PEAK 600
#define VAD_TRAILING_SILENCE_MS 1200UL
#define DEFAULT_SPEAKER_VOLUME_PCT 20 // 0..100% output gain for MAX98357A
#define MIC_ALWAYS_LISTEN                                                      \
  0 // Set to 1 to re-enable continuous live mic listening & VU meter
#define WAKE_WORD_ENABLED                                                      \
  1 // Stage 7: ESP_SR offline wake-word activation (requires esp_sr_16 partition)

enum WakeMode : uint8_t {
  WAKE_MODE_OFF = 0,
  WAKE_MODE_HIESP = 1,  // Built-in WakeNet9 neural wake word ("Hi ESP")
  WAKE_MODE_CUSTOM = 2  // MultiNet7 custom English phrase(s) ("Hey Jarvis")
};
#define DEFAULT_WAKE_MODE WAKE_MODE_CUSTOM
#define DEFAULT_WAKE_PHRASES "Hey Jarvis, Jarvis, Hi ESP, Hi E S P"
#define WAKE_POST_SPEAK_COOLDOWN_MS 350UL
#define WAKE_NO_SPEECH_TIMEOUT_MS 3200UL
#define IDLE_SLEEP_TIMEOUT_MS 45000UL // Show sleep animation after 45s of no activity
const size_t REC_SAMPLES = (size_t)(SAMPLE_RATE * REC_SECONDS);
uint32_t activeRecSampleRate = SAMPLE_RATE;
uint8_t speakerVolumePct = DEFAULT_SPEAKER_VOLUME_PCT;

// ==================== PERIPHERAL INSTANCES ===============
Adafruit_SH1106G display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET,
                         100000UL, 100000UL);
I2SClass i2sMic(I2S_NUM_0);
I2SClass i2sSpk(I2S_NUM_1);

WebServer webServer(80);
DNSServer dnsServer;
Preferences prefs;

// ==================== HARDWARE RUNTIME STATE =============
bool oledOk = false;
int activeSda = DEFAULT_OLED_SDA;
int activeScl = DEFAULT_OLED_SCL;
uint8_t activeAddr = 0x3C;

bool micInitOk = false;
bool micActive = false;
bool spkInitOk = false;
uint8_t *wavBuffer = nullptr;
int16_t *recBuffer = nullptr;

// ==================== WIFI RUNTIME STATE =================
String savedSsid = "";
String savedPass = "";
String lastWifiNotice = "";
String cachedScanHtml = "";

bool wifiConnecting = false;
bool apPortalActive = false;
uint32_t apEnteredAtMs = 0;
bool pendingStaSwitch = false;
bool apUserSaved = false;
bool pendingReboot = false;
uint32_t wifiConnectStartMs = 0;
uint32_t pendingSwitchMs = 0;
uint32_t pendingRebootMs = 0;
uint32_t lastWifiRetryMs = 0;
uint32_t apShutdownAtMs = 0;

// ==================== API & WAKE RUNTIME STATE ===========
String savedApiKey = "";
String savedGroqApiKey = "";
String savedChatModel = DEFAULT_CHAT_MODEL;
String savedVoiceName = DEFAULT_VOICE_NAME;
bool savedTtsEnabled = true;
uint8_t savedWakeMode = DEFAULT_WAKE_MODE;
String savedWakePhrases = DEFAULT_WAKE_PHRASES;
uint8_t savedBackendMode = DEFAULT_BACKEND_MODE;
String savedRelayUrl = DEFAULT_RELAY_URL;
String savedRelayToken = DEFAULT_RELAY_TOKEN;
String lastApiNotice = "";
uint32_t totalVoiceTurns = 0;

bool wakeEngineRunning = false;
bool wakeEnginePaused = false;
volatile bool wakeTriggered = false;
volatile bool wakeFeedPaused = false;
volatile bool wakeFeedInFlight = false;
String wakeLastMatched = "";

// ==================== STATUS LED STATE ===================
const uint8_t BRIGHTNESS = 48;
const uint32_t LED_READY_HOLD_MS =
    7000UL; // Green ON for 7s when Wi-Fi + API are both OK, then OFF
const uint32_t LED_BOOT_GRACE_MS =
    10000UL; // Wait 10s after boot before showing continuous not-ready BLUE

uint32_t bootMs = 0;
uint32_t lastActivityMs = 0;
uint32_t lastOledRetryMs = 0;

inline void markUserActivity() { lastActivityMs = millis(); }
bool wasSystemReady = false;
uint32_t readySinceMs = 0;
uint8_t curLedR = 255;
uint8_t curLedG = 255;
uint8_t curLedB = 255;

// ==================== MIC LIVE METRICS ===================
int32_t dcOffset = 0;
bool micSignalAlive = false;
const char *micChannelNote = "L";
int micLevelPct = 0;
int micPeakPct = 0;
uint32_t lastSerialLogMs = 0;

inline void updateStatusLed(bool forceWrite = false) {
  uint32_t now = millis();
  bool wifiOk = (WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0);
  bool apiOk = (savedApiKey.length() > 0);
  bool systemReady = (wifiOk && apiOk);

  uint8_t r = 0, g = 0, b = 0;

  if (apPortalActive) {
    // Config Mode: solid RED
    r = BRIGHTNESS;
    g = 0;
    b = 0;
    wasSystemReady = false;
  } else if (systemReady) {
    // Both Wi-Fi & API OK: solid GREEN for 7 seconds, then OFF
    if (!wasSystemReady) {
      wasSystemReady = true;
      readySinceMs = now;
    }
    if (now - readySinceMs < LED_READY_HOLD_MS) {
      r = 0;
      g = BRIGHTNESS;
      b = 0;
    }
  } else {
    // Wi-Fi or API not OK: after 10s from boot, solid BLUE continuously
    wasSystemReady = false;
    if (now - bootMs >= LED_BOOT_GRACE_MS) {
      r = 0;
      g = 0;
      b = BRIGHTNESS;
    }
  }

  if (forceWrite || r != curLedR || g != curLedG || b != curLedB) {
    curLedR = r;
    curLedG = g;
    curLedB = b;
    rgbLedWrite(RGB_PIN, r, g, b);
  }
}

inline void restoreRgbState() { updateStatusLed(true); }
