#pragma once

#include "board_config.h"
#include "audio_io.h"
#include "oled_ui.h"
#include <NetworkClientSecure.h>
#include <mp3dec.h>

// Stage V2-2 test defaults (Stage V2-3 will make Relay URL & Token configurable in Web Portal)
#define V2_TEST_RELAY_HOST "amarbusiness.net"
#define V2_TEST_RELAY_TTS_PATH "/voice-relay/tts-test?text=Hello%21+Your+ESP32+cPanel+MP3+player+is+working."
#define V2_TEST_RELAY_TOKEN "asdf123456"

inline bool playMp3Buffer(const uint8_t *mp3Data, size_t mp3Len) {
  if (!spkInitOk || !mp3Data || mp3Len < 32) {
    return false;
  }

  // Skip optional ID3v2 header
  size_t offset = 0;
  if (mp3Len >= 10 && mp3Data[0] == 'I' && mp3Data[1] == 'D' && mp3Data[2] == '3') {
    size_t tagSize = ((size_t)(mp3Data[6] & 0x7F) << 21) |
                     ((size_t)(mp3Data[7] & 0x7F) << 14) |
                     ((size_t)(mp3Data[8] & 0x7F) << 7) |
                     ((size_t)(mp3Data[9] & 0x7F));
    if (10 + tagSize < mp3Len) {
      offset = 10 + tagSize;
    }
  }

  int16_t *pcmFrame = new int16_t[MAX_NGRAN * MAX_NCHAN * MAX_NSAMP];
  if (!pcmFrame) {
    Serial.println("[MP3] Error: pcmFrame alloc failed.");
    return false;
  }

  HMP3Decoder dec = MP3InitDecoder();
  if (!dec) {
    delete[] pcmFrame;
    Serial.println("[MP3] Error: MP3InitDecoder failed.");
    return false;
  }

  unsigned char *readPtr = (unsigned char *)(mp3Data + offset);
  int bytesLeft = (int)(mp3Len - offset);
  uint32_t configuredRate = 0;
  size_t totalFramesOut = 0;
  static int16_t stereoOut[MAX_NGRAN * MAX_NSAMP * 2];
  MP3FrameInfo frameInfo;
  memset(&frameInfo, 0, sizeof(frameInfo));
  bool needSync = true;

  while (bytesLeft > 0) {
    if (needSync) {
      int syncOffset = MP3FindSyncWord(readPtr, bytesLeft);
      if (syncOffset < 0) {
        break;
      }
      readPtr += syncOffset;
      bytesLeft -= syncOffset;
      needSync = false;
    }

    int err = MP3Decode(dec, &readPtr, &bytesLeft, pcmFrame, 0);
    if (err == ERR_MP3_INDATA_UNDERFLOW || err == ERR_MP3_MAINDATA_UNDERFLOW) {
      break;
    }
    if (err != ERR_MP3_NONE) {
      if (bytesLeft > 0) {
        readPtr++;
        bytesLeft--;
      }
      needSync = true;
      continue;
    }

    MP3GetLastFrameInfo(dec, &frameInfo);
    if (frameInfo.samprate <= 0 || frameInfo.outputSamps <= 0 ||
        (frameInfo.nChans != 1 && frameInfo.nChans != 2)) {
      continue;
    }

    if ((uint32_t)frameInfo.samprate != configuredRate) {
      configuredRate = (uint32_t)frameInfo.samprate;
      i2sSpk.configureTX(configuredRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
      // Let MAX98357A PLL lock cleanly on the new sample rate before audio starts
      memset(stereoOut, 0, 256 * 2 * sizeof(int16_t));
      i2sSpk.write((const uint8_t *)stereoOut, 256 * 2 * sizeof(int16_t));
    }

    size_t frames = (size_t)(frameInfo.outputSamps / frameInfo.nChans);
    if (frames > MAX_NGRAN * MAX_NSAMP) frames = MAX_NGRAN * MAX_NSAMP;

    size_t fadeFrames = configuredRate / 200; // 5ms fade-in
    for (size_t i = 0; i < frames; i++) {
      int16_t sL = 0, sR = 0;
      if (frameInfo.nChans == 1) {
        sL = pcmFrame[i];
        sR = sL;
      } else {
        sL = pcmFrame[i * 2];
        sR = pcmFrame[i * 2 + 1];
      }

      size_t absFrame = totalFramesOut + i;
      if (fadeFrames > 0 && absFrame < fadeFrames) {
        float env = (float)absFrame / (float)fadeFrames;
        sL = (int16_t)(sL * env);
        sR = (int16_t)(sR * env);
      }

      stereoOut[2 * i]     = applySpeakerVolume(sL);
      stereoOut[2 * i + 1] = applySpeakerVolume(sR);
    }

    i2sSpk.write((const uint8_t *)stereoOut, frames * 2 * sizeof(int16_t));
    totalFramesOut += frames;
    yield();
  }

  memset(stereoOut, 0, 256 * 2 * sizeof(int16_t));
  i2sSpk.write((const uint8_t *)stereoOut, 256 * 2 * sizeof(int16_t));
  if (configuredRate != 0 && configuredRate != SAMPLE_RATE) {
    i2sSpk.configureTX(SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  }

  MP3FreeDecoder(dec);
  delete[] pcmFrame;

  if (totalFramesOut == 0) {
    Serial.println("[MP3] Error: no valid MP3 frames decoded.");
    return false;
  }

  Serial.printf("[MP3] Played %u frames (%.1fs @ %u Hz, Vol:%u%%)\n",
                (unsigned)totalFramesOut,
                configuredRate ? ((float)totalFramesOut / (float)configuredRate) : 0.0f,
                (unsigned)configuredRate,
                (unsigned)speakerVolumePct);
  return true;
}

inline void runRelayTtsTest() {
  Serial.println("\n>>> STAGE V2-2: cPanel Edge TTS MP3 Test ('p') <<<");
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[MP3] Error: Wi-Fi is not connected.");
    drawStatusMessage("MP3 TEST", "NO WIFI", "Connect Wi-Fi first");
    delay(1500);
    return;
  }

  size_t mp3Cap = (psramFound() && ESP.getFreePsram() > 600000) ? (384UL * 1024UL) : (64UL * 1024UL);
  uint8_t *mp3Buf = (psramFound() ? (uint8_t *)ps_malloc(mp3Cap) : (uint8_t *)malloc(mp3Cap));
  if (!mp3Buf) {
    Serial.println("[MP3] Error: failed to allocate MP3 buffer.");
    return;
  }

  NetworkClientSecure tlsClient;
  tlsClient.useBuiltinCACertBundle();
  tlsClient.setTimeout(20000);

  uint32_t t0 = millis();
  Serial.printf("[MP3] Fetching https://%s%s ...\n", V2_TEST_RELAY_HOST, V2_TEST_RELAY_TTS_PATH);
  if (!tlsClient.connect(V2_TEST_RELAY_HOST, 443, 15000)) {
    free(mp3Buf);
    Serial.println("[MP3] Error: TLS connect failed.");
    drawStatusMessage("MP3 TEST", "TLS FAIL", V2_TEST_RELAY_HOST);
    delay(1500);
    return;
  }

  String req;
  req.reserve(256);
  req += "GET " V2_TEST_RELAY_TTS_PATH " HTTP/1.1\r\n";
  req += "Host: " V2_TEST_RELAY_HOST "\r\n";
  req += "X-Relay-Token: " V2_TEST_RELAY_TOKEN "\r\n";
  req += "Connection: close\r\n\r\n";
  tlsClient.write((const uint8_t *)req.c_str(), req.length());
  tlsClient.flush();

  auto readLine = [&](String &out, uint32_t timeoutMs) -> bool {
    out = "";
    uint32_t start = millis();
    while (millis() - start < timeoutMs) {
      while (tlsClient.available()) {
        int c = tlsClient.read();
        if (c < 0) break;
        if (c == '\n') {
          if (out.endsWith("\r")) out.remove(out.length() - 1);
          return true;
        }
        out += (char)c;
        start = millis();
      }
      if (!tlsClient.connected() && !tlsClient.available()) {
        return out.length() > 0;
      }
      delay(2);
    }
    return false;
  };

  String statusLine;
  if (!readLine(statusLine, 20000)) {
    tlsClient.stop();
    free(mp3Buf);
    Serial.println("[MP3] Error: response timed out.");
    return;
  }

  int httpCode = 0;
  int sp1 = statusLine.indexOf(' ');
  if (sp1 > 0) httpCode = statusLine.substring(sp1 + 1).toInt();

  bool isChunked = false;
  long contentLen = -1;
  String hdr;
  while (readLine(hdr, 5000)) {
    if (hdr.length() == 0) break;
    String low = hdr;
    low.toLowerCase();
    if (low.startsWith("transfer-encoding:") && low.indexOf("chunked") >= 0) isChunked = true;
    else if (low.startsWith("content-length:")) contentLen = low.substring(15).toInt();
  }

  if (httpCode != 200) {
    tlsClient.stop();
    free(mp3Buf);
    Serial.printf("[MP3] Error: HTTP %d\n", httpCode);
    drawStatusMessage("MP3 TEST", "HTTP ERROR", String(httpCode).c_str());
    delay(1500);
    return;
  }

  size_t mp3Len = 0;
  auto readChunkToBuf = [&](size_t maxBytes) {
    uint8_t tmp[1024];
    size_t got = 0;
    uint32_t lastMs = millis();
    while (got < maxBytes && (millis() - lastMs < 10000UL)) {
      int avail = tlsClient.available();
      if (avail <= 0) {
        if (!tlsClient.connected()) break;
        delay(2);
        continue;
      }
      size_t want = maxBytes - got;
      if (want > sizeof(tmp)) want = sizeof(tmp);
      if ((size_t)avail < want) want = (size_t)avail;
      int n = tlsClient.read(tmp, want);
      if (n <= 0) break;
      lastMs = millis();
      size_t space = (mp3Len < mp3Cap) ? (mp3Cap - mp3Len) : 0;
      size_t copyN = ((size_t)n < space) ? (size_t)n : space;
      if (copyN > 0) {
        memcpy(mp3Buf + mp3Len, tmp, copyN);
        mp3Len += copyN;
      }
      got += (size_t)n;
    }
  };

  if (isChunked) {
    String szLine;
    while (readLine(szLine, 10000)) {
      int semi = szLine.indexOf(';');
      if (semi >= 0) szLine = szLine.substring(0, semi);
      szLine.trim();
      size_t chunkSz = (size_t)strtoul(szLine.c_str(), nullptr, 16);
      if (chunkSz == 0) break;
      readChunkToBuf(chunkSz);
      String crlf;
      readLine(crlf, 2000);
    }
  } else {
    size_t target = (contentLen > 0) ? (size_t)contentLen : mp3Cap;
    readChunkToBuf(target);
  }
  tlsClient.stop();

  Serial.printf("[MP3] Downloaded %u B in %lums\n", (unsigned)mp3Len, (unsigned long)(millis() - t0));
  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  drawStatusMessage("EDGE TTS MP3", "Playing...", "cPanel /tts-test");
  playMp3Buffer(mp3Buf, mp3Len);
  free(mp3Buf);
}
