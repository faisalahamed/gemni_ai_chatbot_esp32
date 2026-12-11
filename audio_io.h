#pragma once

#include "board_config.h"
#include "oled_ui.h"

// ==================== SPEAKER OUTPUT =====================
inline int16_t applySpeakerVolume(int16_t sample) {
  // Smooth audio-taper blend: 20% -> 12% amp (-18 dB), 50% -> 37.5% (-8.5 dB), 100% -> 100% (0 dB)
  int32_t v = speakerVolumePct;
  int32_t gainQ = (50 * v * v + 5000 * v) / 100; // 0..10000
  return (int16_t)(((int64_t)sample * gainQ) / 10000LL);
}

void playTone(float freqHz, uint32_t durationMs, int16_t amplitude = 14000) {
  if (!spkInitOk)
    return;

  const size_t totalFrames = (SAMPLE_RATE * durationMs) / 1000;
  int16_t stereoChunk[256 * 2];
  size_t frameIdx = 0;

  while (frameIdx < totalFrames) {
    size_t n = totalFrames - frameIdx;
    if (n > 256)
      n = 256;

    for (size_t i = 0; i < n; i++) {
      size_t t = frameIdx + i;
      float env = 1.0f;
      size_t fadeFrames = SAMPLE_RATE / 100;
      if (t < fadeFrames)
        env = (float)t / fadeFrames;
      else if (totalFrames - t < fadeFrames)
        env = (float)(totalFrames - t) / fadeFrames;

      float angle = 2.0f * (float)M_PI * freqHz * ((float)t / SAMPLE_RATE);
      int16_t s = applySpeakerVolume((int16_t)(sinf(angle) * amplitude * env));
      stereoChunk[2 * i] = s;
      stereoChunk[2 * i + 1] = s;
    }
    i2sSpk.write((const uint8_t *)stereoChunk, n * 2 * sizeof(int16_t));
    frameIdx += n;
  }

  memset(stereoChunk, 0, sizeof(stereoChunk));
  i2sSpk.write((const uint8_t *)stereoChunk, sizeof(stereoChunk));
}

void playStartupChime() {
  playTone(523.25f, 150, 15000); // C5
  playTone(659.25f, 150, 15000); // E5
  playTone(783.99f, 220, 15000); // G5
}

void playWakeChime() {
  playTone(1046.50f, 75, 13000); // C6
  playTone(1318.51f, 95, 13000); // E6
}

void playPcm16Mono(const int16_t *samples, size_t count) {
  if (!spkInitOk || !samples || count == 0)
    return;

  int16_t stereoOut[256 * 2];
  size_t played = 0;
  while (played < count) {
    size_t n = count - played;
    if (n > 256)
      n = 256;
    for (size_t i = 0; i < n; i++) {
      int16_t s = applySpeakerVolume(samples[played + i]);
      stereoOut[2 * i] = s;
      stereoOut[2 * i + 1] = s;
    }
    i2sSpk.write((const uint8_t *)stereoOut, n * 2 * sizeof(int16_t));
    played += n;
  }
  memset(stereoOut, 0, sizeof(stereoOut));
  i2sSpk.write((const uint8_t *)stereoOut, sizeof(stereoOut));
}

void playTtsPcm16Mono(const int16_t *samples, size_t count, uint32_t sampleRate) {
  if (!spkInitOk || !samples || count == 0)
    return;

  if (sampleRate < 8000 || sampleRate > 48000) {
    sampleRate = 24000;
  }

  i2sSpk.configureTX(sampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);

  int16_t stereoOut[256 * 2];
  size_t played = 0;
  size_t fadeFrames = sampleRate / 100; // ~10ms click-free fade
  if (fadeFrames == 0) fadeFrames = 1;
  uint32_t startMs = millis();

  while (played < count) {
    size_t n = count - played;
    if (n > 256) n = 256;

    for (size_t i = 0; i < n; i++) {
      size_t idx = played + i;
      float env = 1.0f;
      if (idx < fadeFrames) {
        env = (float)idx / (float)fadeFrames;
      } else if ((count - idx) < fadeFrames) {
        env = (float)(count - idx) / (float)fadeFrames;
      }
      int16_t s = applySpeakerVolume((int16_t)((float)samples[idx] * env));
      stereoOut[2 * i]     = s;
      stereoOut[2 * i + 1] = s;
    }

    i2sSpk.write((const uint8_t *)stereoOut, n * 2 * sizeof(int16_t));
    played += n;
    oledReplyViewer.update();

    if ((millis() - startMs >= 250) && digitalRead(BOOT_BTN_PIN) == LOW) {
      delay(20);
      if (digitalRead(BOOT_BTN_PIN) == LOW) {
        while (digitalRead(BOOT_BTN_PIN) == LOW) delay(10);
        break;
      }
    }
  }

  memset(stereoOut, 0, sizeof(stereoOut));
  i2sSpk.write((const uint8_t *)stereoOut, sizeof(stereoOut));
  i2sSpk.configureTX(SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
}

// ==================== MIC READER & VAD ===================
bool startMicInput() {
  if (micActive)
    return true;
  i2sMic.setPins(MIC_SCK_PIN, MIC_WS_PIN, -1, MIC_SD_PIN);
  micInitOk = i2sMic.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT,
                           I2S_SLOT_MODE_STEREO);
  micActive = micInitOk;
  if (micActive) {
    dcOffset = 0;
  }
  return micActive;
}

void stopMicInput() {
  if (micActive) {
    i2sMic.end();
    micActive = false;
  }
  micLevelPct = 0;
  micPeakPct = 0;
}

size_t readMicSamples16(int16_t *outMono, size_t maxSamples) {
  if (!micInitOk || !micActive)
    return 0;

  static int32_t rawStereo[256 * 2];
  if (maxSamples > 256)
    maxSamples = 256;

  size_t bytesRead =
      i2sMic.readBytes((char *)rawStereo, maxSamples * 2 * sizeof(int32_t));
  size_t frames = bytesRead / (2 * sizeof(int32_t));
  if (frames == 0) {
    micSignalAlive = false;
    return 0;
  }

  int32_t minL = INT32_MAX, maxL = INT32_MIN;
  int32_t minR = INT32_MAX, maxR = INT32_MIN;

  for (size_t i = 0; i < frames; i++) {
    int32_t l24 = rawStereo[2 * i] >> 8;
    int32_t r24 = rawStereo[2 * i + 1] >> 8;
    if (l24 < minL)
      minL = l24;
    if (l24 > maxL)
      maxL = l24;
    if (r24 < minR)
      minR = r24;
    if (r24 > maxR)
      maxR = r24;
  }

  bool leftActive = (maxL != minL);
  bool rightActive = (maxR != minR);
  micSignalAlive = (leftActive || rightActive);
  bool useRight = (!leftActive && rightActive);
  micChannelNote = leftActive ? "L" : (rightActive ? "R!" : "--");

  const int shiftBits = (wakeEngineRunning && !wakeEnginePaused) ? 4 : 5;
  int32_t peakAbs = 0;
  for (size_t i = 0; i < frames; i++) {
    int32_t s24 = (useRight ? rawStereo[2 * i + 1] : rawStereo[2 * i]) >> 8;
    dcOffset = (dcOffset * 63 + s24) / 64;
    int32_t centered = s24 - dcOffset;

    int32_t s16 = centered >> shiftBits;
    if (s16 > 32767)
      s16 = 32767;
    if (s16 < -32768)
      s16 = -32768;
    if (outMono)
      outMono[i] = (int16_t)s16;

    int32_t a = abs(s16);
    if (a > peakAbs)
      peakAbs = a;
  }

  int pct = (peakAbs * 100) / 20000;
  if (pct > 100)
    pct = 100;
  micLevelPct = pct;
  if (pct > micPeakPct)
    micPeakPct = pct;
  else if (micPeakPct > 0)
    micPeakPct -= 2;
  if (micPeakPct < 0)
    micPeakPct = 0;

  return frames;
}

int32_t computeFrameRms(const int16_t *samples, size_t n) {
  if (!samples || n == 0)
    return 0;
  uint64_t sumSq = 0;
  for (size_t i = 0; i < n; i++) {
    int32_t v = samples[i];
    sumSq += (uint64_t)((int64_t)v * (int64_t)v);
  }
  return (int32_t)sqrtf((float)sumSq / (float)n);
}

bool isSpeechFrame(int32_t frameRms,
                   int32_t threshold = VAD_SPEECH_RMS_THRESHOLD) {
  return frameRms >= threshold;
}

// ==================== VOICE CAPTURE + WAV + BASE64 =======
struct VoiceCaptureResult {
  size_t samples;
  uint32_t durationMs;
  int32_t peakAbs;
  int32_t maxFrameRms;
  bool speechDetected;
  bool stoppedEarly;
  bool abortedTooShort;
  bool abortedSilent;
};

bool captureVoiceClip(VoiceCaptureResult &res, bool enableVadAutoStop = false) {
  memset(&res, 0, sizeof(res));

  if (!recBuffer) {
    Serial.println("[REC] Error: recBuffer not allocated.");
    return false;
  }

  if (!micActive && !startMicInput()) {
    Serial.println("[REC] Error: mic I2S init failed.");
    return false;
  }

  Serial.printf("\n>>> RECORDING UP TO %.1fs FROM INMP441... SPEAK NOW! (Press "
                "BOOT to stop early) <<<\n",
                (double)REC_SECONDS);
  oledReplyViewer.dismiss();
  rgbLedWrite(RGB_PIN, BRIGHTNESS, 0, 0);
  playTone(880.0f, 100, 14000);
  const uint32_t maxMs = (uint32_t)(REC_SECONDS * 1000.0f);
  drawRecordingScreen(0, maxMs, 0);

#if !MIC_ALWAYS_LISTEN
  int16_t warmup[256];
  for (int i = 0; i < 6; i++) {
    readMicSamples16(warmup, 256);
  }
#endif

  uint32_t lastOledDrawMs = 0;
  uint32_t trailingSilenceMs = 0;

  while (res.samples < REC_SAMPLES) {
    size_t want = REC_SAMPLES - res.samples;
    if (want > 256)
      want = 256;

    size_t got = readMicSamples16(&recBuffer[res.samples], want);
    if (got == 0)
      break;

    int32_t frameRms = computeFrameRms(&recBuffer[res.samples], got);
    if (frameRms > res.maxFrameRms)
      res.maxFrameRms = frameRms;

    for (size_t i = 0; i < got; i++) {
      int32_t a = abs((int32_t)recBuffer[res.samples + i]);
      if (a > res.peakAbs)
        res.peakAbs = a;
    }

    if (isSpeechFrame(frameRms)) {
      res.speechDetected = true;
      trailingSilenceMs = 0;
    } else if (res.speechDetected) {
      trailingSilenceMs += (got * 1000UL) / SAMPLE_RATE;
    }

    res.samples += got;
    uint32_t audioMs = (uint32_t)((res.samples * 1000ULL) / SAMPLE_RATE);

    uint32_t now = millis();
    if (now - lastOledDrawMs >= 120) {
      lastOledDrawMs = now;
      drawRecordingScreen(audioMs, maxMs, micLevelPct);
    }

    if (enableVadAutoStop && res.speechDetected &&
        trailingSilenceMs >= VAD_TRAILING_SILENCE_MS) {
      res.stoppedEarly = true;
      break;
    }

    if (enableVadAutoStop && !res.speechDetected &&
        audioMs >= WAKE_NO_SPEECH_TIMEOUT_MS) {
      res.stoppedEarly = true;
      break;
    }

    if (audioMs >= 350 && digitalRead(BOOT_BTN_PIN) == LOW) {
      delay(25);
      if (digitalRead(BOOT_BTN_PIN) == LOW) {
        res.stoppedEarly = true;
        while (digitalRead(BOOT_BTN_PIN) == LOW)
          delay(10);
        break;
      }
    }
  }

#if !MIC_ALWAYS_LISTEN
  if (!wakeEngineRunning) {
    stopMicInput();
  }
#endif

  res.durationMs = (uint32_t)((res.samples * 1000ULL) / SAMPLE_RATE);
  res.abortedTooShort = (res.durationMs < MIN_REC_MS);
  res.abortedSilent = (!res.speechDetected && res.peakAbs < MIN_SPEECH_PEAK);

  drawRecordingScreen(res.durationMs, maxMs, 0);
  return (!res.abortedTooShort && !res.abortedSilent && res.samples > 0);
}

void buildWavHeader(uint8_t *hdr44, uint32_t pcmBytes,
                    uint32_t sampleRate = SAMPLE_RATE) {
  const uint16_t numChannels = 1;
  const uint16_t bitsPerSample = 16;
  const uint32_t byteRate = sampleRate * numChannels * (bitsPerSample / 8);
  const uint16_t blockAlign = numChannels * (bitsPerSample / 8);
  const uint32_t riffSize = 36U + pcmBytes;

  auto writeLe16 = [](uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
  };
  auto writeLe32 = [](uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
  };

  memcpy(hdr44 + 0, "RIFF", 4);
  writeLe32(hdr44 + 4, riffSize);
  memcpy(hdr44 + 8, "WAVE", 4);
  memcpy(hdr44 + 12, "fmt ", 4);
  writeLe32(hdr44 + 16, 16);
  writeLe16(hdr44 + 20, 1); // PCM
  writeLe16(hdr44 + 22, numChannels);
  writeLe32(hdr44 + 24, sampleRate);
  writeLe32(hdr44 + 28, byteRate);
  writeLe16(hdr44 + 32, blockAlign);
  writeLe16(hdr44 + 34, bitsPerSample);
  memcpy(hdr44 + 36, "data", 4);
  writeLe32(hdr44 + 40, pcmBytes);
}

char *encodeWavToBase64Psram(const uint8_t *wavData, size_t wavLen,
                             size_t *outLen) {
  if (!wavData || wavLen == 0)
    return nullptr;

  size_t b64Cap = ((wavLen + 2) / 3) * 4 + 16;
  char *b64 = (char *)ps_malloc(b64Cap);
  if (!b64) {
    b64 = (char *)malloc(b64Cap);
  }
  if (!b64) {
    Serial.printf("[WAV] B64 alloc failed! need=%u B | psramFound=%d | "
                  "freePsram=%u B | freeHeap=%u B\n",
                  (unsigned)b64Cap, psramFound() ? 1 : 0,
                  (unsigned)ESP.getFreePsram(), (unsigned)ESP.getFreeHeap());
    return nullptr;
  }

  size_t written = 0;
  int rc = mbedtls_base64_encode((unsigned char *)b64, b64Cap, &written,
                                 wavData, wavLen);
  if (rc != 0) {
    Serial.printf("[WAV] mbedtls_base64_encode failed: rc=%d\n", rc);
    free(b64);
    return nullptr;
  }
  b64[written] = '\0';
  if (outLen)
    *outLen = written;
  return b64;
}

size_t base64EncodedLength(size_t rawBytes) {
  return ((rawBytes + 2) / 3) * 4;
}

typedef void (*Base64ChunkCallback)(const char *chunk, size_t len, void *ctx);

// Zero-allocation streaming Base64 encoder (3072-byte multiple-of-3 blocks -> 4096-char chunks)
bool streamWavAsBase64(const uint8_t *wavData, size_t wavLen,
                       Base64ChunkCallback cb, void *ctx,
                       size_t *outTotalLen = nullptr) {
  if (!wavData || wavLen == 0 || !cb) return false;

  const size_t RAW_CHUNK = 3072;
  static char b64Chunk[4104];
  size_t offset = 0;
  size_t totalOut = 0;

  while (offset < wavLen) {
    size_t n = wavLen - offset;
    if (n > RAW_CHUNK) n = RAW_CHUNK;

    size_t written = 0;
    int rc = mbedtls_base64_encode((unsigned char *)b64Chunk, sizeof(b64Chunk),
                                   &written, wavData + offset, n);
    if (rc != 0) {
      Serial.printf("[WAV] mbedtls_base64_encode failed: rc=%d\n", rc);
      return false;
    }

    cb(b64Chunk, written, ctx);
    totalOut += written;
    offset += n;
  }

  if (outTotalLen) *outTotalLen = totalOut;
  return true;
}

void runVoiceWavPackageTest() {
  if (!wavBuffer || !recBuffer || !spkInitOk) {
    Serial.println("[WAV] Cannot run test: buffers or speaker I2S not ready.");
    return;
  }

  VoiceCaptureResult res;
  bool voiceOk = captureVoiceClip(res, false);
  if (!voiceOk) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    if (res.abortedTooShort) {
      Serial.printf("[REC] Aborted: too short (%lu ms < %lu ms)\n",
                    (unsigned long)res.durationMs, (unsigned long)MIN_REC_MS);
      drawStatusMessage("VOICE CAPTURE", "TOO SHORT", "Hold/speak longer");
    } else {
      Serial.printf(
          "[REC] Aborted: silence/low signal (peak=%ld, maxRMS=%ld)\n",
          (long)res.peakAbs, (long)res.maxFrameRms);
      drawStatusMessage("VOICE CAPTURE", "NO SPEECH", "Try speaking louder");
    }
    delay(1200);
    return;
  }

  uint32_t pcmBytes = (uint32_t)(res.samples * sizeof(int16_t));
  size_t wavBytes = WAV_HEADER_SIZE + pcmBytes;
  buildWavHeader(wavBuffer, pcmBytes, SAMPLE_RATE);

  size_t b64Len = 0;
  char *b64 = encodeWavToBase64Psram(wavBuffer, wavBytes, &b64Len);
  if (!b64) {
    Serial.println("[WAV] Error: Base64 PSRAM allocation/encoding failed!");
    if (!psramFound()) {
      drawStatusMessage("PSRAM DISABLED", "Enable OPI", "Tools->PSRAM->OPI");
    } else {
      drawStatusMessage("WAV PACKAGE", "B64 ERROR", "Check Serial log");
    }
    delay(1200);
    return;
  }

  char prefix[17];
  size_t copyLen = b64Len < 16 ? b64Len : 16;
  memcpy(prefix, b64, copyLen);
  prefix[copyLen] = '\0';

  Serial.println("---------------------------------------------");
  Serial.printf("[WAV] Captured: %u samples (%lu ms)%s\n",
                (unsigned)res.samples, (unsigned long)res.durationMs,
                res.stoppedEarly ? " [Early Stop]" : "");
  Serial.printf(
      "[WAV] Peak: %ld | MaxRMS: %ld | WAV: %u bytes | Base64: %u bytes\n",
      (long)res.peakAbs, (long)res.maxFrameRms, (unsigned)wavBytes,
      (unsigned)b64Len);
  Serial.printf("[WAV] Base64 Prefix: \"%s\" (expected \"UklGR...\")\n",
                prefix);
  Serial.printf("[MEM] Active -> Free Heap: %u B | Free PSRAM: %u B\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  playTone(659.25f, 80, 12000);
  playTone(880.00f, 100, 12000);

  char line1[20], line2[28];
  snprintf(line1, sizeof(line1), "%.1fs WAV OK", res.durationMs / 1000.0f);
  snprintf(line2, sizeof(line2), "B64:%uKB | Peak:%ld",
           (unsigned)((b64Len + 512) / 1024), (long)res.peakAbs);
  drawStatusMessage("STAGE 2: WAV+B64", line1, line2);

  free(b64);
  b64 = nullptr;
  Serial.printf("[MEM] Freed  -> Free Heap: %u B | Free PSRAM: %u B\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  Serial.println("---------------------------------------------\n");
  delay(1500);
}

void runRecordAndPlaybackTest() {
  if (!recBuffer || !spkInitOk) {
    Serial.println("Cannot run Rec/Play: buffer or speaker I2S not ready.");
    return;
  }

  VoiceCaptureResult res;
  captureVoiceClip(res, false);
  if (res.samples == 0) {
    Serial.println("No audio samples captured.");
    return;
  }

  Serial.printf(">>> RECORDED %u samples (%lu ms, peak=%ld, maxRMS=%ld). "
                "PLAYING BACK... <<<\n",
                (unsigned)res.samples, (unsigned long)res.durationMs,
                (long)res.peakAbs, (long)res.maxFrameRms);
  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  drawStatusMessage("MIC -> SPEAKER TEST", "PLAYING...", "Listen to speaker!");
  playPcm16Mono(recBuffer, res.samples);
  Serial.println(">>> PLAYBACK COMPLETE! <<<\n");
}
