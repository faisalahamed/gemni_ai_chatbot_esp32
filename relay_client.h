#pragma once

#include "board_config.h"
#include "audio_io.h"
#include "oled_ui.h"
#include "storage_portal.h"
#include "mp3_player.h"
#include <NetworkClientSecure.h>

static bool relayClearHistoryPending = false;

inline bool writeAllTls(Client &client, const uint8_t *data, size_t len) {
  size_t sent = 0;
  uint32_t lastProgressMs = millis();
  while (sent < len) {
    size_t chunk = len - sent;
    if (chunk > 4096) chunk = 4096;
    size_t w = client.write(data + sent, chunk);
    if (w > 0) {
      sent += w;
      lastProgressMs = millis();
    } else {
      if (!client.connected()) return false;
      if (millis() - lastProgressMs > 10000UL) return false;
      delay(2);
    }
  }
  return true;
}

inline bool readTlsLine(Client &client, String &line, uint32_t timeoutMs) {
  line = "";
  uint32_t startMs = millis();
  while (millis() - startMs < timeoutMs) {
    if (client.available()) {
      int ch = client.read();
      if (ch < 0) continue;
      if (ch == '\n') {
        if (line.endsWith("\r")) line.remove(line.length() - 1);
        return true;
      }
      if (line.length() < 512) line += (char)ch;
    } else {
      if (!client.connected()) return line.length() > 0;
      delay(2);
    }
  }
  return false;
}

inline bool readTlsExact(Client &client, size_t bytesNeeded, String *appendTo, size_t maxAppend, uint32_t timeoutMs) {
  uint8_t buf[512];
  size_t remaining = bytesNeeded;
  uint32_t lastDataMs = millis();

  while (remaining > 0) {
    int avail = client.available();
    if (avail > 0) {
      size_t toRead = remaining;
      if (toRead > sizeof(buf)) toRead = sizeof(buf);
      if (toRead > (size_t)avail) toRead = (size_t)avail;
      int n = client.read(buf, toRead);
      if (n > 0) {
        if (appendTo && appendTo->length() < maxAppend) {
          size_t room = maxAppend - appendTo->length();
          size_t take = ((size_t)n < room) ? (size_t)n : room;
          for (size_t i = 0; i < take; i++) *appendTo += (char)buf[i];
        }
        remaining -= (size_t)n;
        lastDataMs = millis();
      }
    } else {
      if (!client.connected()) return false;
      if (millis() - lastDataMs > timeoutMs) return false;
      delay(2);
    }
  }
  return true;
}

// Extensible parser for device-control tags returned by AI (e.g. [VOL:+15], [VOL:50])
inline void applyGeminiDeviceCommands(String &reply) {
  String lower = reply;
  lower.toLowerCase();

  int idx = 0;
  while (true) {
    int start = lower.indexOf("[vol:", idx);
    if (start < 0) break;
    int end = lower.indexOf(']', start);
    if (end < 0) break;

    String val = reply.substring(start + 5, end);
    val.trim();

    if (val.length() > 0) {
      int targetVol = (int)speakerVolumePct;
      if (val[0] == '+' || val[0] == '-') {
        int delta = val.substring(1).toInt();
        if (delta == 0) delta = 15;
        targetVol += (val[0] == '+') ? delta : -delta;
      } else {
        targetVol = val.toInt();
      }
      if (targetVol < 5) targetVol = 5;
      if (targetVol > 100) targetVol = 100;

      saveApiConfig(savedApiKey, savedChatModel, savedTtsEnabled, (uint8_t)targetVol);
      Serial.printf("[CMD] Voice command: Speaker volume -> %u%%\n",
                    (unsigned)speakerVolumePct);
    }

    reply.remove(start, (end - start) + 1);
    lower.remove(start, (end - start) + 1);
    idx = start;
  }

  reply.trim();
}

inline bool parseRelayEndpoint(const String &url, bool &isHttps, String &host, uint16_t &port, String &path) {
  String u = url;
  u.trim();
  if (u.startsWith("https://")) {
    isHttps = true;
    u = u.substring(8);
    port = 443;
  } else if (u.startsWith("http://")) {
    isHttps = false;
    u = u.substring(7);
    port = 80;
  } else {
    return false;
  }

  int slash = u.indexOf('/');
  String hostPort = (slash >= 0) ? u.substring(0, slash) : u;
  path = (slash >= 0) ? u.substring(slash) : String("/voice-relay");

  int colon = hostPort.indexOf(':');
  if (colon >= 0) {
    host = hostPort.substring(0, colon);
    int p = hostPort.substring(colon + 1).toInt();
    if (p > 0 && p <= 65535) port = (uint16_t)p;
  } else {
    host = hostPort;
  }
  host.trim();
  return host.length() > 0;
}

inline String decodeBase64Utf8(const String &b64) {
  if (b64.length() == 0) return String("");
  size_t outCap = (b64.length() * 3) / 4 + 8;
  uint8_t *buf = (uint8_t *)malloc(outCap);
  if (!buf) return String("");

  size_t outLen = 0;
  int rc = mbedtls_base64_decode(buf, outCap - 1, &outLen,
                                 (const unsigned char *)b64.c_str(), b64.length());
  if (rc != 0) {
    free(buf);
    return String("");
  }
  buf[outLen] = '\0';
  String res = String((const char *)buf);
  free(buf);
  return res;
}

inline bool sendVoiceRelayRequest(const uint8_t *wavData, size_t wavLen,
                                  String &outTranscript, String &outReply,
                                  String &outVoice, String &outTiming,
                                  int &outHttpCode, String &outErr) {
  outTranscript = "";
  outReply      = "";
  outVoice      = "";
  outTiming     = "";
  outHttpCode   = 0;
  outErr        = "";

  bool isHttps = true;
  String host, path;
  uint16_t port = 443;
  if (!parseRelayEndpoint(savedRelayUrl, isHttps, host, port, path)) {
    outErr = "Invalid Relay URL";
    return false;
  }

  NetworkClientSecure tlsClient;
  NetworkClient plainClient;
  Client *cli = nullptr;

  if (isHttps) {
    tlsClient.useBuiltinCACertBundle();
    tlsClient.setTimeout(28000);
    if (!tlsClient.connect(host.c_str(), port, 15000)) {
      char errBuf[96] = {0};
      tlsClient.lastError(errBuf, sizeof(errBuf));
      outErr = (strlen(errBuf) > 0) ? String(errBuf) : String("TLS connect failed");
      return false;
    }
    cli = &tlsClient;
  } else {
    plainClient.setTimeout(28000);
    if (!plainClient.connect(host.c_str(), port)) {
      outErr = "HTTP connect failed";
      return false;
    }
    cli = &plainClient;
  }

  String hdr;
  hdr.reserve(640);
  hdr += "POST " + path + " HTTP/1.1\r\n";
  hdr += "Host: " + host + "\r\n";
  hdr += "Content-Type: audio/wav\r\n";
  hdr += "Content-Length: " + String((unsigned long)wavLen) + "\r\n";
  if (savedRelayToken.length() > 0) hdr += "X-Relay-Token: " + savedRelayToken + "\r\n";
  if (savedApiKey.length() > 0)     hdr += "X-Gemini-Key: " + savedApiKey + "\r\n";
  if (savedGroqApiKey.length() > 0) hdr += "X-Groq-Key: " + savedGroqApiKey + "\r\n";
  hdr += "X-Chat-Model: " + savedChatModel + "\r\n";
  hdr += "X-Voice-En: " + savedVoiceEn + "\r\n";
  hdr += "X-Voice-Bn: " + savedVoiceBn + "\r\n";
  hdr += "X-Voice-Style: " + savedVoiceStyle + "\r\n";
  hdr += "X-Tts-Enabled: " + String(savedTtsEnabled ? "1" : "0") + "\r\n";
  hdr += "X-Device-Id: " + WiFi.macAddress() + "\r\n";
  if (relayClearHistoryPending) {
    hdr += "X-Clear-History: 1\r\n";
  }
  hdr += "Connection: close\r\n\r\n";

  if (!writeAllTls(*cli, (const uint8_t *)hdr.c_str(), hdr.length()) ||
      !writeAllTls(*cli, wavData, wavLen)) {
    cli->stop();
    outErr = "Relay upload failed";
    return false;
  }
  cli->flush();

  String statusLine;
  if (!readTlsLine(*cli, statusLine, 28000)) {
    cli->stop();
    outErr = "Relay response timed out";
    return false;
  }

  int sp1 = statusLine.indexOf(' ');
  if (sp1 > 0) outHttpCode = statusLine.substring(sp1 + 1).toInt();

  bool isChunked = false;
  long contentLen = -1;
  String replyB64, transcriptB64;

  String line;
  while (readTlsLine(*cli, line, 5000)) {
    if (line.length() == 0) break;
    int colon = line.indexOf(':');
    if (colon <= 0) continue;
    String key = line.substring(0, colon);
    String val = line.substring(colon + 1);
    key.trim();
    key.toLowerCase();
    val.trim();

    if (key == "transfer-encoding" && val.indexOf("chunked") >= 0) {
      isChunked = true;
    } else if (key == "content-length") {
      contentLen = val.toInt();
    } else if (key == "x-reply-b64") {
      replyB64 = val;
    } else if (key == "x-transcript-b64") {
      transcriptB64 = val;
    } else if (key == "x-tts-voice") {
      outVoice = val;
    } else if (key == "x-relay-timing") {
      outTiming = val;
    }
  }

  if (outHttpCode != 200) {
    String errBody;
    errBody.reserve(512);
    if (contentLen > 0) {
      readTlsExact(*cli, (size_t)contentLen, &errBody, 1024, 5000);
    } else if (isChunked) {
      String szLine;
      if (readTlsLine(*cli, szLine, 5000)) {
        size_t chunkSz = (size_t)strtoul(szLine.c_str(), nullptr, 16);
        if (chunkSz > 0) readTlsExact(*cli, chunkSz, &errBody, 1024, 5000);
      }
    }
    cli->stop();
    if (outHttpCode == 401 || outHttpCode == 403) {
      outErr = "HTTP " + String(outHttpCode) + " Relay Auth Error";
    } else if (outHttpCode == 422) {
      outErr = "HTTP 422 Empty Speech";
    } else if (outHttpCode == 429) {
      outErr = "HTTP 429 Quota Limit";
    } else {
      outErr = "HTTP " + String(outHttpCode) + (errBody.length() ? (": " + errBody.substring(0, 80)) : "");
    }
    return false;
  }

  relayClearHistoryPending = false;
  outTranscript = decodeBase64Utf8(transcriptB64);
  outReply      = decodeBase64Utf8(replyB64);
  if (outReply.length() == 0) {
    cli->stop();
    outErr = "Missing X-Reply-B64 from relay";
    return false;
  }

  applyGeminiDeviceCommands(outReply);

  Serial.println("=============================================");
  if (outTranscript.length() > 0) {
    Serial.printf(">>> TRANSCRIPT: %s\n", outTranscript.c_str());
  }
  Serial.printf(">>> RELAY REPLY (%s | Voice:%s):\n%s\n",
                outTiming.c_str(), outVoice.c_str(), outReply.c_str());
  Serial.println("=============================================");

  stopThinkingSfx();
  bool willSpeak = (savedTtsEnabled && spkInitOk);
  oledReplyViewer.start(outReply, willSpeak);

  // Download MP3 body into PSRAM and play via built-in libhelix-mp3
  size_t mp3Cap = (psramFound() && ESP.getFreePsram() > 600000) ? (384UL * 1024UL) : (64UL * 1024UL);
  uint8_t *mp3Buf = psramFound() ? (uint8_t *)ps_malloc(mp3Cap) : (uint8_t *)malloc(mp3Cap);
  size_t mp3Len = 0;

  if (mp3Buf) {
    auto readBody = [&](size_t maxBytes) {
      uint8_t tmp[1024];
      size_t got = 0;
      uint32_t lastMs = millis();
      while (got < maxBytes && (millis() - lastMs < 12000UL)) {
        int avail = cli->available();
        if (avail <= 0) {
          if (!cli->connected()) break;
          delay(2);
          continue;
        }
        size_t want = maxBytes - got;
        if (want > sizeof(tmp)) want = sizeof(tmp);
        if ((size_t)avail < want) want = (size_t)avail;
        int n = cli->read(tmp, want);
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
      while (readTlsLine(*cli, szLine, 12000)) {
        int semi = szLine.indexOf(';');
        if (semi >= 0) szLine = szLine.substring(0, semi);
        szLine.trim();
        size_t chunkSz = (size_t)strtoul(szLine.c_str(), nullptr, 16);
        if (chunkSz == 0) break;
        readBody(chunkSz);
        String crlf;
        readTlsLine(*cli, crlf, 2000);
      }
    } else if (contentLen != 0) {
      size_t target = (contentLen > 0) ? (size_t)contentLen : mp3Cap;
      readBody(target);
    }
  }
  cli->stop();

  if (willSpeak && mp3Buf && mp3Len >= 32) {
    rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
    playMp3Buffer(mp3Buf, mp3Len);
  } else {
    rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
    playTone(659.25f, 80, 12000);
    playTone(880.00f, 100, 12000);
  }
  oledReplyViewer.setSpeaking(false);

  if (mp3Buf) free(mp3Buf);
  return true;
}

inline void runVoiceToRelay(bool useVadAutoStop = false) {
  if (WiFi.status() != WL_CONNECTED) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.println("[Relay] Cannot send voice: Wi-Fi is offline.");
    drawStatusMessage("OFFLINE", "NO WIFI", "Hold BOOT 3s: Cfg");
    delay(1500);
    return;
  }

  if (savedRelayUrl.length() == 0) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    String ipHint = "Set at " + WiFi.localIP().toString();
    drawStatusMessage("RELAY URL MISSING", "SET URL", ipHint.c_str());
    delay(1800);
    return;
  }

  if (!wavBuffer || !recBuffer) {
    Serial.println("[Relay] Audio buffer not allocated.");
    return;
  }

  VoiceCaptureResult res;
  if (!captureVoiceClip(res, useVadAutoStop)) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    if (res.abortedTooShort) {
      Serial.printf("[REC] Aborted: too short (%lu ms)\n", (unsigned long)res.durationMs);
      drawStatusMessage("VOICE CAPTURE", "TOO SHORT", "Speak longer");
    } else {
      Serial.printf("[REC] Aborted: no speech (peak=%ld, maxRMS=%ld)\n",
                    (long)res.peakAbs, (long)res.maxFrameRms);
      drawStatusMessage("VOICE CAPTURE", "NO SPEECH", "Try speaking louder");
    }
    delay(1200);
    return;
  }

  uint32_t pcmBytes = (uint32_t)(res.samples * sizeof(int16_t));
  size_t wavBytes   = WAV_HEADER_SIZE + pcmBytes;
  buildWavHeader(wavBuffer, pcmBytes, activeRecSampleRate);

  char sendingLine[28];
  snprintf(sendingLine, sizeof(sendingLine), "Relay %.1fs (%uKB)...",
           res.durationMs / 1000.0f, (unsigned)((wavBytes + 512) / 1024));
  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS / 2, BRIGHTNESS);
  drawThinkingFrame(0);
  startThinkingSfx();
  Serial.printf("[Relay] Uploading %.1fs WAV (%u B) to %s...\n",
                res.durationMs / 1000.0f, (unsigned)wavBytes, savedRelayUrl.c_str());

  uint32_t t0 = millis();
  String transcript, reply, voice, timing, err;
  int httpCode = 0;
  bool ok = sendVoiceRelayRequest(wavBuffer, wavBytes, transcript, reply, voice, timing, httpCode, err);

  // Retry once on transient network/TLS/timeout/5xx error
  if (!ok && WiFi.status() == WL_CONNECTED && (httpCode == 0 || httpCode >= 500)) {
    Serial.printf("[Relay] Transient error (%s) -> retrying once...\n", err.c_str());
    drawStatusMessage("RELAY RETRY", "Retrying...", sendingLine);
    ok = sendVoiceRelayRequest(wavBuffer, wavBytes, transcript, reply, voice, timing, httpCode, err);
  }
  stopThinkingSfx();

  uint32_t dt = millis() - t0;

  if (ok) {
    totalVoiceTurns++;
    Serial.printf("[MEM] V2 Turn #%lu (%lu ms) -> FreeHeap:%u B (Min:%u B) | FreePSRAM:%u B\n",
                  (unsigned long)totalVoiceTurns, (unsigned long)dt,
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getFreePsram());
  } else {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.printf("[Relay] ERROR (%lu ms): %s\n", (unsigned long)dt, err.c_str());
    Serial.printf("[MEM] After Error -> FreeHeap:%u B (Min:%u B) | FreePSRAM:%u B\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getFreePsram());
    if (httpCode == 429) {
      drawStatusMessage("QUOTA FINISHED", "API LIMIT", "Try again later");
    } else if (httpCode == 422) {
      drawStatusMessage("VOICE CAPTURE", "NO SPEECH", "Try speaking louder");
    } else if (httpCode == 401 || httpCode == 403) {
      drawStatusMessage("RELAY AUTH", "BAD TOKEN", "Check Portal Token");
    } else if (err.indexOf("timed out") >= 0) {
      drawStatusMessage("RELAY TIMEOUT", "NO REPLY", "Try again");
    } else if (httpCode == 0) {
      drawStatusMessage("RELAY OFFLINE", "CHECK URL", "Try again");
    } else {
      char codeBuf[24];
      snprintf(codeBuf, sizeof(codeBuf), "HTTP %d", httpCode);
      drawStatusMessage("RELAY ERROR", codeBuf, "Check cPanel logs");
    }
    delay(2200);
  }
}
