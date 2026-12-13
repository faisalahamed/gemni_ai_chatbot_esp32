#pragma once

#include "board_config.h"
#include "audio_io.h"
#include "oled_ui.h"

// Dark robotic Ultron-style AI thinking soundscape.
// Audio (Core 0, prio 2) and Iron Man OLED animation (Core 1, prio 1) run
// in SEPARATE FreeRTOS tasks so I2C never stalls or chops I2S audio.

static volatile bool thinkingSfxStop = false;
static volatile bool thinkingAudioRunning = false;
static volatile bool thinkingAnimRunning = false;
static TaskHandle_t thinkingAudioHandle = nullptr;
static TaskHandle_t thinkingAnimHandle = nullptr;

// Switch between thinking sound themes:
//   0 = Ultron AI Compute (active)
//   1 = Doomsday Reactor Tension (saved for later)
#define THINKING_SFX_MODE 0

// Adjust 0.4f - 1.2f if you want it softer or louder relative to chimes
static constexpr float THINKING_SFX_LEVEL = 0.85f;

static void thinkingAnimTask(void *arg) {
  (void)arg;
  thinkingAnimRunning = true;
  uint32_t startMs = millis();

  while (!thinkingSfxStop) {
    drawThinkingFrame(millis() - startMs);
    for (int k = 0; k < 6 && !thinkingSfxStop; k++) {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }

  thinkingAnimRunning = false;
  thinkingAnimHandle = nullptr;
  vTaskDelete(nullptr);
}

static void thinkingAudioTask(void *arg) {
  (void)arg;
  thinkingAudioRunning = true;

  i2sSpk.configureTX(SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);

  const size_t chunkFrames = 256; // 16 ms @ 16 kHz
  int16_t stereoBuf[chunkFrames * 2];

  memset(stereoBuf, 0, sizeof(stereoBuf));
  i2sSpk.write((const uint8_t *)stereoBuf, sizeof(stereoBuf));

  const float twoPiOverSr = (2.0f * (float)M_PI) / (float)SAMPLE_RATE;

  float phDroneA = 0.0f;
  float phDroneB = 0.0f;
  float phMod    = 0.0f;
  float phData   = 0.0f;
  float phSweep  = 0.0f;
  uint32_t sampleIdx = 0;

  // Angular, non-musical Ultron compute frequencies (dissonant minor/tritone robot matrix)
  const float dataFreqs[8] = {
    440.0f, 622.25f, 392.0f, 880.0f, 523.25f, 466.16f, 740.0f, 349.23f
  };

  while (!thinkingSfxStop) {
    for (size_t i = 0; i < chunkFrames; i++) {
      float t = (float)sampleIdx / (float)SAMPLE_RATE;
      float fadeIn = (t < 0.08f) ? (t / 0.08f) : 1.0f;

#if THINKING_SFX_MODE == 1
      // --- DOOMSDAY MODE: Dark cinematic horn drone + heartbeat thud + metallic alarm ---
      // 1. Ominous rising/falling brassy power drone (A2/E3/A3 softened saw harmonics)
      float swell = 0.52f + 0.48f * sinf(2.0f * (float)M_PI * 0.55f * t - 1.5708f);
      phDroneA += 110.0f  * twoPiOverSr; // A2
      phDroneB += 164.81f * twoPiOverSr; // E3 (dark fifth)
      phMod    += 220.0f  * twoPiOverSr; // A3 (cuts clearly on small speaker)
      if (phDroneA > 628.318f) phDroneA -= 628.318f;
      if (phDroneB > 628.318f) phDroneB -= 628.318f;
      if (phMod > 628.318f)    phMod    -= 628.318f;

      float brass = 0.42f * sinf(phDroneA) + 0.34f * sinf(phDroneB) + 0.24f * sinf(phMod);
      brass *= 1.45f; // Mild harmonic grit like a cinematic war horn
      if (brass > 0.78f) brass = 0.78f;
      if (brass < -0.78f) brass = -0.78f;
      float drone = brass * swell * 0.62f;

      // 2. Heavy reactor heartbeat / countdown thump every 0.90s (195 Hz -> 82 Hz)
      float beatT = fmodf(t, 0.90f);
      float thump = 0.0f;
      if (beatT < 0.24f) {
        float env = (beatT < 0.008f) ? (beatT / 0.008f) : expf(-beatT * 18.0f);
        float fBeat = 195.0f - 113.0f * (beatT / 0.24f);
        phSweep += fBeat * twoPiOverSr;
        if (phSweep > 628.318f) phSweep -= 628.318f;
        thump = sinf(phSweep) * env * 0.70f;
      } else {
        phSweep = 0.0f;
      }

      // 3. Eerie metallic sonar / doom-clock ping every 1.80s (with tritone echo)
      float pingT = fmodf(t, 1.80f);
      float alarm = 0.0f;
      if (pingT >= 0.45f && pingT < 0.75f) {
        float u = pingT - 0.45f;
        float env = (u < 0.006f) ? (u / 0.006f) : expf(-u * 16.0f);
        phData += 932.33f * twoPiOverSr; // A#5 (sinister tension)
        if (phData > 628.318f) phData -= 628.318f;
        alarm = sinf(phData) * env * 0.34f;
      } else if (pingT >= 1.35f && pingT < 1.62f) {
        float u = pingT - 1.35f;
        float env = (u < 0.006f) ? (u / 0.006f) : expf(-u * 18.0f);
        phData += 659.25f * twoPiOverSr; // E5 (tritone drop)
        if (phData > 628.318f) phData -= 628.318f;
        alarm = sinf(phData) * env * 0.30f;
      } else {
        phData = 0.0f;
      }

      float mix = (drone + thump + alarm) * fadeIn * THINKING_SFX_LEVEL * 15500.0f;
#else
      // --- ULTRON MODE (original - kept intact) ---
      // 1. Dark detuned Ultron reactor throb (220 Hz + 234 Hz slow ominous beating)
      float pulse = 0.50f + 0.50f * sinf(2.0f * (float)M_PI * 1.15f * t - 1.5708f);
      phDroneA += 220.0f * twoPiOverSr;
      phDroneB += 234.0f * twoPiOverSr;
      phMod    += 58.0f  * twoPiOverSr; // Ring-mod metallic grit
      if (phDroneA > 628.318f) phDroneA -= 628.318f;
      if (phDroneB > 628.318f) phDroneB -= 628.318f;
      if (phMod > 628.318f)    phMod    -= 628.318f;

      float rawDrone = 0.55f * sinf(phDroneA) + 0.45f * sinf(phDroneB);
      // Light ring modulation for unmistakable metallic robot texture
      float metalDrone = rawDrone * (0.68f + 0.32f * sinf(phMod)) * pulse * 0.58f;

      // 2. Rapid mechanical AI compute bursts (short gated digital blips)
      int step = (int)(t / 0.095f);
      float stepT = fmodf(t, 0.095f);
      // Sparse pattern so it sounds like real neural computing, not a constant buzz
      bool activeBlip = ((step % 5 != 2) && (step % 7 != 6));
      float dataBlip = 0.0f;
      if (activeBlip && stepT < 0.042f) {
        float env = (stepT < 0.004f) ? (stepT / 0.004f) : expf(-stepT * 52.0f);
        float f = dataFreqs[(step * 3) & 7];
        phData += f * twoPiOverSr;
        if (phData > 628.318f) phData -= 628.318f;
        // Soft-clipped sine -> crisp robotic harmonic edge without harsh distortion
        float w = sinf(phData) * 1.6f;
        if (w > 0.85f) w = 0.85f;
        if (w < -0.85f) w = -0.85f;
        dataBlip = w * env * 0.42f;
      }

      // 3. Deep downward Ultron power-scan sweep every 1.50s
      float swT = fmodf(t, 1.50f);
      float sweep = 0.0f;
      if (swT >= 0.65f && swT <= 1.05f) {
        float u = (swT - 0.65f) / 0.40f;
        float env = sinf(u * (float)M_PI);
        float freq = 920.0f - 630.0f * u; // 920 Hz -> 290 Hz ominous scan
        phSweep += freq * twoPiOverSr;
        if (phSweep > 628.318f) phSweep -= 628.318f;
        sweep = sinf(phSweep) * (0.72f + 0.28f * sinf(phMod)) * env * 0.46f;
      } else {
        phSweep = 0.0f;
      }

      float mix = (metalDrone + dataBlip + sweep) * fadeIn * THINKING_SFX_LEVEL * 15500.0f;
#endif
      if (mix > 26000.0f) mix = 26000.0f;
      if (mix < -26000.0f) mix = -26000.0f;

      int16_t s = applySpeakerVolume((int16_t)mix);
      stereoBuf[2 * i]     = s;
      stereoBuf[2 * i + 1] = s;
      sampleIdx++;
    }

    if (!thinkingSfxStop) {
      i2sSpk.write((const uint8_t *)stereoBuf, sizeof(stereoBuf));
    }
  }

  memset(stereoBuf, 0, sizeof(stereoBuf));
  i2sSpk.write((const uint8_t *)stereoBuf, sizeof(stereoBuf));

  thinkingAudioRunning = false;
  thinkingAudioHandle = nullptr;
  vTaskDelete(nullptr);
}

inline void startThinkingSfx() {
  thinkingSfxStop = false;
  if (oledOk && !thinkingAnimRunning && thinkingAnimHandle == nullptr) {
    xTaskCreatePinnedToCore(thinkingAnimTask, "think_anim", 3072, nullptr, 1, &thinkingAnimHandle, 1);
  }
  if (spkInitOk && speakerVolumePct > 0 && !thinkingAudioRunning && thinkingAudioHandle == nullptr) {
    xTaskCreatePinnedToCore(thinkingAudioTask, "think_sfx", 3584, nullptr, 2, &thinkingAudioHandle, 0);
  }
}

inline void stopThinkingSfx() {
  if (!thinkingAudioRunning && !thinkingAnimRunning &&
      thinkingAudioHandle == nullptr && thinkingAnimHandle == nullptr) {
    return;
  }
  thinkingSfxStop = true;
  uint32_t t0 = millis();
  while ((thinkingAudioRunning || thinkingAnimRunning ||
          thinkingAudioHandle != nullptr || thinkingAnimHandle != nullptr) &&
         (millis() - t0 < 350)) {
    delay(2);
  }
}
