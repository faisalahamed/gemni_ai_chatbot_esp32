#pragma once

#include "board_config.h"
#include "oled_ui.h"
#include "audio_io.h"

// ==================== HTML & WIFI HELPERS ================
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

void refreshWiFiScanList() {
  Serial.println("[WiFi] Scanning nearby 2.4 GHz networks...");
  int n = WiFi.scanNetworks(false, false);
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
  if (reasonMsg && strlen(reasonMsg) > 0) {
    lastWifiNotice = reasonMsg;
  }
  if (!apPortalActive) {
    WiFi.mode(WIFI_AP_STA);
    IPAddress apIP(192, 168, 4, 1);
    IPAddress netMsk(255, 255, 255, 0);
    WiFi.softAPConfig(apIP, apIP, netMsk);
    WiFi.softAP(SETUP_AP_SSID);
    delay(100);
    dnsServer.start(DNS_PORT, "*", apIP);
    apPortalActive = true;

    Serial.println("\n=============================================");
    Serial.printf("[WiFi] Setup Hotspot Started: %s\n", SETUP_AP_SSID);
    Serial.printf("[WiFi] Open in browser:       http://%s\n", WiFi.softAPIP().toString().c_str());
    Serial.println("=============================================\n");
  }
  if (cachedScanHtml.length() == 0) {
    refreshWiFiScanList();
  }
}

void stopSetupPortal() {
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
  bool connected = (WiFi.status() == WL_CONNECTED);
  String currentIp = connected ? WiFi.localIP().toString()
                               : (apPortalActive ? WiFi.softAPIP().toString() : String("0.0.0.0"));

  String page;
  page.reserve(4600);
  page += "<!DOCTYPE html><html lang='en'><head><meta charset='UTF-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>ESP32-S3 Wi-Fi Setup</title><style>";
  page += "body{font-family:system-ui,-apple-system,sans-serif;background:#0f172a;color:#f8fafc;margin:0;padding:16px;display:flex;justify-content:center}";
  page += ".card{width:100%;max-width:420px;background:#1e293b;border:1px solid #334155;border-radius:14px;padding:20px;box-shadow:0 10px 25px rgba(0,0,0,.35)}";
  page += "h1{font-size:1.25rem;margin:0 0 4px;color:#38bdf8}p.sub{margin:0 0 14px;font-size:.85rem;color:#94a3b8}";
  page += ".status{background:#0f172a;border-radius:10px;padding:12px;margin-bottom:14px;font-size:.88rem;line-height:1.5;border:1px solid #334155}";
  page += ".ok{color:#4ade80;font-weight:600}.warn{color:#fbbf24;font-weight:600}";
  page += ".notice{background:#3b2f1e;border:1px solid #d97706;color:#fde68a;padding:9px 11px;border-radius:8px;font-size:.83rem;margin-bottom:12px}";
  page += "label{display:block;font-size:.83rem;color:#cbd5e1;margin:10px 0 4px}";
  page += "input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:10px 12px;border-radius:8px;border:1px solid #475569;background:#0f172a;color:#fff;font-size:.95rem}";
  page += ".row{display:flex;align-items:center;gap:8px;margin-top:8px;font-size:.83rem;color:#94a3b8}";
  page += ".btn{width:100%;padding:11px;border:none;border-radius:8px;font-size:.95rem;font-weight:600;cursor:pointer;margin-top:12px}";
  page += ".btn-primary{background:#0284c7;color:#fff}.btn-primary:hover{background:#0369a1}";
  page += ".btn-sec{background:#334155;color:#e2e8f0;margin-top:8px}.btn-danger{background:#7f1d1d;color:#fecaca;margin-top:8px}";
  page += ".nets{max-height:190px;overflow-y:auto;margin:8px 0 6px;display:flex;flex-direction:column;gap:6px}";
  page += ".net{display:flex;justify-content:space-between;align-items:center;width:100%;text-align:left;padding:9px 11px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#f1f5f9;cursor:pointer;font-size:.88rem}";
  page += ".net:hover{border-color:#38bdf8}.rssi{color:#94a3b8;font-size:.78rem}.empty{font-size:.83rem;color:#94a3b8;padding:8px 0}";
  page += "</style></head><body><div class='card'>";
  page += "<h1>ESP32-S3 N16R8 Wi-Fi</h1><p class='sub'>2.4 GHz Wi-Fi Configuration &amp; Device Status</p>";

  if (lastWifiNotice.length() > 0) {
    page += "<div class='notice'>" + htmlEscape(lastWifiNotice) + "</div>";
  }

  page += "<div class='status'>";
  if (connected) {
    page += "Status: <span class='ok'>Connected</span><br>";
    page += "Network: <b>" + htmlEscape(WiFi.SSID()) + "</b> (" + String(WiFi.RSSI()) + " dBm)<br>";
    page += "LAN IP: <b>" + currentIp + "</b>";
  } else if (wifiConnecting) {
    page += "Status: <span class='warn'>Connecting to " + htmlEscape(savedSsid) + "...</span><br>";
    page += "Setup IP: <b>" + currentIp + "</b>";
  } else {
    page += "Status: <span class='warn'>Setup Hotspot Mode</span><br>";
    page += "Hotspot: <b>" + String(SETUP_AP_SSID) + "</b> | IP: <b>192.168.4.1</b>";
  }
  page += "</div>";

  page += "<div style='display:flex;justify-content:space-between;align-items:center'>";
  page += "<label style='margin:0'>Nearby 2.4 GHz Networks (tap to select)</label>";
  page += "<a href='/?scan=1' style='color:#38bdf8;font-size:.82rem;text-decoration:none'>&#x21bb; Rescan</a></div>";
  page += "<div class='nets'>" + cachedScanHtml + "</div>";

  page += "<form method='POST' action='/save'>";
  page += "<label for='ssid'>Wi-Fi Name (SSID)</label>";
  page += "<input id='ssid' name='ssid' type='text' required maxlength='32' placeholder='Enter 2.4 GHz Wi-Fi SSID' value=\"" + htmlEscape(savedSsid) + "\">";
  page += "<label for='pass'>Wi-Fi Password</label>";
  page += "<input id='pass' name='pass' type='password' maxlength='64' placeholder='Leave blank if open network'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var p=document.getElementById('pass');p.type=this.checked?'text':'password';\"> Show password</label>";
  page += "<button class='btn btn-primary' type='submit'>Save &amp; Connect</button></form>";

  if (savedSsid.length() > 0) {
    page += "<form method='POST' action='/clear' onsubmit=\"return confirm('Forget saved Wi-Fi credentials?');\">";
    page += "<button class='btn btn-danger' type='submit'>Forget Saved Wi-Fi</button></form>";
  }

  page += "<script>function pickNet(el){document.getElementById('ssid').value=el.dataset.ssid;document.getElementById('pass').focus();}</script>";
  page += "</div></body></html>";
  return page;
}

void setupWebServerRoutes() {
  webServer.on("/", HTTP_GET, []() {
    if (webServer.hasArg("scan") || cachedScanHtml.length() == 0) {
      refreshWiFiScanList();
    }
    webServer.send(200, "text/html", buildPortalHtml());
  });

  webServer.on("/save", HTTP_POST, []() {
    String ssid = webServer.arg("ssid");
    String pass = webServer.arg("pass");
    ssid.trim();

    if (ssid.length() == 0) {
      lastWifiNotice = "SSID cannot be empty.";
      webServer.sendHeader("Location", "/");
      webServer.send(303);
      return;
    }

    saveWiFiCredentials(ssid, pass);
    lastWifiNotice = "";

    String resp = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
    resp += "<meta http-equiv='refresh' content='10;url=/'>";
    resp += "<style>body{font-family:system-ui,sans-serif;background:#0f172a;color:#f8fafc;padding:24px;text-align:center}";
    resp += ".box{max-width:400px;margin:30px auto;background:#1e293b;padding:20px;border-radius:12px;border:1px solid #334155}</style></head>";
    resp += "<body><div class='box'><h2 style='color:#38bdf8;margin-top:0'>Connecting to Wi-Fi...</h2>";
    resp += "<p>Saved SSID: <b>" + htmlEscape(ssid) + "</b></p>";
    resp += "<p style='color:#94a3b8;font-size:.9rem'>Check the <b>ESP32-S3 OLED screen</b> (top line) for the new Wi-Fi IP address once connected!</p>";
    resp += "</div></body></html>";
    webServer.send(200, "text/html", resp);

    pendingStaSwitch = true;
    pendingSwitchMs = millis();
  });

  webServer.on("/clear", HTTP_POST, []() {
    clearWiFiCredentials();
    WiFi.disconnect(false, true);
    wifiConnecting = false;
    startSetupPortal("Saved Wi-Fi forgotten. Select a new network below.");
    webServer.sendHeader("Location", "/");
    webServer.send(303);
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

  // Trigger new connection right after HTTP response has flushed to browser
  if (pendingStaSwitch && (now - pendingSwitchMs >= 350)) {
    pendingStaSwitch = false;
    startStaConnection(savedSsid, savedPass);
  }

  wl_status_t st = WiFi.status();

  if (wifiConnecting) {
    if (st == WL_CONNECTED) {
      wifiConnecting = false;
      lastWifiNotice = "";
      Serial.println("\n=============================================");
      Serial.printf("[WiFi] CONNECTED to \"%s\"!\n", WiFi.SSID().c_str());
      Serial.printf("[WiFi] IP Address: http://%s\n", WiFi.localIP().toString().c_str());
      Serial.println("=============================================\n");

      // Close temporary setup hotspot once router connection succeeds
      if (apPortalActive) {
        stopSetupPortal();
      }
    } else if (now - wifiConnectStartMs >= WIFI_CONNECT_TIMEOUT_MS) {
      wifiConnecting = false;
      lastWifiRetryMs = now;
      Serial.println("[WiFi] Connection timed out! Starting Setup Hotspot (192.168.4.1)...");
      startSetupPortal("Could not connect to router. Check password & confirm it is a 2.4 GHz network.");
    }
  } else if (st != WL_CONNECTED && savedSsid.length() > 0 && !apPortalActive) {
    // Periodic background reconnect if router rebooted
    if (now - lastWifiRetryMs >= 15000UL) {
      lastWifiRetryMs = now;
      startStaConnection(savedSsid, savedPass);
    }
  }
}

void triggerWiFiSetupMode() {
  Serial.println("\n>>> Opening Wi-Fi Setup Hotspot (ESP32-S3-Setup @ http://192.168.4.1) <<<");
  playTone(783.99f, 90, 12000);
  playTone(1046.50f, 120, 12000);
  drawStatusMessage("WIFI SETUP PORTAL", "192.168.4.1", "Join: ESP32-S3-Setup");
  refreshWiFiScanList();
  startSetupPortal("Setup Portal opened manually. Select a 2.4 GHz Wi-Fi network.");
}
