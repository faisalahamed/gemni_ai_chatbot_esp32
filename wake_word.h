#pragma once

#include "board_config.h"
#include "audio_io.h"

#if WAKE_WORD_ENABLED
#include <ESP_SR.h>
#include "esp_partition.h"
extern "C" {
#include "flite_g2p.h"
}

static constexpr size_t MAX_CUSTOM_WAKE_PHRASES = 4;
static sr_cmd_t customWakeCmds[MAX_CUSTOM_WAKE_PHRASES];
static size_t customWakeCmdCount = 0;
static volatile int wakeMatchedIdx = -1;
static volatile uint32_t wakeTimeoutCount = 0;
static volatile uint32_t wakeFeedCalls = 0;

inline const char *wakeModeShortName() {
  if (savedWakeMode == WAKE_MODE_HIESP) return "HIESP";
  if (savedWakeMode == WAKE_MODE_CUSTOM) return "CUSTOM";
  return "OFF";
}

inline String getActiveWakeLabel() {
  if (savedWakeMode == WAKE_MODE_HIESP) return String("Hi ESP");
  if (wakeMatchedIdx >= 0 && (size_t)wakeMatchedIdx < customWakeCmdCount) {
    return String(customWakeCmds[wakeMatchedIdx].str);
  }
  return (customWakeCmdCount > 0) ? String(customWakeCmds[0].str) : String("Hey Jarvis");
}

static void buildCustomWakeCommands() {
  customWakeCmdCount = 0;
  String src = savedWakePhrases;
  src.trim();
  if (src.length() == 0) {
    src = DEFAULT_WAKE_PHRASES;
  }

  int start = 0;
  while (start <= (int)src.length() && customWakeCmdCount < MAX_CUSTOM_WAKE_PHRASES) {
    int comma = src.indexOf(',', start);
    String item = (comma < 0) ? src.substring(start) : src.substring(start, comma);
    item.trim();

    if (item.length() > 0) {
      customWakeCmds[customWakeCmdCount].command_id = (int)customWakeCmdCount;
      strlcpy(customWakeCmds[customWakeCmdCount].str, item.c_str(), SR_CMD_STR_LEN_MAX);
      customWakeCmdCount++;
    }
    if (comma < 0) break;
    start = comma + 1;
  }

  if (customWakeCmdCount == 0) {
    customWakeCmds[0].command_id = 0;
    strlcpy(customWakeCmds[0].str, "Hey Jarvis", SR_CMD_STR_LEN_MAX);
    customWakeCmdCount = 1;
  }
}

static esp_err_t srMicFillCallback(void *arg, void *out, size_t len, size_t *bytes_read, uint32_t timeout_ms) {
  (void)arg;
  (void)timeout_ms;

  if (!out || !bytes_read || len == 0) {
    return ESP_FAIL;
  }

  if (wakeFeedPaused || !micActive) {
    memset(out, 0, len);
    *bytes_read = len;
    vTaskDelay(pdMS_TO_TICKS(15));
    return ESP_OK;
  }

  wakeFeedInFlight = true;
  int16_t *dst = (int16_t *)out;
  size_t totalSamples = len / sizeof(int16_t);
  size_t done = 0;

  while (done < totalSamples && !wakeFeedPaused) {
    size_t chunk = totalSamples - done;
    if (chunk > 256) chunk = 256;
    size_t got = readMicSamples16(dst + done, chunk);
    if (got == 0) {
      vTaskDelay(pdMS_TO_TICKS(5));
      break;
    }
    done += got;
  }

  if (done < totalSamples) {
    memset(dst + done, 0, (totalSamples - done) * sizeof(int16_t));
  }
  *bytes_read = totalSamples * sizeof(int16_t);
  wakeFeedCalls++;
  wakeFeedInFlight = false;
  return ESP_OK;
}

static void onSrWakeEvent(void *arg, sr_event_t event, int command_id, int phrase_id) {
  (void)arg;
  (void)command_id;

  if (wakeFeedPaused || wakeTriggered) {
    return;
  }

  switch (event) {
    case SR_EVENT_WAKEWORD:
      if (savedWakeMode == WAKE_MODE_HIESP) {
        wakeMatchedIdx = -1;
        wakeTriggered = true;
        sr_set_mode(SR_MODE_OFF);
      }
      break;

    case SR_EVENT_COMMAND:
      if (savedWakeMode == WAKE_MODE_CUSTOM) {
        wakeMatchedIdx = phrase_id;
        wakeTriggered = true;
        sr_set_mode(SR_MODE_OFF);
      }
      break;

    case SR_EVENT_TIMEOUT:
      wakeTimeoutCount++;
      if (wakeTimeoutCount == 1) {
        Serial.printf("[WAKE] MultiNet listening active (feedCalls=%lu, micLvl=%d%%)\n",
                      (unsigned long)wakeFeedCalls, micLevelPct);
      }
      if (savedWakeMode == WAKE_MODE_CUSTOM && !wakeFeedPaused && !wakeTriggered) {
        sr_set_mode(SR_MODE_COMMAND);
      }
      break;

    default:
      break;
  }
}

inline bool initWakeWord() {
  if (apPortalActive) return false;
  if (wakeEngineRunning) return true;
  if (savedWakeMode == WAKE_MODE_OFF) return false;

  const esp_partition_t *modelPart =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "model");
  if (!modelPart) {
    Serial.println("[WAKE] Error: 'model' partition not found! Select Tools -> Partition Scheme -> ESP SR 16M.");
    return false;
  }

  if (!startMicInput()) {
    Serial.println("[WAKE] Error: INMP441 I2S mic init failed.");
    return false;
  }

  // Warm up a few frames so DC offset settles before feeding ESP_SR
  int16_t warmup[256];
  for (int i = 0; i < 6; i++) {
    readMicSamples16(warmup, 256);
  }

  buildCustomWakeCommands();
  wakeTriggered = false;
  wakeFeedPaused = false;
  wakeEnginePaused = false;
  wakeTimeoutCount = 0;
  wakeFeedCalls = 0;

  for (size_t i = 0; i < customWakeCmdCount; i++) {
    char *ph = flite_g2p(customWakeCmds[i].str, 1);
    Serial.printf("[WAKE] Phrase[%u]: \"%s\" -> phonemes: %s\n",
                  (unsigned)i, customWakeCmds[i].str, ph ? ph : "(NULL!)");
    if (ph) free(ph);
  }

  // Always start in SR_MODE_WAKEWORD then switch to SR_MODE_COMMAND when CUSTOM,
  // so esp32-hal-sr properly calls disable_wakenet() on AFE.
  esp_err_t err = sr_start(srMicFillCallback, nullptr, SR_CHANNELS_MONO, SR_MODE_WAKEWORD, "M",
                           customWakeCmds, customWakeCmdCount, onSrWakeEvent, nullptr);
  if (err != ESP_OK) {
    Serial.printf("[WAKE] sr_start failed: err=0x%x\n", (unsigned)err);
    stopMicInput();
    return false;
  }
  if (savedWakeMode == WAKE_MODE_CUSTOM) {
    sr_set_mode(SR_MODE_COMMAND);
  }

  wakeEngineRunning = true;
  if (savedWakeMode == WAKE_MODE_HIESP) {
    Serial.println("[WAKE] Listening offline (WakeNet9: \"Hi ESP\")");
  } else {
    Serial.printf("[WAKE] Listening offline (MultiNet7 custom phrases: \"%s\")\n", savedWakePhrases.c_str());
  }
  return true;
}

inline void pauseWakeWord() {
  if (!wakeEngineRunning || wakeEnginePaused) return;
  wakeFeedPaused = true;
  sr_set_mode(SR_MODE_OFF);
  sr_pause();

  uint32_t waitStart = millis();
  while (wakeFeedInFlight && (millis() - waitStart < 120)) {
    delay(2);
  }
  wakeEnginePaused = true;
}

inline void resumeWakeWord() {
  if (!wakeEngineRunning || !wakeEnginePaused) return;
  if (savedWakeMode == WAKE_MODE_OFF || apPortalActive) return;

  if (!micActive) {
    startMicInput();
  }
  int16_t warmup[256];
  for (int i = 0; i < 4; i++) {
    readMicSamples16(warmup, 256);
  }

  wakeTriggered = false;
  wakeFeedPaused = false;
  sr_mode_t activeMode = (savedWakeMode == WAKE_MODE_HIESP) ? SR_MODE_WAKEWORD : SR_MODE_COMMAND;
  sr_set_mode(activeMode);
  sr_resume();
  wakeEnginePaused = false;
  Serial.printf("[WAKE] Resumed (%s)\n", wakeModeShortName());
}

inline void stopWakeWord() {
  if (!wakeEngineRunning) return;
  wakeFeedPaused = true;
  sr_set_mode(SR_MODE_OFF);
  if (wakeEnginePaused) {
    // Unblock feed/detect tasks before sr_stop() waits on FEED_DELETED | DETECT_DELETED
    sr_resume();
    wakeEnginePaused = false;
  }
  sr_stop();
  wakeEngineRunning = false;
  wakeEnginePaused = false;
  wakeTriggered = false;
  wakeFeedPaused = false;
  stopMicInput();
  Serial.println("[WAKE] Stopped.");
}

#else
inline const char *wakeModeShortName() { return "OFF"; }
inline String getActiveWakeLabel() { return String(""); }
inline bool initWakeWord() { return false; }
inline void pauseWakeWord() {}
inline void resumeWakeWord() {}
inline void stopWakeWord() {}
#endif
