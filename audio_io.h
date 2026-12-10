#pragma once

#include "board_config.h"
#include "oled_ui.h"

// ==================== SPEAKER TONE TEST ==================
inline int16_t applySpeakerVolume(int16_t sample) {
  return (int16_t)(((int32_t)sample * speakerVolumePct) / 100);
}

void playTone(float freqHz, uint32_t durationMs, int16_t amplitude = 14000) {
  if (!spkInitOk) return;

  const size_t totalFrames = (SAMPLE_RATE * durationMs) / 1000;
  int16_t stereoChunk[256 * 2];
  size_t frameIdx = 0;

  while (frameIdx < totalFrames) {
    size_t n = totalFrames - frameIdx;
    if (n > 256) n = 256;

    for (size_t i = 0; i < n; i++) {
      size_t t = frameIdx + i;
      float env = 1.0f;
      size_t fadeFrames = SAMPLE_RATE / 100;
      if (t < fadeFrames) env = (float)t / fadeFrames;
      else if (totalFrames - t < fadeFrames) env = (float)(totalFrames - t) / fadeFrames;

      float angle = 2.0f * (float)M_PI * freqHz * ((float)t / SAMPLE_RATE);
      int16_t s = applySpeakerVolume((int16_t)(sinf(angle) * amplitude * env));
      stereoChunk[2 * i]     = s;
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

// ==================== MIC READER =========================
bool startMicInput() {
  if (micActive) return true;
  i2sMic.setPins(MIC_SCK_PIN, MIC_WS_PIN, -1, MIC_SD_PIN);
  micInitOk = i2sMic.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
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
  if (!micInitOk || !micActive) return 0;

  static int32_t rawStereo[256 * 2];
  if (maxSamples > 256) maxSamples = 256;

  size_t bytesRead = i2sMic.readBytes((char *)rawStereo, maxSamples * 2 * sizeof(int32_t));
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
    if (l24 < minL) minL = l24;
    if (l24 > maxL) maxL = l24;
    if (r24 < minR) minR = r24;
    if (r24 > maxR) maxR = r24;
  }

  bool leftActive  = (maxL != minL);
  bool rightActive = (maxR != minR);
  micSignalAlive   = (leftActive || rightActive);
  bool useRight    = (!leftActive && rightActive);
  micChannelNote   = leftActive ? "L" : (rightActive ? "R!" : "--");

  int32_t peakAbs = 0;
  for (size_t i = 0; i < frames; i++) {
    int32_t s24 = (useRight ? rawStereo[2 * i + 1] : rawStereo[2 * i]) >> 8;
    dcOffset = (dcOffset * 63 + s24) / 64;
    int32_t centered = s24 - dcOffset;

    int32_t s16 = centered >> 5;
    if (s16 > 32767) s16 = 32767;
    if (s16 < -32768) s16 = -32768;
    if (outMono) outMono[i] = (int16_t)s16;

    int32_t a = abs(s16);
    if (a > peakAbs) peakAbs = a;
  }

  int pct = (peakAbs * 100) / 20000;
  if (pct > 100) pct = 100;
  micLevelPct = pct;
  if (pct > micPeakPct) micPeakPct = pct;
  else if (micPeakPct > 0) micPeakPct -= 2;
  if (micPeakPct < 0) micPeakPct = 0;

  return frames;
}

void runRecordAndPlaybackTest() {
  if (!recBuffer || !spkInitOk) {
    Serial.println("Cannot run Rec/Play: buffer or speaker I2S not ready.");
    return;
  }

  if (!micActive && !startMicInput()) {
    Serial.println("Cannot run Rec/Play: mic I2S init failed.");
    return;
  }

  Serial.println("\n>>> RECORDING 2.5 SECONDS FROM INMP441 MIC... SPEAK NOW! <<<");
  rgbLedWrite(RGB_PIN, BRIGHTNESS, 0, 0);
  playTone(880.0f, 120, 14000);
  drawStatusMessage("MIC -> SPEAKER TEST", "SPEAK NOW!", "Recording 2.5 sec...");

#if !MIC_ALWAYS_LISTEN
  int16_t warmup[256];
  for (int i = 0; i < 6; i++) {
    readMicSamples16(warmup, 256);
  }
#endif

  size_t collected = 0;
  while (collected < REC_SAMPLES) {
    size_t want = REC_SAMPLES - collected;
    if (want > 256) want = 256;
    size_t got = readMicSamples16(&recBuffer[collected], want);
    if (got == 0) break;
    collected += got;
  }

#if !MIC_ALWAYS_LISTEN
  stopMicInput();
#endif

  Serial.printf(">>> RECORDED %u samples. PLAYING BACK ON MAX98357A... <<<\n", (unsigned)collected);
  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  drawStatusMessage("MIC -> SPEAKER TEST", "PLAYING...", "Listen to speaker!");

  int16_t stereoOut[256 * 2];
  size_t played = 0;
  while (played < collected) {
    size_t n = collected - played;
    if (n > 256) n = 256;
    for (size_t i = 0; i < n; i++) {
      int16_t s = applySpeakerVolume(recBuffer[played + i]);
      stereoOut[2 * i]     = s;
      stereoOut[2 * i + 1] = s;
    }
    i2sSpk.write((const uint8_t *)stereoOut, n * 2 * sizeof(int16_t));
    played += n;
  }
  memset(stereoOut, 0, sizeof(stereoOut));
  i2sSpk.write((const uint8_t *)stereoOut, sizeof(stereoOut));

  Serial.println(">>> PLAYBACK COMPLETE! <<<\n");
}
