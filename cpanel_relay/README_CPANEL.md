# cPanel Python Voice Relay (`V2`) — Deployment & Testing Guide

This lightweight Flask relay forwards ESP32-S3 audio to **Groq Whisper (`whisper-large-v3-turbo`)**, sends the short transcript to **Gemini Text (`generateContent`)**, and returns an **Edge TTS MP3** (`en-US-AriaNeural` for English, `bn-BD-NabanitaNeural` for Bengali) with `X-Reply-B64` / `X-Transcript-B64` headers.

No local AI models or `ffmpeg` are required on your cPanel server.

---

## 1. Deploy in cPanel (**Setup Python App**)

1. Log into **cPanel → Software → Setup Python App**.
2. Click **Create Application**:
   - **Python version:** `3.10`, `3.11`, or `3.12` (recommended `3.11+`)
   - **Application root:** e.g. `voice-relay` (creates `/home/<user>/voice-relay`)
   - **Application URL:** e.g. `yourdomain.com` or `yourdomain.com/voice-relay` *(if you set a sub-path like `/voice`, your endpoint becomes `https://yourdomain.com/voice/voice-relay`; if root domain/subdomain like `voice.yourdomain.com`, your endpoint is `https://voice.yourdomain.com/voice-relay`)*
   - **Application startup file:** `passenger_wsgi.py`
   - **Application Entry point:** `application`
3. Upload all files from `cpanel_relay/` into your **Application root** folder via **cPanel File Manager** (or FTP/SFTP).
4. Copy `.env.example` to `.env` inside the Application root and fill in:
   - `RELAY_TOKEN=<your-long-random-secret>`
   - *(Optional fallback keys if you also want them on server:)* `GEMINI_API_KEY=...`, `GROQ_API_KEY=...`
5. Back in **Setup Python App**:
   - Under **Configuration files**, type `requirements.txt` → **Add** → click **Run Pip Install**.
   - Click **Restart** on your Python application.

---

## 2. Verify from Your Browser & Windows PowerShell

### A. Health Check (Browser or PowerShell)
Open `https://<your-relay-base>/health` in your browser. Expected JSON:
```json
{"ok":true,"service":"esp32-voice-relay","version":"2.0",...}
```

### B. Edge TTS MP3 Check (PowerShell)
```powershell
curl.exe -s -H "X-Relay-Token: YOUR_RELAY_TOKEN" "https://<your-relay-base>/tts-test?text=Hello+Jarvis+is+ready" -o test_en.mp3
# Play test_en.mp3 on Windows, or test Bangla:
curl.exe -s -H "X-Relay-Token: YOUR_RELAY_TOKEN" "https://<your-relay-base>/tts-test?lang=bn&text=আমি+ভালো+আছি" -o test_bn.mp3
```

### C. Full Voice Relay Check (`POST /voice-relay` with a `.wav` file)
```powershell
curl.exe -i -X POST "https://<your-relay-base>/voice-relay" `
  -H "Content-Type: audio/wav" `
  -H "X-Relay-Token: YOUR_RELAY_TOKEN" `
  -H "X-Gemini-Key: YOUR_GEMINI_KEY" `
  -H "X-Groq-Key: YOUR_GROQ_KEY" `
  --data-binary "@sample.wav" `
  --output reply.mp3
```
Check that the response returns `HTTP/1.1 200 OK`, `X-Transcript-B64`, `X-Reply-B64`, `X-Relay-Timing`, and a playable `reply.mp3`.
