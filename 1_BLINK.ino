/*
  ESP32-S3 N16R8 Core Development Board - Modular Desktop Voice Chatbot Firmware
  Tabs in 1_BLINK/:
    - board_config.h   : Pins, feature flags, audio constants, shared state
    - oled_ui.h        : SH1106G I2C OLED auto-scanner & dashboard UI
    - audio_io.h       : INMP441 I2S Mic & MAX98357A I2S Amp helpers
    - storage_portal.h : NVS Preferences, Captive DNS, Wi-Fi & API Web Config Portal
    - gemini_client.h  : TLS HTTPS Gemini audio-to-text client & multi-turn history

  Features:
    1. Wi-Fi Station + Web Configuration Portal (NVS Flash Persistent):
       - Connects to saved Wi-Fi (or optional fallback) and displays IP on OLED
       - Automatically opens "ESP32-S3-Setup" AP at http://192.168.4.1 if unconfigured/unreachable
       - Web UI remains accessible at http://<ESP-LAN-IP>/ once connected
       - Hold BOOT button (GPIO 0) for 3 seconds (or send 'w' in Serial) to open Wi-Fi Setup AP anytime
    2. Onboard WS2812 RGB LED (GPIO 48) -> Status indicator (Config=Red, Ready=Green 7s then Off, Not Ready=Blue after 10s)
    3. SH1106G I2C OLED (SDA=8, SCL=9 + Auto-Pin Scanner & Live Hot-Plug Recovery)
    4. INMP441 I2S Mic (WS=4, SCK=5, SD=6) -> Live listening paused by default (MIC_ALWAYS_LISTEN 0); active on demand
    5. MAX98357A I2S Amp (DIN=7, BCLK=15, LRC=16, optional SD=17/3V3)
       -> Short-press BOOT button (GPIO 0) anytime to trigger voice capture
*/

#include "board_config.h"
#include "oled_ui.h"
#include "audio_io.h"
#include "wake_word.h"
#include "storage_portal.h"
#include "gemini_client.h"
#include "mp3_player.h"
#include "relay_client.h"

// Common entry point for both BOOT short-press (Stages 0-6) and Wake-Word (Stage 7)
void onVoiceTrigger(bool useVadAutoStop = false) {
  if (savedBackendMode == BACKEND_V2_RELAY) {
    runVoiceToRelay(useVadAutoStop);
  } else {
    runVoiceToGemini(useVadAutoStop);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

  // Drive GPIO 17 HIGH so MAX98357A 'SD' pin can optionally connect here to force unmute
  pinMode(SPK_SD_MODE_PIN, OUTPUT);
  digitalWrite(SPK_SD_MODE_PIN, HIGH);

  bootMs = millis();
  lastActivityMs = bootMs;
  rgbLedWrite(RGB_PIN, 0, 0, 0);
  curLedR = 0;
  curLedG = 0;
  curLedB = 0;

  delay(800);
  Serial.println("\n=============================================");
  Serial.println("  ESP32-S3 N16R8 Audio + OLED + Wi-Fi Portal");
  Serial.println("=============================================");

  const size_t wavBufBytes = WAV_HEADER_SIZE + (REC_SAMPLES * sizeof(int16_t));
  wavBuffer = (uint8_t *)ps_malloc(wavBufBytes);
  if (!wavBuffer) {
    wavBuffer = (uint8_t *)malloc(wavBufBytes);
  }
  if (wavBuffer) {
    recBuffer = (int16_t *)(wavBuffer + WAV_HEADER_SIZE);
  }
  Serial.printf("[MEM]  PSRAM:%s | Free Heap: %u B | Free PSRAM: %u B | WavBuf: %u KB\n",
                psramFound() ? "OK" : "OFF",
                (unsigned)ESP.getFreeHeap(),
                (unsigned)ESP.getFreePsram(),
                wavBuffer ? (unsigned)(wavBufBytes / 1024) : 0U);
  if (!psramFound()) {
    Serial.println("[MEM] WARNING: PSRAM NOT ENABLED! In Arduino IDE set: Tools -> PSRAM -> \"OPI PSRAM\"");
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
  loadApiConfig();

  if (savedApiKey.length() > 0) {
    Serial.printf("[API]  Gemini Key: SET (%s) | Model:%s | Voice:%s | TTS:%s | Vol:%u%%\n",
                  maskApiKey(savedApiKey).c_str(),
                  savedChatModel.c_str(),
                  savedVoiceName.c_str(),
                  savedTtsEnabled ? "ON" : "OFF",
                  (unsigned)speakerVolumePct);
  } else {
    Serial.println("[API]  Gemini Key: NOT SET (open web portal to configure)");
  }

  if (savedSsid.length() > 0) {
    drawStatusMessage("WIFI CONNECTING", "Please wait", savedSsid.c_str());
    startStaConnection(savedSsid, savedPass);
  } else {
    drawStatusMessage("CONFIG: WiFi & API", "192.168.4.1", "Join: ESP32-S3-Setup");
    startSetupPortal("Welcome! Select your 2.4 GHz Wi-Fi network and enter your Gemini API key.");
    drawConfigModeScreen();
  }

  setupWebServerRoutes();
  updateStatusLed(true);

  if (!apPortalActive && savedWakeMode != WAKE_MODE_OFF) {
    initWakeWord();
  }

  Serial.println("  Controls: Short BOOT / Wake Word = Ask Gemini | Hold BOOT 3s ('w') = Config | 'h' = Help");
}

void printHelpMenu() {
  Serial.println("\n============= CONTROLS & CONFIG =============");
  Serial.println("  Wake Word    : Say wake phrase (default: \"Hey Jarvis\" / \"Jarvis\")");
  Serial.println("  BOOT Short   : Ask Gemini (press again to stop early)");
  Serial.println("  BOOT Hold 3s : Open/Exit Wi-Fi & API Config Mode");
  Serial.println("  't' : Gemini text ping | 'v' : Gemini TTS test | 'p' : cPanel MP3 test");
  Serial.println("  'r' : Local mic->spk   | 'c' : Clear chat memory");
  Serial.println("  'k' : Pause/Resume wake| 'm' : Switch Hi ESP <-> Custom | 's' : Status | 'w' : Config | 'b' : Chime | '+'/'-' : Vol");
  Serial.printf("  Config -> Mode:%s | Model:%s | Voice:%s | TTS:%s | Vol:%u%% | Wake:%s (%s)\n",
                savedBackendMode == BACKEND_V2_RELAY ? "V2-RELAY" : "V1-DIRECT",
                savedChatModel.c_str(), savedVoiceName.c_str(),
                savedTtsEnabled ? "ON" : "OFF", (unsigned)speakerVolumePct,
                wakeModeShortName(), savedWakePhrases.c_str());
  Serial.printf("  Memory -> FreeHeap:%u B (Min:%u B) | FreePSRAM:%u B | Turns:%lu\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                (unsigned)ESP.getFreePsram(), (unsigned long)totalVoiceTurns);
  Serial.println("=============================================\n");
}

void printCurrentStatus() {
  String wifiInfo = (WiFi.status() == WL_CONNECTED)
                      ? WiFi.localIP().toString()
                      : (apPortalActive ? String("AP:192.168.4.1") : String("Connecting"));
  const char *wakeState = !wakeEngineRunning ? "OFF" : (wakeEnginePaused ? "PAUSED" : wakeModeShortName());
#if MIC_ALWAYS_LISTEN
  Serial.printf("Status | WiFi:%s | OLED:%s | MIC:%s (Ch:%s, Vol:%3d%%) | SPK:%s | API:%s | WAKE:%s\n",
                wifiInfo.c_str(),
                oledOk ? "OK" : "FAIL",
                micSignalAlive ? "OK" : "CHECK_WIRES",
                micChannelNote,
                micLevelPct,
                spkInitOk ? "OK" : "FAIL",
                savedApiKey.length() > 0 ? "SET" : "NONE",
                wakeState);
#else
  Serial.printf("Status | WiFi:%s | OLED:%s | MIC:IDLE | SPK:%s | API:%s | MODE:%s | WAKE:%s\n",
                wifiInfo.c_str(),
                oledOk ? "OK" : "FAIL",
                spkInitOk ? "OK" : "FAIL",
                savedApiKey.length() > 0 ? "SET" : "NONE",
                savedBackendMode == BACKEND_V2_RELAY ? "V2" : "V1",
                wakeState);
#endif
}

void loop() {
  uint32_t now = millis();

  // 1. Handle Web Portal, Captive DNS, and Non-Blocking Wi-Fi Reconnects
  updateWiFiManager();

  // 2. Serial commands: 't' = API ping, 'v' = TTS test, 'r' = local rec/play, 'c' = clear chat, 's' = status, 'w' = Config AP, 'b' = chime
  while (Serial.available()) {
    char cmd = (char)Serial.read();
    markUserActivity();
    if (cmd == 'b' || cmd == 'B') {
      Serial.println(">>> Playing Speaker Test Chime... <<<");
      playStartupChime();
    } else if (cmd == 'r' || cmd == 'R') {
      pauseWakeWord();
      runRecordAndPlaybackTest();
      restoreRgbState();
      delay(WAKE_POST_SPEAK_COOLDOWN_MS);
      resumeWakeWord();
    } else if (cmd == 't' || cmd == 'T') {
      pauseWakeWord();
      runGeminiPingTest();
      restoreRgbState();
      resumeWakeWord();
    } else if (cmd == 'v' || cmd == 'V') {
      pauseWakeWord();
      runGeminiTtsTest();
      restoreRgbState();
      delay(WAKE_POST_SPEAK_COOLDOWN_MS);
      resumeWakeWord();
    } else if (cmd == 'p' || cmd == 'P') {
      pauseWakeWord();
      runRelayTtsTest();
      restoreRgbState();
      delay(WAKE_POST_SPEAK_COOLDOWN_MS);
      resumeWakeWord();
    } else if (cmd == 'k' || cmd == 'K') {
      if (!wakeEngineRunning) {
        if (savedWakeMode == WAKE_MODE_OFF) {
          Serial.println("[WAKE] Wake word is OFF in Web Portal.");
        } else {
          initWakeWord();
        }
      } else if (wakeEnginePaused) {
        resumeWakeWord();
      } else {
        pauseWakeWord();
        Serial.println("[WAKE] Paused by Serial ('k').");
      }
    } else if (cmd == 'm' || cmd == 'M') {
      uint8_t nextMode = (savedWakeMode == WAKE_MODE_HIESP) ? WAKE_MODE_CUSTOM : WAKE_MODE_HIESP;
      saveApiConfig(savedApiKey, savedChatModel, savedVoiceName, savedTtsEnabled,
                    speakerVolumePct, nextMode, savedWakePhrases);
      if (wakeEngineRunning) {
        pauseWakeWord();
        sr_set_mode(nextMode == WAKE_MODE_HIESP ? SR_MODE_WAKEWORD : SR_MODE_COMMAND);
        resumeWakeWord();
      } else if (!apPortalActive) {
        initWakeWord();
      }
      Serial.printf("[WAKE] Switched mode to: %s\n",
                    nextMode == WAKE_MODE_HIESP ? "Hi ESP (WakeNet9)" : savedWakePhrases.c_str());
    } else if (cmd == 'c' || cmd == 'C') {
      clearChatHistory();
      relayClearHistoryPending = true;
      Serial.println("[CHAT] Conversation history cleared (V1 + V2 relay).");
    } else if (cmd == 's' || cmd == 'S') {
      printCurrentStatus();
    } else if (cmd == 'h' || cmd == 'H' || cmd == '?') {
      printHelpMenu();
    } else if (cmd == '+' || cmd == '=') {
      int v = (int)speakerVolumePct + 10;
      if (v > 100) v = 100;
      saveApiConfig(savedApiKey, savedChatModel, savedVoiceName, savedTtsEnabled, (uint8_t)v);
      Serial.printf("[SPK] Volume: %u%%\n", (unsigned)speakerVolumePct);
      playTone(659.25f, 80, 12000);
    } else if (cmd == '-' || cmd == '_') {
      int v = (int)speakerVolumePct - 10;
      if (v < 10) v = 10;
      saveApiConfig(savedApiKey, savedChatModel, savedVoiceName, savedTtsEnabled, (uint8_t)v);
      Serial.printf("[SPK] Volume: %u%%\n", (unsigned)speakerVolumePct);
      playTone(523.25f, 80, 12000);
    } else if (cmd == 'w' || cmd == 'W') {
      pauseWakeWord();
      triggerWiFiSetupMode();
    }
  }

  // 2b. Hands-free Wake Word Trigger (Stage 7)
  if (wakeTriggered && !apPortalActive) {
    markUserActivity();
    String matched = getActiveWakeLabel();
    wakeTriggered = false;
    Serial.printf("\n[WAKE] Triggered by \"%s\"!\n", matched.c_str());
    pauseWakeWord();
    playWakeChime();
    onVoiceTrigger(true);
    restoreRgbState();
    markUserActivity();
    delay(WAKE_POST_SPEAK_COOLDOWN_MS);
    resumeWakeWord();
  }

  // 3. Hot-plug retry for OLED every 3 seconds if disconnected at boot
  if (!oledOk && (now - lastOledRetryMs >= 3000)) {
    lastOledRetryMs = now;
    tryAutoInitOled(false);
  }

  // 4. Status RGB LED: Config=RED | WiFi+API OK=GREEN 7s then OFF | Not OK after 10s=BLUE
  updateStatusLed();

  // 5. BOOT Button (GPIO 0): Short Press (<2s) = Voice Trigger (or exit Config) | Long Hold (>=3s) = Config Mode
  if (digitalRead(BOOT_BTN_PIN) == LOW) {
    delay(40);
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      uint32_t pressStart = millis();
      bool longTriggered = false;
      int lastCountdownSec = -1;

      while (digitalRead(BOOT_BTN_PIN) == LOW) {
        uint32_t heldMs = millis() - pressStart;
        if (heldMs >= 600 && heldMs < 3000) {
          int remSec = (int)((3000 - heldMs + 999) / 1000);
          if (remSec != lastCountdownSec) {
            lastCountdownSec = remSec;
            char line2[28];
            if (apPortalActive && WiFi.status() == WL_CONNECTED) {
              snprintf(line2, sizeof(line2), "Exiting in %ds...", remSec);
              drawStatusMessage("HOLD BOOT (3s)", "Exit Config", line2);
            } else {
              snprintf(line2, sizeof(line2), "WiFi & API in %ds...", remSec);
              drawStatusMessage("HOLD BOOT (3s)", "Config Mode", line2);
            }
          }
        }
        if (heldMs >= 3000) {
          longTriggered = true;
          if (apPortalActive && WiFi.status() == WL_CONNECTED) {
            stopSetupPortal();
            playTone(659.25f, 90, 12000);
            drawLiveDashboard();
            if (savedWakeMode != WAKE_MODE_OFF) {
              if (wakeEngineRunning) resumeWakeWord();
              else initWakeWord();
            }
          } else {
            pauseWakeWord();
            triggerWiFiSetupMode();
          }
          while (digitalRead(BOOT_BTN_PIN) == LOW) delay(10);
          delay(120); // Debounce mechanical release so it cannot immediately exit Config Mode
          break;
        }
        delay(15);
      }

      if (!longTriggered) {
        if (apPortalActive) {
          if (WiFi.status() == WL_CONNECTED && (millis() - apEnteredAtMs >= 1500UL)) {
            stopSetupPortal();
            playTone(659.25f, 90, 12000);
            drawLiveDashboard();
            if (savedWakeMode != WAKE_MODE_OFF) {
              if (wakeEngineRunning) resumeWakeWord();
              else initWakeWord();
            }
          } else {
            drawConfigModeScreen();
          }
        } else {
          pauseWakeWord();
          onVoiceTrigger(false);
          delay(WAKE_POST_SPEAK_COOLDOWN_MS);
          resumeWakeWord();
        }
      }
      restoreRgbState();
      markUserActivity();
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
  if (oledOk && !pendingReboot && (now - lastOledMs >= oledIntervalMs)) {
    lastOledMs = now;
    drawLiveDashboard();
  }

  // 7. Diagnostic status line (prints only when status changes, or on Serial 's')
  if (now - lastSerialLogMs >= 1000) {
    lastSerialLogMs = now;
    static String lastPrintedStatus = "";
    String wifiInfo = (WiFi.status() == WL_CONNECTED)
                        ? WiFi.localIP().toString()
                        : (apPortalActive ? String("AP:192.168.4.1") : String("Connecting"));
    String curStatus = "WiFi:" + wifiInfo +
                       " | OLED:" + String(oledOk ? "OK" : "FAIL") +
                       " | SPK:" + String(spkInitOk ? "OK" : "FAIL") +
                       " | API:" + String(savedApiKey.length() > 0 ? "SET" : "NONE") +
                       " | WAKE:" + String(!wakeEngineRunning ? "OFF" : (wakeEnginePaused ? "PAUSED" : wakeModeShortName()));
    if (curStatus != lastPrintedStatus) {
      lastPrintedStatus = curStatus;
      printCurrentStatus();
    }
  }
}
