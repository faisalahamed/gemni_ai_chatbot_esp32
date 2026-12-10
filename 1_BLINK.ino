/*
  ESP32-S3 N16R8 Core Development Board - Modular Desktop Voice Chatbot Firmware
  Tabs in 1_BLINK/:
    - board_config.h   : Pins, feature flags, audio constants, shared state
    - oled_ui.h        : SH1106G I2C OLED auto-scanner & dashboard UI
    - audio_io.h       : INMP441 I2S Mic & MAX98357A I2S Amp helpers
    - storage_portal.h : NVS Preferences, Captive DNS, Wi-Fi Web Config Portal

  Features:
    1. Wi-Fi Station + Web Configuration Portal (NVS Flash Persistent):
       - Connects to saved Wi-Fi (or optional fallback) and displays IP on OLED
       - Automatically opens "ESP32-S3-Setup" AP at http://192.168.4.1 if unconfigured/unreachable
       - Web UI remains accessible at http://<ESP-LAN-IP>/ once connected
       - Hold BOOT button (GPIO 0) for 3 seconds (or send 'w' in Serial) to open Wi-Fi Setup AP anytime
    2. Onboard WS2812 RGB LED (GPIO 48) -> Non-blocking 3-second multi-color blink
    3. SH1106G I2C OLED (SDA=8, SCL=9 + Auto-Pin Scanner & Live Hot-Plug Recovery)
    4. INMP441 I2S Mic (WS=4, SCK=5, SD=6) -> Live listening paused by default (MIC_ALWAYS_LISTEN 0); active on demand
    5. MAX98357A I2S Amp (DIN=7, BCLK=15, LRC=16, optional SD=17/3V3)
       -> Short-press BOOT button (GPIO 0) anytime to trigger voice capture
*/

#include "board_config.h"
#include "oled_ui.h"
#include "audio_io.h"
#include "storage_portal.h"

// Common entry point for both BOOT short-press (Stages 0-6) and Wake-Word (Stage 7)
void onVoiceTrigger() {
  runRecordAndPlaybackTest();
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

  // Drive GPIO 17 HIGH so MAX98357A 'SD' pin can optionally connect here to force unmute
  pinMode(SPK_SD_MODE_PIN, OUTPUT);
  digitalWrite(SPK_SD_MODE_PIN, HIGH);

  rgbLedWrite(RGB_PIN, COLORS[0].r, COLORS[0].g, COLORS[0].b);
  lastBlinkMs = millis();

  delay(800);
  Serial.println("\n=============================================");
  Serial.println("  ESP32-S3 N16R8 Audio + OLED + Wi-Fi Portal");
  Serial.println("=============================================");

  recBuffer = (int16_t *)ps_malloc(REC_SAMPLES * sizeof(int16_t));
  if (!recBuffer) {
    recBuffer = (int16_t *)malloc(REC_SAMPLES * sizeof(int16_t));
  }

  // 1. Auto-scan & Initialize SH1106G OLED
  if (!tryAutoInitOled(true)) {
    Serial.println("[OLED] FAIL: Not responding on (8,9), (9,8), or adjacent pins! Check OLED VCC->3V3 & GND.");
  }

  // 2. Initialize INMP441 Microphone on I2S0 (only when always-listening is enabled)
#if MIC_ALWAYS_LISTEN
  if (startMicInput()) {
    int16_t dummy[256];
    for (int i = 0; i < 10; i++) readMicSamples16(dummy, 256);
  }
  Serial.printf("[MIC]  INMP441 (WS=4, SCK=5, SD=6): %s (Ch=%s)\n",
                micSignalAlive ? "PASS" : "CHECK WIRES", micChannelNote);
#else
  Serial.println("[MIC]  INMP441 (WS=4, SCK=5, SD=6): IDLE (always-listening disabled)");
#endif

  // 3. Initialize MAX98357A Speaker Amplifier on I2S1
  i2sSpk.setPins(SPK_BCLK_PIN, SPK_LRC_PIN, SPK_DIN_PIN, -1);
  spkInitOk = i2sSpk.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  Serial.printf("[SPK]  MAX98357A (DIN=7, BCLK=15, LRC=16): %s\n", spkInitOk ? "DRIVER OK" : "INIT FAIL");

  playStartupChime();

  // 4. Initialize Wi-Fi + TCP/IP Stack BEFORE starting WebServer sockets (required on ESP32 Core 4.x)
  Network.begin();
  loadWiFiCredentials();

  if (savedSsid.length() > 0) {
    drawStatusMessage("WIFI CONNECTING", "Please wait", savedSsid.c_str());
    startStaConnection(savedSsid, savedPass);
  } else {
    drawStatusMessage("WIFI SETUP MODE", "192.168.4.1", "Join: ESP32-S3-Setup");
    startSetupPortal("Welcome! Select your 2.4 GHz Wi-Fi network and enter its password.");
  }

  setupWebServerRoutes();

  Serial.println("  Controls: Short BOOT = Rec/Play | Hold BOOT 3s (or 'w') = Wi-Fi Setup AP | 'b' = Chime");
}

void loop() {
  uint32_t now = millis();

  // 1. Handle Web Portal, Captive DNS, and Non-Blocking Wi-Fi Reconnects
  updateWiFiManager();

  // 2. Serial commands: 'b' = chime, 'r' = record & play, 'w' = open Wi-Fi Setup AP
  while (Serial.available()) {
    char cmd = (char)Serial.read();
    if (cmd == 'b' || cmd == 'B') {
      Serial.println(">>> Playing Speaker Test Chime... <<<");
      playStartupChime();
    } else if (cmd == 'r' || cmd == 'R') {
      runRecordAndPlaybackTest();
      restoreRgbState();
    } else if (cmd == 'w' || cmd == 'W') {
      triggerWiFiSetupMode();
    }
  }

  // 3. Hot-plug retry for OLED every 3 seconds if disconnected at boot
  if (!oledOk && (now - lastOledRetryMs >= 3000)) {
    lastOledRetryMs = now;
    tryAutoInitOled(false);
  }

  // 4. Non-blocking 3-second multi-color RGB LED blink
  if (now - lastBlinkMs >= BLINK_MS) {
    lastBlinkMs = now;
    if (ledIsOn) {
      ledIsOn = false;
      rgbLedWrite(RGB_PIN, 0, 0, 0);
    } else {
      colorIndex = (colorIndex + 1) % NUM_COLORS;
      ledIsOn = true;
      const Color &c = COLORS[colorIndex];
      rgbLedWrite(RGB_PIN, c.r, c.g, c.b);
    }
  }

  // 5. BOOT Button (GPIO 0): Short Press (<2s) = Voice Trigger | Long Hold (>=3s) = Wi-Fi Setup AP
  if (digitalRead(BOOT_BTN_PIN) == LOW) {
    delay(40);
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      uint32_t pressStart = millis();
      bool longTriggered = false;
      bool holdHintShown = false;

      while (digitalRead(BOOT_BTN_PIN) == LOW) {
        uint32_t heldMs = millis() - pressStart;
        if (heldMs >= 900 && !holdHintShown) {
          holdHintShown = true;
          drawStatusMessage("HOLD BOOT 3 SEC", "WiFi Setup", "Keep holding...");
        }
        if (heldMs >= 3000) {
          longTriggered = true;
          triggerWiFiSetupMode();
          while (digitalRead(BOOT_BTN_PIN) == LOW) delay(10);
          break;
        }
        delay(15);
      }

      if (!longTriggered) {
        onVoiceTrigger();
      }
      restoreRgbState();
    }
  }

  // 6. Read live INMP441 audio block (when enabled) & update OLED dashboard
#if MIC_ALWAYS_LISTEN
  int16_t block[256];
  readMicSamples16(block, 256);
#else
  delay(5);
#endif

  static uint32_t lastOledMs = 0;
  const uint32_t oledIntervalMs = MIC_ALWAYS_LISTEN ? 60 : 250;
  if (oledOk && (now - lastOledMs >= oledIntervalMs)) {
    lastOledMs = now;
    drawLiveDashboard();
  }

  // 7. 1-second diagnostic line
  if (now - lastSerialLogMs >= 1000) {
    lastSerialLogMs = now;
    String wifiInfo = (WiFi.status() == WL_CONNECTED)
                        ? WiFi.localIP().toString()
                        : (apPortalActive ? String("AP:192.168.4.1") : String("Connecting"));
#if MIC_ALWAYS_LISTEN
    Serial.printf("Status | WiFi:%s | OLED:%s | MIC:%s (Ch:%s, Vol:%3d%%) | SPK:%s\n",
                  wifiInfo.c_str(),
                  oledOk ? "OK" : "FAIL",
                  micSignalAlive ? "OK" : "CHECK_WIRES",
                  micChannelNote,
                  micLevelPct,
                  spkInitOk ? "OK" : "FAIL");
#else
    Serial.printf("Status | WiFi:%s | OLED:%s | MIC:IDLE | SPK:%s\n",
                  wifiInfo.c_str(),
                  oledOk ? "OK" : "FAIL",
                  spkInitOk ? "OK" : "FAIL");
#endif
  }
}
