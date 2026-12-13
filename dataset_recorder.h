#pragma once

#include "board_config.h"
#include "audio_io.h"
#include "oled_ui.h"
#include "wake_word.h"

// Temporary helper web endpoint (/record) to capture clean 16 kHz mono WAV
// directly from the ESP32-S3 INMP441 microphone into PSRAM for wake-word training.

static constexpr uint32_t DS_REC_TARGET_SEC = 90;
static constexpr size_t DS_REC_KEEP_PSRAM_BYTES = 512 * 1024; // Leave 512 KB PSRAM free

static uint8_t *dsWavBuf = nullptr;
static int16_t *dsPcmBuf = nullptr;
static size_t dsMaxSamples = 0;
static size_t dsWrittenSamples = 0;
static bool dsRecording = false;
static bool dsHasData = false;
static int32_t dsPeakAbs = 0;
static int dsLastLevelPct = 0;
static uint32_t dsLastOledMs = 0;
static bool dsPausedWake = false;

static void dsFreeBuffer() {
  if (dsWavBuf) {
    free(dsWavBuf);
    dsWavBuf = nullptr;
    dsPcmBuf = nullptr;
  }
  dsMaxSamples = 0;
  dsWrittenSamples = 0;
  dsHasData = false;
  dsPeakAbs = 0;
}

static void dsFinishRecording() {
  if (!dsRecording) return;
  dsRecording = false;
  if (dsWavBuf && dsWrittenSamples > 0) {
    buildWavHeader(dsWavBuf, (uint32_t)(dsWrittenSamples * sizeof(int16_t)), SAMPLE_RATE);
    dsHasData = true;
    Serial.printf("[DS-REC] Stopped: %.2fs (%u samples, peak=%ld)\n",
                  (double)dsWrittenSamples / SAMPLE_RATE,
                  (unsigned)dsWrittenSamples,
                  (long)dsPeakAbs);
  }
  if (!wakeEngineRunning) {
    stopMicInput();
  }
  restoreRgbState();
  drawLiveDashboard();
}

static void dsResumeWakeIfNeeded() {
  if (dsPausedWake) {
    dsPausedWake = false;
    delay(150);
    resumeWakeWord();
  }
}

static String buildRecordPageHtml() {
  String p;
  p.reserve(3200);
  p += "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
  p += "<title>ESP32 Dataset Recorder</title><style>";
  p += "body{font-family:system-ui,-apple-system,sans-serif;background:#0f172a;color:#e2e8f0;margin:0;padding:18px}";
  p += ".card{max-width:460px;margin:0 auto;background:#1e293b;border:1px solid #334155;border-radius:14px;padding:20px}";
  p += "h2{margin:0 0 6px;font-size:20px}.sub{color:#94a3b8;font-size:13px;margin:0 0 16px}";
  p += "label{display:block;font-size:13px;color:#cbd5e1;margin-bottom:6px}";
  p += "input{width:100%;box-sizing:border-box;padding:10px;border-radius:8px;border:1px solid #475569;background:#0f172a;color:#f8fafc;font-size:14px;margin-bottom:14px}";
  p += ".barWrap{height:12px;background:#0f172a;border-radius:99px;overflow:hidden;border:1px solid #334155;margin:10px 0 16px}";
  p += ".bar{height:100%;width:0%;background:#22c55e;transition:width .1s linear}";
  p += ".stat{font-size:14px;background:#0f172a;border-radius:8px;padding:10px 12px;margin-bottom:14px;border:1px solid #334155}";
  p += "button,a.btn{display:block;width:100%;box-sizing:border-box;text-align:center;text-decoration:none;border:0;border-radius:10px;padding:12px;font-size:15px;font-weight:600;cursor:pointer;margin-bottom:10px}";
  p += ".start{background:#ef4444;color:#fff}.stop{background:#3b82f6;color:#fff}.dl{background:#22c55e;color:#052e16}.back{background:#334155;color:#e2e8f0;font-size:13px}";
  p += "button:disabled{opacity:.45;cursor:not-allowed}";
  p += "</style></head><body><div class='card'>";
  p += "<h2>INMP441 WAV Recorder</h2>";
  p += "<p class='sub'>Records clean 16 kHz, 16-bit mono PCM WAV directly from your ESP32-S3 mic into PSRAM.</p>";
  p += "<label for='fname'>Clip name (no spaces)</label>";
  p += "<input id='fname' value='my_wake' maxlength='24' placeholder='my_wake or room_chatter'>";
  p += "<div class='stat' id='st'>Ready. Press Start Recording and speak toward INMP441.</div>";
  p += "<div class='barWrap'><div class='bar' id='bar'></div></div>";
  p += "<button class='start' id='startBtn' onclick='doStart()'>&#x25CF; Start Recording</button>";
  p += "<button class='stop' id='stopBtn' onclick='doStop()' disabled>&#x25A0; Stop Recording</button>";
  p += "<a class='btn dl' id='dlBtn' href='/record/download?name=my_wake' style='display:none'>&#x2B07; Download WAV</a>";
  p += "<a class='btn back' href='/'>&larr; Back to Settings Portal</a>";
  p += "</div><script>";
  p += "var t=null;function updateDl(){var n=encodeURIComponent((document.getElementById('fname').value||'my_wake').replace(/[^a-zA-Z0-9_-]/g,'_'));document.getElementById('dlBtn').href='/record/download?name='+n;}";
  p += "document.getElementById('fname').oninput=updateDl;";
  p += "function poll(){fetch('/record/status').then(r=>r.json()).then(d=>{";
  p += "document.getElementById('bar').style.width=(d.levelPct||0)+'%';";
  p += "if(d.recording){document.getElementById('st').innerHTML='<b>Recording...</b> '+d.elapsedSec.toFixed(1)+'s / '+d.maxSec+'s | Peak: '+d.levelPct+'%';";
  p += "document.getElementById('startBtn').disabled=true;document.getElementById('stopBtn').disabled=false;document.getElementById('dlBtn').style.display='none';}";
  p += "else{if(t){clearInterval(t);t=null;}document.getElementById('startBtn').disabled=false;document.getElementById('stopBtn').disabled=true;";
  p += "if(d.hasData){document.getElementById('st').innerHTML='<b>Saved in PSRAM:</b> '+d.durationSec.toFixed(2)+'s (16 kHz mono WAV ready)';updateDl();document.getElementById('dlBtn').style.display='block';}";
  p += "else{document.getElementById('st').innerHTML='Ready. Max duration: ~'+d.maxSec+'s.';}}";
  p += "}).catch(()=>{});}";
  p += "function doStart(){fetch('/record/start',{method:'POST'}).then(r=>r.json()).then(d=>{if(!d.ok){alert(d.error||'Failed');return;}if(t)clearInterval(t);t=setInterval(poll,250);poll();});}";
  p += "function doStop(){fetch('/record/stop',{method:'POST'}).then(r=>r.json()).then(()=>{poll();});}";
  p += "poll();</script></body></html>";
  return p;
}

inline void serviceDatasetRecorder() {
  if (!dsRecording || !dsPcmBuf) return;

  size_t remaining = dsMaxSamples - dsWrittenSamples;
  if (remaining == 0) {
    dsFinishRecording();
    return;
  }

  // Read up to 4 x 256-sample chunks per loop pass to keep Wi-Fi responsive
  for (int c = 0; c < 4 && remaining > 0; c++) {
    size_t want = (remaining > 256) ? 256 : remaining;
    size_t got = readMicSamples16(&dsPcmBuf[dsWrittenSamples], want);
    if (got == 0) break;

    for (size_t i = 0; i < got; i++) {
      int32_t a = abs((int32_t)dsPcmBuf[dsWrittenSamples + i]);
      if (a > dsPeakAbs) dsPeakAbs = a;
    }
    dsWrittenSamples += got;
    remaining -= got;
    dsLastLevelPct = micLevelPct;
  }

  uint32_t now = millis();
  if (now - dsLastOledMs >= 200) {
    dsLastOledMs = now;
    uint32_t elMs = (uint32_t)((dsWrittenSamples * 1000ULL) / SAMPLE_RATE);
    uint32_t maxMs = (uint32_t)((dsMaxSamples * 1000ULL) / SAMPLE_RATE);
    drawRecordingScreen(elMs, maxMs, dsLastLevelPct);
  }

  if (dsWrittenSamples >= dsMaxSamples) {
    dsFinishRecording();
  }
}

inline void setupDatasetRecorderRoutes() {
  webServer.on("/record", HTTP_GET, []() {
    markUserActivity();
    webServer.send(200, "text/html", buildRecordPageHtml());
  });

  webServer.on("/record/status", HTTP_GET, []() {
    uint32_t freePs = ESP.getFreePsram();
    size_t availBytes = (freePs > DS_REC_KEEP_PSRAM_BYTES) ? (freePs - DS_REC_KEEP_PSRAM_BYTES) : 0;
    uint32_t estMaxSec = dsMaxSamples > 0
                             ? (uint32_t)(dsMaxSamples / SAMPLE_RATE)
                             : (uint32_t)(availBytes / (SAMPLE_RATE * sizeof(int16_t)));
    if (estMaxSec > DS_REC_TARGET_SEC) estMaxSec = DS_REC_TARGET_SEC;
    float elapsed = (float)dsWrittenSamples / (float)SAMPLE_RATE;

    String json = "{\"recording\":" + String(dsRecording ? "true" : "false") +
                  ",\"elapsedSec\":" + String(elapsed, 2) +
                  ",\"durationSec\":" + String(elapsed, 2) +
                  ",\"maxSec\":" + String(estMaxSec) +
                  ",\"levelPct\":" + String(dsRecording ? dsLastLevelPct : 0) +
                  ",\"hasData\":" + String(dsHasData ? "true" : "false") + "}";
    webServer.send(200, "application/json", json);
  });

  webServer.on("/record/start", HTTP_POST, []() {
    markUserActivity();
    if (dsRecording) {
      webServer.send(200, "application/json", "{\"ok\":true}");
      return;
    }

    dsFreeBuffer();
    if (wakeEngineRunning && !wakeEnginePaused) {
      pauseWakeWord();
      dsPausedWake = true;
    }

    size_t freePs = ESP.getFreePsram();
    size_t targetBytes = WAV_HEADER_SIZE + (DS_REC_TARGET_SEC * SAMPLE_RATE * sizeof(int16_t));
    if (freePs <= DS_REC_KEEP_PSRAM_BYTES + WAV_HEADER_SIZE + (SAMPLE_RATE * 4 * sizeof(int16_t))) {
      dsResumeWakeIfNeeded();
      webServer.send(500, "application/json", "{\"ok\":false,\"error\":\"Not enough free PSRAM\"}");
      return;
    }
    size_t safeBytes = freePs - DS_REC_KEEP_PSRAM_BYTES;
    if (targetBytes > safeBytes) targetBytes = safeBytes;
    // Align sample count to 256 samples
    size_t maxSamp = ((targetBytes - WAV_HEADER_SIZE) / sizeof(int16_t)) & ~((size_t)255);
    size_t allocBytes = WAV_HEADER_SIZE + maxSamp * sizeof(int16_t);

    dsWavBuf = (uint8_t *)ps_malloc(allocBytes);
    if (!dsWavBuf) {
      dsResumeWakeIfNeeded();
      webServer.send(500, "application/json", "{\"ok\":false,\"error\":\"ps_malloc failed\"}");
      return;
    }
    dsPcmBuf = (int16_t *)(dsWavBuf + WAV_HEADER_SIZE);
    dsMaxSamples = maxSamp;
    dsWrittenSamples = 0;
    dsPeakAbs = 0;
    dsHasData = false;

    if (!micActive && !startMicInput()) {
      dsFreeBuffer();
      dsResumeWakeIfNeeded();
      webServer.send(500, "application/json", "{\"ok\":false,\"error\":\"INMP441 init failed\"}");
      return;
    }

    int16_t warmup[256];
    for (int i = 0; i < 6; i++) {
      readMicSamples16(warmup, 256);
    }

    rgbLedWrite(RGB_PIN, BRIGHTNESS, 0, 0);
    dsRecording = true;
    dsLastOledMs = 0;
    Serial.printf("[DS-REC] Started (max %.1fs, buf=%u KB in PSRAM)\n",
                  (double)dsMaxSamples / SAMPLE_RATE,
                  (unsigned)(allocBytes / 1024));
    webServer.send(200, "application/json",
                   "{\"ok\":true,\"maxSec\":" + String((unsigned)(dsMaxSamples / SAMPLE_RATE)) + "}");
  });

  webServer.on("/record/stop", HTTP_POST, []() {
    markUserActivity();
    dsFinishRecording();
    float dur = (float)dsWrittenSamples / (float)SAMPLE_RATE;
    String json = "{\"ok\":true,\"durationSec\":" + String(dur, 2) +
                  ",\"samples\":" + String((unsigned)dsWrittenSamples) +
                  ",\"peak\":" + String((long)dsPeakAbs) + "}";
    webServer.send(200, "application/json", json);
  });

  webServer.on("/record/download", HTTP_GET, []() {
    markUserActivity();
    if (dsRecording) {
      dsFinishRecording();
    }
    if (!dsHasData || !dsWavBuf || dsWrittenSamples == 0) {
      webServer.send(404, "text/plain", "No recording available.");
      return;
    }

    String name = webServer.hasArg("name") ? webServer.arg("name") : "my_wake";
    String clean = "";
    for (size_t i = 0; i < name.length() && clean.length() < 24; i++) {
      char c = name[i];
      if (isalnum((unsigned char)c) || c == '_' || c == '-') clean += c;
    }
    if (clean.length() == 0) clean = "my_wake";

    size_t totalBytes = WAV_HEADER_SIZE + dsWrittenSamples * sizeof(int16_t);
    webServer.sendHeader("Content-Disposition", "attachment; filename=\"" + clean + ".wav\"");
    webServer.sendHeader("Cache-Control", "no-store");
    webServer.setContentLength(totalBytes);
    webServer.send(200, "audio/wav", "");

    WiFiClient client = webServer.client();
    const size_t chunk = 4096;
    size_t sent = 0;
    while (sent < totalBytes && client.connected()) {
      size_t n = totalBytes - sent;
      if (n > chunk) n = chunk;
      int w = client.write(dsWavBuf + sent, n);
      if (w <= 0) break;
      sent += (size_t)w;
      delay(0);
    }
    client.flush();

    Serial.printf("[DS-REC] Downloaded %s.wav (%u / %u bytes)\n",
                  clean.c_str(), (unsigned)sent, (unsigned)totalBytes);
    dsFreeBuffer();
    dsResumeWakeIfNeeded();
  });
}
