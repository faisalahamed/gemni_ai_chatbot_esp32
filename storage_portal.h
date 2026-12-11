#pragma once

#include "board_config.h"
#include "oled_ui.h"
#include "audio_io.h"

// ==================== HTML, JSON & WIFI HELPERS ==========
String htmlEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    switch (c) {
      case '&':  out += "&amp;";  break;
      case '<':  out += "&lt;";   break;
      case '>':  out += "&gt;";   break;
      case '"':  out += "&quot;"; break;
      case '\'': out += "&#39;";  break;
      default:   out += c;        break;
    }
  }
  return out;
}

String jsonEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"':  out += "\\\""; break;
      case '\n': out += "\\n";  break;
      case '\r': out += "\\r";  break;
      case '\t': out += "\\t";  break;
      default:
        if ((uint8_t)c >= 0x20) out += c;
        break;
    }
  }
  return out;
}

void loadWiFiCredentials() {
  prefs.begin("wifi_cfg", true);
  savedSsid = prefs.getString("ssid", "");
  savedPass = prefs.getString("pass", "");
  prefs.end();

  if (savedSsid.length() == 0 && strlen(DEFAULT_WIFI_SSID) > 0) {
    savedSsid = DEFAULT_WIFI_SSID;
    savedPass = DEFAULT_WIFI_PASS;
  }
}

void saveWiFiCredentials(const String &ssid, const String &pass) {
  prefs.begin("wifi_cfg", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.end();
  savedSsid = ssid;
  savedPass = pass;
}

void clearWiFiCredentials() {
  prefs.begin("wifi_cfg", false);
  prefs.clear();
  prefs.end();
  savedSsid = "";
  savedPass = "";
}

// ==================== GEMINI API CONFIG (NVS) ============
String maskApiKey(const String &key) {
  if (key.length() == 0) return "";
  if (key.length() <= 8) return "****";
  return key.substring(0, 4) + "..." + key.substring(key.length() - 4);
}

bool isValidChatModel(const String &m) {
  return (m == "gemini-3.5-flash-lite" ||
          m == "gemini-3.1-flash-lite" ||
          m == "gemini-3.5-flash");
}

bool isValidVoiceName(const String &v) {
  return (v == "Kore" || v == "Puck" || v == "Charon" || v == "Zephyr" || v == "Aoede");
}

void loadApiConfig() {
  prefs.begin("api_cfg", true);
  savedApiKey      = prefs.getString("gemini_key", "");
  savedGroqApiKey  = prefs.getString("groq_key", "");
  savedChatModel   = prefs.getString("chat_model", DEFAULT_CHAT_MODEL);
  savedVoiceName   = prefs.getString("voice_name", DEFAULT_VOICE_NAME);
  savedTtsEnabled  = prefs.getBool("tts_enabled", true);
  uint8_t vol      = prefs.getUChar("spk_vol", DEFAULT_SPEAKER_VOLUME_PCT);
  uint8_t wMode    = prefs.getUChar("wake_mode", DEFAULT_WAKE_MODE);
  savedWakePhrases = prefs.getString("wake_phrases", DEFAULT_WAKE_PHRASES);
  uint8_t bMode    = prefs.getUChar("backend_mode", DEFAULT_BACKEND_MODE);
  savedRelayUrl    = prefs.getString("relay_url", DEFAULT_RELAY_URL);
  savedRelayToken  = prefs.getString("relay_token", DEFAULT_RELAY_TOKEN);
  prefs.end();

  savedApiKey.trim();
  savedGroqApiKey.trim();
  savedWakePhrases.trim();
  savedRelayUrl.trim();
  savedRelayToken.trim();
  if (!isValidChatModel(savedChatModel)) savedChatModel = DEFAULT_CHAT_MODEL;
  if (!isValidVoiceName(savedVoiceName)) savedVoiceName = DEFAULT_VOICE_NAME;
  if (vol < 5 || vol > 100) vol = DEFAULT_SPEAKER_VOLUME_PCT;
  if (wMode > WAKE_MODE_CUSTOM) wMode = DEFAULT_WAKE_MODE;
  if (savedWakePhrases.length() == 0) savedWakePhrases = DEFAULT_WAKE_PHRASES;
  if (bMode > BACKEND_V2_RELAY) bMode = DEFAULT_BACKEND_MODE;
  speakerVolumePct = vol;
  savedWakeMode    = wMode;
  savedBackendMode = bMode;
}

void saveRelayConfig(uint8_t backendMode, const String &relayUrl, const String &relayToken) {
  if (backendMode > BACKEND_V2_RELAY) backendMode = DEFAULT_BACKEND_MODE;
  String cleanUrl = relayUrl;
  cleanUrl.trim();
  String cleanTok = relayToken;
  cleanTok.trim();

  prefs.begin("api_cfg", false);
  prefs.putUChar("backend_mode", backendMode);
  prefs.putString("relay_url", cleanUrl);
  prefs.putString("relay_token", cleanTok);
  prefs.end();

  savedBackendMode = backendMode;
  savedRelayUrl    = cleanUrl;
  savedRelayToken  = cleanTok;
}

void saveApiConfig(const String &key, const String &model, const String &voice, bool ttsEnabled,
                   uint8_t volPct = speakerVolumePct, uint8_t wakeMode = savedWakeMode,
                   const String &wakePhrases = savedWakePhrases,
                   const String &groqKey = savedGroqApiKey) {
  if (volPct < 5 || volPct > 100) volPct = DEFAULT_SPEAKER_VOLUME_PCT;
  if (wakeMode > WAKE_MODE_CUSTOM) wakeMode = DEFAULT_WAKE_MODE;
  String cleanPhrases = wakePhrases;
  cleanPhrases.trim();
  if (cleanPhrases.length() == 0) cleanPhrases = DEFAULT_WAKE_PHRASES;
  String cleanGroq = groqKey;
  cleanGroq.trim();

  prefs.begin("api_cfg", false);
  prefs.putString("gemini_key", key);
  prefs.putString("groq_key", cleanGroq);
  prefs.putString("chat_model", model);
  prefs.putString("voice_name", voice);
  prefs.putBool("tts_enabled", ttsEnabled);
  prefs.putUChar("spk_vol", volPct);
  prefs.putUChar("wake_mode", wakeMode);
  prefs.putString("wake_phrases", cleanPhrases);
  prefs.end();

  savedApiKey      = key;
  savedGroqApiKey  = cleanGroq;
  savedChatModel   = model;
  savedVoiceName   = voice;
  savedTtsEnabled  = ttsEnabled;
  speakerVolumePct = volPct;
  savedWakeMode    = wakeMode;
  savedWakePhrases = cleanPhrases;
}

void clearApiConfig() {
  prefs.begin("api_cfg", false);
  prefs.remove("gemini_key");
  prefs.end();
  savedApiKey = "";
}

String buildStatusJson() {
  bool connected = (WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0);
  String ssid    = connected ? WiFi.SSID() : savedSsid;
  int32_t rssi   = connected ? WiFi.RSSI() : 0;
  String ip      = connected ? WiFi.localIP().toString() : String("");
  String apIp    = apPortalActive ? WiFi.softAPIP().toString() : String("");

  String out;
  out.reserve(320);
  out += "{";
  out += "\"connected\":" + String(connected ? "true" : "false") + ",";
  out += "\"connecting\":" + String((wifiConnecting || pendingStaSwitch) ? "true" : "false") + ",";
  out += "\"apActive\":" + String(apPortalActive ? "true" : "false") + ",";
  out += "\"ssid\":\"" + jsonEscape(ssid) + "\",";
  out += "\"rssi\":" + String(rssi) + ",";
  out += "\"ip\":\"" + jsonEscape(ip) + "\",";
  out += "\"apIp\":\"" + jsonEscape(apIp) + "\",";
  out += "\"hasSavedWifi\":" + String(savedSsid.length() > 0 ? "true" : "false") + ",";
  out += "\"apiConfigured\":" + String(savedApiKey.length() > 0 ? "true" : "false") + ",";
  out += "\"apiMasked\":\"" + jsonEscape(maskApiKey(savedApiKey)) + "\",";
  out += "\"groqConfigured\":" + String(savedGroqApiKey.length() > 0 ? "true" : "false") + ",";
  out += "\"groqMasked\":\"" + jsonEscape(maskApiKey(savedGroqApiKey)) + "\",";
  out += "\"model\":\"" + jsonEscape(savedChatModel) + "\",";
  out += "\"voice\":\"" + jsonEscape(savedVoiceName) + "\",";
  out += "\"tts\":" + String(savedTtsEnabled ? "true" : "false") + ",";
  out += "\"vol\":" + String((int)speakerVolumePct) + ",";
  out += "\"wakeMode\":" + String((int)savedWakeMode) + ",";
  out += "\"wakePhrases\":\"" + jsonEscape(savedWakePhrases) + "\",";
  out += "\"backendMode\":" + String((int)savedBackendMode) + ",";
  out += "\"relayUrl\":\"" + jsonEscape(savedRelayUrl) + "\",";
  out += "\"relayTokenSet\":" + String(savedRelayToken.length() > 0 ? "true" : "false") + ",";
  out += "\"relayTokenMasked\":\"" + jsonEscape(maskApiKey(savedRelayToken)) + "\"";
  out += "}";
  return out;
}

void refreshWiFiScanList() {
  Serial.println("[WiFi] Scanning nearby 2.4 GHz networks...");
  int n = WiFi.scanNetworks(false, false);
  if (n < 0) {
    WiFi.scanDelete();
    delay(120);
    n = WiFi.scanNetworks(false, false);
  }
  String html = "";
  if (n <= 0) {
    html = "<div class='empty'>No 2.4 GHz networks found nearby. Click Rescan or type SSID manually.</div>";
  } else {
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      if (ssid.length() == 0) continue;
      int32_t rssi = WiFi.RSSI(i);
      bool openNet = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
      String esc = htmlEscape(ssid);
      html += "<button type='button' class='net' data-ssid=\"" + esc + "\" onclick='pickNet(this)'>";
      html += "<span>" + esc + (openNet ? " <small>(Open)</small>" : "") + "</span>";
      html += "<span class='rssi'>" + String(rssi) + " dBm</span></button>";
    }
  }
  WiFi.scanDelete();
  cachedScanHtml = html;
  Serial.printf("[WiFi] Scan complete (%d networks found).\n", n > 0 ? n : 0);
}

void startSetupPortal(const char *reasonMsg) {
  pauseWakeWord();
  oledReplyViewer.dismiss();
  apShutdownAtMs = 0;
  apUserSaved = false;
  apEnteredAtMs = millis();
  if (reasonMsg && strlen(reasonMsg) > 0) {
    lastWifiNotice = reasonMsg;
  }
  if (!apPortalActive) {
    // Stop any active STA connect/channel-hop so SoftAP & scan stay rock-solid
    if (wifiConnecting || WiFi.status() != WL_CONNECTED) {
      wifiConnecting = false;
      WiFi.disconnect(false);
      delay(50);
    }
    WiFi.mode(WIFI_AP_STA);
    IPAddress apIP(192, 168, 4, 1);
    IPAddress netMsk(255, 255, 255, 0);
    WiFi.softAPConfig(apIP, apIP, netMsk);
    bool apOk = WiFi.softAP(SETUP_AP_SSID, nullptr, 1);
    delay(120);
    dnsServer.start(DNS_PORT, "*", apIP);
    apPortalActive = true;

    Serial.println("\n=============================================");
    Serial.printf("[WiFi] Setup Hotspot %s: %s\n", apOk ? "Started" : "FAILED", SETUP_AP_SSID);
    Serial.printf("[WiFi] Open in browser:       http://%s\n", WiFi.softAPIP().toString().c_str());
    Serial.println("=============================================\n");
  }
  if (cachedScanHtml.length() == 0) {
    refreshWiFiScanList();
  }
}

void stopSetupPortal() {
  apShutdownAtMs = 0;
  apUserSaved = false;
  if (!apPortalActive) return;
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apPortalActive = false;
  Serial.println("[WiFi] Setup Hotspot closed (Station mode active).");
}

void startStaConnection(const String &ssid, const String &pass) {
  if (ssid.length() == 0) return;

  if (apPortalActive) {
    WiFi.mode(WIFI_AP_STA);
  } else {
    WiFi.mode(WIFI_STA);
  }
  WiFi.setAutoReconnect(true);
  WiFi.disconnect(false, false);
  delay(50);

  Serial.printf("[WiFi] Connecting to SSID: \"%s\" ...\n", ssid.c_str());
  WiFi.begin(ssid.c_str(), pass.c_str());
  wifiConnecting = true;
  wifiConnectStartMs = millis();
}

String buildPortalHtml() {
  bool connected = (WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0);
  String currentIp = connected ? WiFi.localIP().toString()
                               : (apPortalActive ? WiFi.softAPIP().toString() : String("0.0.0.0"));

  String initialNotice = lastWifiNotice;
  if (lastApiNotice.length() > 0) {
    if (initialNotice.length() > 0) initialNotice += " ";
    initialNotice += lastApiNotice;
  }

  String page;
  page.reserve(9500);
  page += "<!DOCTYPE html><html lang='en'><head><meta charset='UTF-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>ESP32-S3 Setup Portal</title><style>";
  page += "body{font-family:system-ui,-apple-system,sans-serif;background:#0f172a;color:#f8fafc;margin:0;padding:16px;display:flex;justify-content:center}";
  page += ".card{width:100%;max-width:440px;background:#1e293b;border:1px solid #334155;border-radius:14px;padding:20px;box-shadow:0 10px 25px rgba(0,0,0,.35)}";
  page += "h1{font-size:1.25rem;margin:0 0 4px;color:#38bdf8}h2{font-size:1.05rem;margin:0 0 6px;color:#38bdf8}p.sub{margin:0 0 14px;font-size:.85rem;color:#94a3b8}";
  page += "hr.div{border:none;border-top:1px solid #334155;margin:18px 0 14px}";
  page += ".status{background:#0f172a;border-radius:10px;padding:12px;margin-bottom:14px;font-size:.88rem;line-height:1.55;border:1px solid #334155}";
  page += ".ok{color:#4ade80;font-weight:600}.warn{color:#fbbf24;font-weight:600}";
  page += ".notice{background:#3b2f1e;border:1px solid #d97706;color:#fde68a;padding:10px 12px;border-radius:8px;font-size:.84rem;margin-bottom:12px;line-height:1.45}";
  page += ".ok-msg{background:#143322;border:1px solid #22c55e;color:#bbf7d0}";
  page += ".notice a{color:#7dd3fc;font-weight:600}";
  page += "label{display:block;font-size:.83rem;color:#cbd5e1;margin:10px 0 4px}";
  page += "input[type=text],input[type=password],select{width:100%;box-sizing:border-box;padding:10px 12px;border-radius:8px;border:1px solid #475569;background:#0f172a;color:#fff;font-size:.95rem}";
  page += ".row{display:flex;align-items:center;gap:8px;margin-top:8px;font-size:.83rem;color:#94a3b8}";
  page += ".btn{width:100%;padding:11px;border:none;border-radius:8px;font-size:.95rem;font-weight:600;cursor:pointer;margin-top:14px}";
  page += ".btn-primary{background:#0284c7;color:#fff}.btn-primary:hover{background:#0369a1}.btn-primary:disabled{opacity:.6;cursor:wait}";
  page += ".btn-danger{background:#7f1d1d;color:#fecaca;margin-top:8px;font-size:.86rem;padding:9px}";
  page += ".clear-row{display:flex;gap:8px;margin-top:8px}.clear-row .btn{margin-top:0}";
  page += ".link-btn{background:none;border:none;color:#38bdf8;font-size:.82rem;cursor:pointer;padding:0}";
  page += ".nets{max-height:180px;overflow-y:auto;margin:8px 0 6px;display:flex;flex-direction:column;gap:6px}";
  page += ".net{display:flex;justify-content:space-between;align-items:center;width:100%;text-align:left;padding:9px 11px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#f1f5f9;cursor:pointer;font-size:.88rem}";
  page += ".net:hover{border-color:#38bdf8}.rssi{color:#94a3b8;font-size:.78rem}.empty{font-size:.83rem;color:#94a3b8;padding:8px 0}";
  page += "</style></head><body><div class='card'>";
  page += "<h1>ESP32-S3 N16R8 Setup</h1><p class='sub'>2.4 GHz Wi-Fi &amp; Gemini Voice Chatbot Configuration</p>";

  page += "<div id='msgBox' class='notice'" + String(initialNotice.length() > 0 ? "" : " style='display:none'") + ">";
  page += htmlEscape(initialNotice) + "</div>";

  page += "<div id='statusBox' class='status'>";
  if (connected) {
    page += "Wi-Fi: <span class='ok'>Connected</span> (<b>" + htmlEscape(WiFi.SSID()) + "</b>, " + String(WiFi.RSSI()) + " dBm)<br>";
    page += "LAN IP: <b><a href='http://" + currentIp + "/' style='color:#7dd3fc'>" + currentIp + "</a></b><br>";
  } else if (wifiConnecting) {
    page += "Wi-Fi: <span class='warn'>Connecting to " + htmlEscape(savedSsid) + "...</span><br>";
    page += "Setup IP: <b>" + currentIp + "</b><br>";
  } else {
    page += "Wi-Fi: <span class='warn'>Setup Hotspot (" + String(SETUP_AP_SSID) + ")</span><br>";
    page += "Setup IP: <b>" + currentIp + "</b><br>";
  }
  if (savedApiKey.length() > 0) {
    page += "API Key: <span class='ok'>Configured (" + htmlEscape(maskApiKey(savedApiKey)) + ")</span><br>";
  } else {
    page += "API Key: <span class='warn'>Not Set</span><br>";
  }
  if (savedGroqApiKey.length() > 0) {
    page += "Groq TTS Fallback: <span class='ok'>Configured (" + htmlEscape(maskApiKey(savedGroqApiKey)) + ")</span><br>";
  }
  page += "Model: <b>" + htmlEscape(savedChatModel) + "</b> | Voice: <b>" + htmlEscape(savedVoiceName) + "</b> | TTS: <b>" + String(savedTtsEnabled ? "ON" : "OFF") + "</b><br>";
  page += "Wake Word: <b>" + String(savedWakeMode == WAKE_MODE_HIESP ? "Hi ESP (WakeNet9)" : (savedWakeMode == WAKE_MODE_CUSTOM ? htmlEscape(savedWakePhrases) : String("OFF (Button Only)"))) + "</b><br>";
  page += "Backend: <b>" + String(savedBackendMode == BACKEND_V2_RELAY ? "V2 cPanel Relay" : "V1 Direct") + "</b>";
  if (savedBackendMode == BACKEND_V2_RELAY) {
    page += savedRelayToken.length() > 0 ? " (Token: <span class='ok'>" + htmlEscape(maskApiKey(savedRelayToken)) + "</span>)" : " (<span class='warn'>No Token</span>)";
  }
  page += "</div>";

  page += "<div style='display:flex;justify-content:space-between;align-items:center'>";
  page += "<label style='margin:0'>Nearby 2.4 GHz Networks (tap to select)</label>";
  page += "<button type='button' id='scanBtn' class='link-btn' onclick='scanNets()'>&#x21bb; Rescan</button></div>";
  page += "<div id='netList' class='nets'>";
  page += (cachedScanHtml.length() > 0) ? cachedScanHtml : String("<div class='empty'>Tap Rescan to scan nearby 2.4 GHz networks.</div>");
  page += "</div>";

  // Unified single form for both Wi-Fi and Gemini API
  page += "<form id='setupForm' method='POST' action='/save'>";
  page += "<label for='ssid'>Wi-Fi Name (SSID)</label>";
  page += "<input id='ssid' name='ssid' type='text' maxlength='32' placeholder='Enter 2.4 GHz Wi-Fi SSID' value=\"" + htmlEscape(savedSsid) + "\">";
  page += "<label for='pass'>Wi-Fi Password</label>";
  page += "<input id='pass' name='pass' type='password' maxlength='64' placeholder='";
  page += (savedSsid.length() > 0) ? "Leave blank to keep saved password" : "Enter Wi-Fi password";
  page += "'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var p=document.getElementById('pass');p.type=this.checked?'text':'password';\"> Show password</label>";
  page += "<label class='row'><input id='openNet' name='openNet' type='checkbox' value='1'> Open Wi-Fi (no password)</label>";

  page += "<hr class='div'><h2>Gemini Chatbot API</h2>";
  page += "<div style='display:flex;justify-content:space-between;align-items:baseline'>";
  page += "<label for='apikey'>Google AI Studio (Gemini) API Key</label>";
  page += "<a href='https://aistudio.google.com/apikey' target='_blank' rel='noopener' class='link-btn'>Create Key &#x2197;</a></div>";
  page += "<input id='apikey' name='apikey' type='password' maxlength='128' placeholder='";
  page += (savedApiKey.length() > 0) ? "Leave blank to keep saved key" : "Paste Gemini API key (AQ.../AIza...)";
  page += "'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var k=document.getElementById('apikey');k.type=this.checked?'text':'password';\"> Show API key</label>";

  page += "<div style='display:flex;justify-content:space-between;align-items:baseline'>";
  page += "<label for='groqkey'>Groq API Key (Optional - TTS Fallback)</label>";
  page += "<a href='https://console.groq.com/keys' target='_blank' rel='noopener' class='link-btn'>Create Key &#x2197;</a></div>";
  page += "<input id='groqkey' name='groqkey' type='password' maxlength='128' placeholder='";
  page += (savedGroqApiKey.length() > 0) ? "Leave blank to keep saved Groq key" : "Paste Groq API key (gsk_...)";
  page += "'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var g=document.getElementById('groqkey');g.type=this.checked?'text':'password';\"> Show Groq key</label>";
  page += "<p class='sub' style='margin:4px 0 0'>First time using Groq TTS? <a href='https://console.groq.com/playground?model=canopylabs/orpheus-v1-english' target='_blank' rel='noopener' style='color:#38bdf8'>Accept Orpheus terms &#x2197;</a></p>";

  page += "<label for='model'>Chat Model</label>";
  page += "<select id='model' name='model'>";
  page += String("<option value='gemini-3.1-flash-lite'") + (savedChatModel == "gemini-3.1-flash-lite" ? " selected" : "") + ">gemini-3.1-flash-lite (Default)</option>";
  page += String("<option value='gemini-3.5-flash-lite'") + (savedChatModel == "gemini-3.5-flash-lite" ? " selected" : "") + ">gemini-3.5-flash-lite (Fast / Best Free Quota)</option>";
  page += String("<option value='gemini-3.5-flash'") + (savedChatModel == "gemini-3.5-flash" ? " selected" : "") + ">gemini-3.5-flash (Balanced / Smarter)</option>";
  page += "</select>";

  page += "<label for='voice'>TTS Voice</label>";
  page += "<select id='voice' name='voice'>";
  const char *voices[] = {"Kore", "Puck", "Charon", "Zephyr", "Aoede"};
  for (const char *v : voices) {
    page += "<option value='" + String(v) + "'" + (savedVoiceName == v ? " selected" : "") + ">" + String(v) + "</option>";
  }
  page += "</select>";

  page += "<label class='row'><input id='tts' name='tts' type='checkbox' value='1'" + String(savedTtsEnabled ? " checked" : "") + "> Speak Replies (TTS)</label>";

  page += "<label for='vol'>Speaker Volume</label>";
  page += "<select id='vol' name='vol'>";
  const uint8_t vols[] = {10, 20, 35, 50, 75, 100};
  for (uint8_t v : vols) {
    page += "<option value='" + String((int)v) + "'" + (speakerVolumePct == v ? " selected" : "") + ">" + String((int)v) + "%</option>";
  }
  page += "</select>";

  page += "<hr class='div'><h2>Backend Mode (V1 vs V2 Relay)</h2>";
  page += "<label for='backendMode'>Voice Processing Backend</label>";
  page += "<select id='backendMode' name='backendMode' onchange='toggleRelayBox()'>";
  page += String("<option value='1'") + (savedBackendMode == BACKEND_V2_RELAY ? " selected" : "") + ">V2 cPanel Relay (Groq Whisper + Gemini + Edge TTS)</option>";
  page += String("<option value='0'") + (savedBackendMode == BACKEND_V1_DIRECT ? " selected" : "") + ">V1 Direct (ESP32 -> Gemini + Groq TTS)</option>";
  page += "</select>";

  page += "<div id='relayBox' style='" + String(savedBackendMode == BACKEND_V2_RELAY ? "" : "display:none") + "'>";
  page += "<label for='relayUrl'>cPanel Relay Endpoint URL</label>";
  page += "<input id='relayUrl' name='relayUrl' type='text' maxlength='180' placeholder='https://amarbusiness.net/voice-relay/voice-relay' value=\"" + htmlEscape(savedRelayUrl) + "\">";
  page += "<label for='relayToken'>Relay Secret Token (X-Relay-Token)</label>";
  page += "<input id='relayToken' name='relayToken' type='password' maxlength='96' placeholder='";
  page += (savedRelayToken.length() > 0) ? "Leave blank to keep saved token" : "Enter RELAY_TOKEN (e.g. asdf123456)";
  page += "'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var r=document.getElementById('relayToken');r.type=this.checked?'text':'password';\"> Show relay token</label>";
  page += "</div>";

  page += "<hr class='div'><h2>Hands-Free Wake Word</h2>";
  page += "<label for='wakeMode'>Wake Activation Mode</label>";
  page += "<select id='wakeMode' name='wakeMode' onchange='toggleWakeBox()'>";
  page += String("<option value='0'") + (savedWakeMode == WAKE_MODE_OFF ? " selected" : "") + ">Off (BOOT Button Only)</option>";
  page += String("<option value='1'") + (savedWakeMode == WAKE_MODE_HIESP ? " selected" : "") + ">Built-in \"Hi ESP\" (WakeNet9 - Best Accuracy)</option>";
  page += String("<option value='2'") + (savedWakeMode == WAKE_MODE_CUSTOM ? " selected" : "") + ">Custom English Phrase(s) (MultiNet7)</option>";
  page += "</select>";

  page += "<div id='wakePhraseBox' style='" + String(savedWakeMode == WAKE_MODE_CUSTOM ? "" : "display:none") + "'>";
  page += "<label for='wakePhrases'>Custom Wake Phrase(s)</label>";
  page += "<input id='wakePhrases' name='wakePhrases' type='text' maxlength='120' placeholder='Hey Jarvis, Jarvis, Hi ESP, Hi E S P' value=\"" + htmlEscape(savedWakePhrases) + "\">";
  page += "<p class='sub' style='margin:6px 0 0'>Comma-separated (max 4). Use 2-4 syllable English phrases for best accuracy.</p>";
  page += "</div>";

  page += "<button id='saveBtn' class='btn btn-primary' type='submit'>Save Settings</button></form>";

  page += "<div class='clear-row'>";
  page += "<button id='clearWifiBtn' type='button' class='btn btn-danger' style='" + String(savedSsid.length() > 0 ? "" : "display:none") + "' onclick=\"clearItem('/clear-wifi','Forget saved Wi-Fi credentials?')\">Forget Wi-Fi</button>";
  page += "<button id='clearApiBtn' type='button' class='btn btn-danger' style='" + String(savedApiKey.length() > 0 ? "" : "display:none") + "' onclick=\"clearItem('/clear-api','Clear saved Gemini API key?')\">Clear API Key</button>";
  page += "</div>";

  page += "<script>";
  page += "var pollTimer=null,pollCount=0;";
  page += "function esc(s){return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/\"/g,'&quot;');}";
  page += "function pickNet(el){document.getElementById('ssid').value=el.getAttribute('data-ssid');document.getElementById('pass').focus();}";
  page += "function showMsg(html,ok){var m=document.getElementById('msgBox');m.className='notice'+(ok?' ok-msg':'');m.innerHTML=html;m.style.display='block';}";
  page += "function req(method,url,body,ms,cb){var done=false;function fin(a,b){if(done)return;done=true;cb(a,b);}var x=new XMLHttpRequest();x.open(method,url,true);x.timeout=ms||8000;";
  page += "if(body!==null)x.setRequestHeader('Content-Type','application/x-www-form-urlencoded');";
  page += "x.onreadystatechange=function(){if(x.readyState===4){fin(x.status>=200&&x.status<300,x.responseText);}};";
  page += "x.ontimeout=function(){fin(false,'');};x.onerror=function(){fin(false,'');};x.send(body);}";
  page += "function renderStatus(st){";
  page += "var h='';";
  page += "if(st.connected){h+=\"Wi-Fi: <span class='ok'>Connected</span> (<b>\"+esc(st.ssid)+\"</b>, \"+st.rssi+\" dBm)<br>LAN IP: <b><a href='http://\"+esc(st.ip)+\"/' style='color:#7dd3fc'>\"+esc(st.ip)+\"</a></b><br>\";}";
  page += "else if(st.connecting){h+=\"Wi-Fi: <span class='warn'>Connecting to \"+esc(st.ssid)+\"...</span><br>Setup IP: <b>\"+esc(st.apIp||'0.0.0.0')+\"</b><br>\";}";
  page += "else{h+=\"Wi-Fi: <span class='warn'>Setup Hotspot (" + String(SETUP_AP_SSID) + ")</span><br>Setup IP: <b>\"+esc(st.apIp||'192.168.4.1')+\"</b><br>\";}";
  page += "h+=st.apiConfigured?\"API Key: <span class='ok'>Configured (\"+esc(st.apiMasked)+\")</span><br>\":\"API Key: <span class='warn'>Not Set</span><br>\";";
  page += "if(st.groqConfigured){h+=\"Groq TTS Fallback: <span class='ok'>Configured (\"+esc(st.groqMasked)+\")</span><br>\";}";
  page += "h+=\"Model: <b>\"+esc(st.model)+\"</b> | Voice: <b>\"+esc(st.voice)+\"</b> | TTS: <b>\"+(st.tts?'ON':'OFF')+\"</b><br>\";";
  page += "var wm=st.wakeMode===1?'Hi ESP (WakeNet9)':(st.wakeMode===2?esc(st.wakePhrases):'OFF (Button Only)');";
  page += "h+=\"Wake Word: <b>\"+wm+\"</b><br>\";";
  page += "h+=\"Backend: <b>\"+(st.backendMode===1?'V2 cPanel Relay':'V1 Direct')+\"</b>\";";
  page += "if(st.backendMode===1){h+=st.relayTokenSet?\" (Token: <span class='ok'>\"+esc(st.relayTokenMasked)+\"</span>)\":\" (<span class='warn'>No Token</span>)\";}";
  page += "document.getElementById('statusBox').innerHTML=h;";
  page += "document.getElementById('clearWifiBtn').style.display=st.hasSavedWifi?'block':'none';";
  page += "document.getElementById('clearApiBtn').style.display=st.apiConfigured?'block':'none';";
  page += "document.getElementById('pass').placeholder=st.hasSavedWifi?'Leave blank to keep saved password':'Enter Wi-Fi password';";
  page += "document.getElementById('apikey').placeholder=st.apiConfigured?'Leave blank to keep saved key':'Paste Gemini API key (AQ.../AIza...)';";
  page += "document.getElementById('groqkey').placeholder=st.groqConfigured?'Leave blank to keep saved Groq key':'Paste Groq API key (gsk_...)';";
  page += "document.getElementById('relayToken').placeholder=st.relayTokenSet?'Leave blank to keep saved token':'Enter RELAY_TOKEN (e.g. asdf123456)';";
  page += "}";
  page += "function startPoll(){if(pollTimer)clearInterval(pollTimer);pollCount=0;pollTimer=setInterval(function(){pollCount++;";
  page += "req('GET','/api/status',null,4000,function(ok,txt){if(!ok){if(pollCount>=15){clearInterval(pollTimer);pollTimer=null;}return;}";
  page += "try{var st=JSON.parse(txt);renderStatus(st);";
  page += "if(st.connected){clearInterval(pollTimer);pollTimer=null;showMsg(\"Connected to <b>\"+esc(st.ssid)+\"</b>! Open <a href='http://\"+esc(st.ip)+\"/'>http://\"+esc(st.ip)+\"/</a>\",true);}";
  page += "else if(!st.connecting||pollCount>=15){clearInterval(pollTimer);pollTimer=null;if(!st.connected&&!st.connecting)showMsg('Could not connect to router. Check SSID/password (must be 2.4 GHz).',false);}";
  page += "}catch(e){}});},1000);}";
  page += "function scanNets(){var b=document.getElementById('scanBtn');b.disabled=true;b.innerHTML='Scanning...';";
  page += "req('GET','/api/scan',null,10000,function(ok,txt){if(ok)document.getElementById('netList').innerHTML=txt;b.disabled=false;b.innerHTML='&#x21bb; Rescan';});}";
  page += "function clearItem(url,q){if(!confirm(q))return;req('POST',url,'ajax=1',6000,function(ok,txt){if(!ok){showMsg('Request failed.',false);return;}";
  page += "try{var d=JSON.parse(txt);if(d.status)renderStatus(d.status);showMsg(esc(d.message||'Cleared.'),true);}catch(e){showMsg('Cleared.',true);}});}" ;
  page += "function toggleWakeBox(){document.getElementById('wakePhraseBox').style.display=(document.getElementById('wakeMode').value==='2')?'block':'none';}";
  page += "function toggleRelayBox(){document.getElementById('relayBox').style.display=(document.getElementById('backendMode').value==='1')?'block':'none';}";
  page += "document.getElementById('setupForm').onsubmit=function(e){if(e&&e.preventDefault)e.preventDefault();";
  page += "var btn=document.getElementById('saveBtn');btn.disabled=true;btn.innerHTML='Saving...';";
  page += "var kv=['ajax=1','ssid='+encodeURIComponent(document.getElementById('ssid').value),'pass='+encodeURIComponent(document.getElementById('pass').value),'apikey='+encodeURIComponent(document.getElementById('apikey').value),'groqkey='+encodeURIComponent(document.getElementById('groqkey').value),'model='+encodeURIComponent(document.getElementById('model').value),'voice='+encodeURIComponent(document.getElementById('voice').value),'vol='+encodeURIComponent(document.getElementById('vol').value),'backendMode='+encodeURIComponent(document.getElementById('backendMode').value),'relayUrl='+encodeURIComponent(document.getElementById('relayUrl').value),'relayToken='+encodeURIComponent(document.getElementById('relayToken').value),'wakeMode='+encodeURIComponent(document.getElementById('wakeMode').value),'wakePhrases='+encodeURIComponent(document.getElementById('wakePhrases').value)];";
  page += "if(document.getElementById('openNet').checked)kv.push('openNet=1');";
  page += "if(document.getElementById('tts').checked)kv.push('tts=1');";
  page += "req('POST','/save',kv.join('&'),8000,function(ok,txt){";
  page += "if(!ok){btn.disabled=false;btn.innerHTML='Save Settings';showMsg('Save timed out or connection lost. Check OLED screen for status.',false);return;}";
  page += "try{var d=JSON.parse(txt);if(d.status)renderStatus(d.status);showMsg(esc(d.message||'Saved.'),!!d.ok);";
  page += "if(d.ok){document.getElementById('pass').value='';document.getElementById('apikey').value='';document.getElementById('groqkey').value='';document.getElementById('relayToken').value='';document.getElementById('openNet').checked=false;}";
  page += "if(d.rebooting){if(pollTimer){clearInterval(pollTimer);pollTimer=null;}btn.disabled=true;btn.innerHTML='Rebooting...';}";
  page += "else{btn.disabled=false;btn.innerHTML='Save Settings';if(d.wifiReconnecting)startPoll();}";
  page += "}catch(err){btn.disabled=false;btn.innerHTML='Save Settings';showMsg('Saved.',true);}});return false;};";
  page += String(wifiConnecting ? "startPoll();" : "");
  page += "</script></div></body></html>";
  return page;
}

void setupWebServerRoutes() {
  webServer.on("/", HTTP_GET, []() {
    webServer.send(200, "text/html", buildPortalHtml());
  });

  webServer.on("/api/status", HTTP_GET, []() {
    webServer.send(200, "application/json", buildStatusJson());
  });

  webServer.on("/api/scan", HTTP_GET, []() {
    refreshWiFiScanList();
    webServer.send(200, "text/html", cachedScanHtml);
  });

  webServer.on("/save", HTTP_POST, []() {
    String ssid  = webServer.arg("ssid");
    String pass  = webServer.arg("pass");
    bool openNet = webServer.hasArg("openNet");
    String key   = webServer.arg("apikey");
    String gKey  = webServer.arg("groqkey");
    String model = webServer.arg("model");
    String voice = webServer.arg("voice");
    bool tts     = webServer.hasArg("tts");
    int volArg   = webServer.hasArg("vol") ? webServer.arg("vol").toInt() : (int)speakerVolumePct;
    if (volArg < 5 || volArg > 100) volArg = DEFAULT_SPEAKER_VOLUME_PCT;
    uint8_t volPct = (uint8_t)volArg;

    int wmArg    = webServer.hasArg("wakeMode") ? webServer.arg("wakeMode").toInt() : (int)savedWakeMode;
    if (wmArg < WAKE_MODE_OFF || wmArg > WAKE_MODE_CUSTOM) wmArg = DEFAULT_WAKE_MODE;
    uint8_t wMode = (uint8_t)wmArg;
    String wPhrases = webServer.hasArg("wakePhrases") ? webServer.arg("wakePhrases") : savedWakePhrases;
    wPhrases.trim();
    if (wPhrases.length() == 0) wPhrases = DEFAULT_WAKE_PHRASES;

    int bmArg = webServer.hasArg("backendMode") ? webServer.arg("backendMode").toInt() : (int)savedBackendMode;
    if (bmArg < BACKEND_V1_DIRECT || bmArg > BACKEND_V2_RELAY) bmArg = DEFAULT_BACKEND_MODE;
    uint8_t bMode = (uint8_t)bmArg;
    String rUrl = webServer.hasArg("relayUrl") ? webServer.arg("relayUrl") : savedRelayUrl;
    String rTok = webServer.hasArg("relayToken") ? webServer.arg("relayToken") : "";
    rUrl.trim();
    rTok.trim();
    String finalRelayTok = (rTok.length() > 0) ? rTok : savedRelayToken;
    bool relayChanged = (bMode != savedBackendMode) || (rUrl != savedRelayUrl) || (rTok.length() > 0);

    ssid.trim();
    key.trim();
    gKey.trim();
    model.trim();
    voice.trim();

    if (!isValidChatModel(model)) model = DEFAULT_CHAT_MODEL;
    if (!isValidVoiceName(voice)) voice = DEFAULT_VOICE_NAME;

    bool ok = true;
    String msg = "";

    // 1. Update Gemini API & Audio settings (preserving savedApiKey when left blank)
    String finalKey  = (key.length() > 0) ? key : savedApiKey;
    String finalGroq = (gKey.length() > 0) ? gKey : savedGroqApiKey;
    bool apiChanged = (key.length() > 0) ||
                      (gKey.length() > 0) ||
                      (model != savedChatModel) ||
                      (voice != savedVoiceName) ||
                      (tts != savedTtsEnabled) ||
                      (volPct != speakerVolumePct) ||
                      (wMode != savedWakeMode) ||
                      (wPhrases != savedWakePhrases);

    if (apiChanged) {
      saveApiConfig(finalKey, model, voice, tts, volPct, wMode, wPhrases, finalGroq);
      Serial.printf("[API] Saved config: Key=%s | Model=%s | Voice=%s | TTS=%s | Vol=%u%%\n",
                    savedApiKey.length() > 0 ? maskApiKey(savedApiKey).c_str() : "NONE",
                    savedChatModel.c_str(),
                    savedVoiceName.c_str(),
                    savedTtsEnabled ? "ON" : "OFF",
                    (unsigned)speakerVolumePct);
      msg += (savedApiKey.length() > 0) ? "API & audio settings saved. " : "Preferences saved. ";
    }
    if (relayChanged) {
      saveRelayConfig(bMode, rUrl, finalRelayTok);
      Serial.printf("[Relay] Saved config: Mode=%s | URL=%s | Token=%s\n",
                    savedBackendMode == BACKEND_V2_RELAY ? "V2_RELAY" : "V1_DIRECT",
                    savedRelayUrl.c_str(),
                    savedRelayToken.length() > 0 ? maskApiKey(savedRelayToken).c_str() : "NONE");
      msg += "Relay settings saved. ";
    }

    // 2. Save Wi-Fi credentials (preserving savedPass if SSID unchanged and password blank)
    if (ssid.length() > 0) {
      bool wifiChanged = (ssid != savedSsid) || (pass.length() > 0) || openNet;
      if (wifiChanged) {
        String finalPass = openNet ? String("") : ((pass.length() > 0 || ssid != savedSsid) ? pass : savedPass);
        saveWiFiCredentials(ssid, finalPass);
        Serial.printf("[WiFi] Saved SSID: \"%s\"\n", ssid.c_str());
        msg += "Wi-Fi credentials saved. ";
      }
    }

    if (savedSsid.length() == 0 && savedApiKey.length() == 0 && !apiChanged && !relayChanged) {
      ok = false;
      msg = "Enter a Wi-Fi SSID or Gemini API key to save.";
    }

    bool doReboot = false;
    if (ok) {
      lastWifiNotice = "";
      lastApiNotice = "";
      pendingStaSwitch = false;
      pendingReboot = true;
      pendingRebootMs = millis();
      doReboot = true;
      msg += "Rebooting ESP32-S3 to apply settings...";
      drawStatusMessage("SETTINGS SAVED", "Rebooting...", "Applying config...");
    }

    Serial.printf("[Portal] /save ok=%d reboot=%d\n", ok ? 1 : 0, doReboot ? 1 : 0);

    if (webServer.hasArg("ajax")) {
      String resp = "{\"ok\":" + String(ok ? "true" : "false") +
                    ",\"rebooting\":" + String(doReboot ? "true" : "false") +
                    ",\"wifiReconnecting\":false" +
                    ",\"message\":\"" + jsonEscape(msg) + "\"" +
                    ",\"status\":" + buildStatusJson() + "}";
      webServer.send(200, "application/json", resp);
    } else if (doReboot) {
      String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
      html += "<style>body{font-family:system-ui,sans-serif;background:#0f172a;color:#f8fafc;padding:24px;text-align:center}";
      html += ".box{max-width:400px;margin:30px auto;background:#1e293b;padding:20px;border-radius:12px;border:1px solid #334155}</style></head>";
      html += "<body><div class='box'><h2 style='color:#4ade80;margin-top:0'>Settings Saved!</h2>";
      html += "<p>ESP32-S3 is rebooting to apply your Wi-Fi and Gemini API configuration.</p>";
      html += "<p style='color:#94a3b8;font-size:.9rem'>Check the <b>OLED screen</b> for the connected IP and status.</p>";
      html += "</div></body></html>";
      webServer.send(200, "text/html", html);
    } else {
      lastWifiNotice = msg;
      webServer.sendHeader("Location", "/");
      webServer.send(303);
    }
  });

  webServer.on("/clear-wifi", HTTP_POST, []() {
    clearWiFiCredentials();
    WiFi.disconnect(false, true);
    wifiConnecting = false;
    startSetupPortal("Saved Wi-Fi forgotten. Select a new network below.");
    String resp = "{\"ok\":true,\"message\":\"Saved Wi-Fi forgotten.\",\"status\":" + buildStatusJson() + "}";
    webServer.send(200, "application/json", resp);
  });

  webServer.on("/clear-api", HTTP_POST, []() {
    clearApiConfig();
    lastApiNotice = "";
    Serial.println("[API] Saved Gemini API key cleared.");
    String resp = "{\"ok\":true,\"message\":\"Saved Gemini API key cleared.\",\"status\":" + buildStatusJson() + "}";
    webServer.send(200, "application/json", resp);
  });

  // Captive portal catch-all in AP mode
  webServer.onNotFound([]() {
    if (apPortalActive) {
      webServer.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/");
      webServer.send(302, "text/plain", "");
    } else {
      webServer.send(404, "text/plain", "Not Found");
    }
  });

  webServer.begin();
}

void updateWiFiManager() {
  uint32_t now = millis();

  if (apPortalActive) {
    dnsServer.processNextRequest();
  }
  webServer.handleClient();

  if (pendingReboot && (now - pendingRebootMs >= 1200)) {
    Serial.println("[SYS] Rebooting ESP32-S3 to apply saved configuration...");
    Serial.flush();
    delay(50);
    ESP.restart();
  }

  // Trigger new connection right after HTTP response has flushed to browser
  if (pendingStaSwitch && (now - pendingSwitchMs >= 350)) {
    pendingStaSwitch = false;
    startStaConnection(savedSsid, savedPass);
  }

  bool staConnected = (WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0);

  if (wifiConnecting && !pendingStaSwitch) {
    if (staConnected) {
      wifiConnecting = false;
      lastWifiNotice = "";
      Serial.println("\n=============================================");
      Serial.printf("[WiFi] CONNECTED to \"%s\"!\n", WiFi.SSID().c_str());
      Serial.printf("[WiFi] IP Address: http://%s\n", WiFi.localIP().toString().c_str());
      Serial.println("=============================================\n");

      // Keep temporary Setup AP alive for 3s so the browser receives the LAN IP via /api/status
      if (apPortalActive) {
        apShutdownAtMs = now + 3000UL;
        Serial.println("[WiFi] Keeping Setup AP open for 3s so browser receives LAN IP...");
      }
      updateStatusLed(true);
      drawLiveDashboard();
    } else if (now - wifiConnectStartMs >= WIFI_CONNECT_TIMEOUT_MS) {
      wifiConnecting = false;
      lastWifiRetryMs = now;
      Serial.println("[WiFi] Connection timed out! Starting Setup Hotspot (192.168.4.1)...");
      startSetupPortal("Could not connect to router. Check password & confirm it is a 2.4 GHz network.");
    }
  } else if (!staConnected && savedSsid.length() > 0 && !apPortalActive && !pendingStaSwitch) {
    // Periodic background reconnect if router rebooted
    if (now - lastWifiRetryMs >= 15000UL) {
      lastWifiRetryMs = now;
      startStaConnection(savedSsid, savedPass);
    }
  }

  if (apPortalActive && apUserSaved && staConnected && !pendingStaSwitch && apShutdownAtMs == 0) {
    apShutdownAtMs = now + 2500UL;
    Serial.println("[WiFi] Config saved & Wi-Fi connected — exiting Config Mode in 2.5s...");
    drawConfigModeScreen();
  }

  if (apPortalActive && apShutdownAtMs != 0 && (int32_t)(now - apShutdownAtMs) >= 0) {
    apShutdownAtMs = 0;
    stopSetupPortal();
    drawLiveDashboard();
    updateStatusLed(true);
  }
}

void triggerWiFiSetupMode() {
  Serial.println("\n>>> Opening Wi-Fi & API Setup Mode (ESP32-S3-Setup @ http://192.168.4.1) <<<");
  playTone(783.99f, 90, 12000);
  playTone(1046.50f, 120, 12000);
  drawStatusMessage("CONFIG: WiFi & API", "Starting...", "Scanning Wi-Fi...");
  cachedScanHtml = "";
  startSetupPortal("Config mode active. Set Wi-Fi and Gemini API settings below.");
  drawConfigModeScreen();
  updateStatusLed(true);
}
