# Custom Wake Word Training List (`"Hi Kiko"` — `microWakeWord`)

Target: Production-grade, offline wake-word model trained on **your voice first (Round 1)**, then updated with **your child's voice (Round 2)** on **ESP32-S3 N16R8**.

---

## Step-by-Step Progress

- [x] **Step 1: Test `WakeNet9` ("Hi ESP") Baseline on ESP32**
  - Result: `me: 5/10` (confirmed custom voice-trained model is worth building).

- [ ] **Step 2: Record & Auto-Slice Round 1 Voice Samples (Your Voice)** *(Start here tomorrow!)*
  - Open **`http://<ESP32-IP>/record`** in your browser (captures clean `16 kHz`, 16-bit mono WAV directly from INMP441 into PSRAM).
  - Record **`my_wake.wav`**: say **`"Hi Kiko"`** ~40–60 times with ~1s pauses (mix `0.5 m` and `1.5–2 m`, normal + slightly softer/faster). Record `my_wake_2.wav` if you want ~100 clips total.
  - Record **`room_chatter.wav`**: 1–2 clips of normal Bangla/English talking, TV/YouTube, and fan noise (**without** saying `"Hi Kiko"`).
  - Copy the `.wav` files into `c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK\` and run:
    ```powershell
    python tools/wake_dataset/slice_and_prep.py --input my_wake.wav --out tools/wake_dataset/positive/parent --prefix parent
    python tools/wake_dataset/slice_and_prep.py --input room_chatter.wav --out tools/wake_dataset/negative --prefix neg --mode chunk --chunk-sec 2.0
    python tools/wake_dataset/slice_and_prep.py --verify tools/wake_dataset
    ```
  - Helper files: `tools/wake_dataset/slice_and_prep.py` and `tools/wake_dataset/README_RECORDING.md`.

- [ ] **Step 3: Set Up Reusable Google Drive Dataset Folder**
  - Keep saved permanently on Google Drive so you can add more voices anytime without re-recording:
    ```text
    wake_dataset/
      positive/
        parent/   (Round 1: your voice)
        child/    (Round 2: your child's voice)
        extra/    (Future: more voices/distances)
      negative/   (Room noise + Bangla/English chatter + any false triggers)
    ```

- [ ] **Step 4: Train `microWakeWord` Model in Free Google Colab**
  - Generate & run `tools/wake_dataset/train_microwakeword_colab.ipynb` (~15–30 min on free Colab GPU).
  - Verify recall >= 90% and low false-accepts per hour.
  - Export quantized `int8` C header: `custom_wake_model.h` (~50–100 KB).

- [ ] **Step 5: Integrate Model into ESP32-S3 Firmware**
  - Add `custom_wake_model.h` + `micro_wake_word.h` (TFLite Micro wrapper) into `1_BLINK`.
  - Compile (`esp_sr_16`, `16M`, `opi`, `Upload Speed: 921600`) and upload.

- [ ] **Step 6: Test Real-World Accuracy & False Wakes**
  - Test 10 wake attempts (`0.5 m` and `2 m`).
  - Leave running near 10 min of normal Bangla/English conversation/TV; tune threshold if needed.

- [ ] **Step 7: Add Your Child's Voice & Retrain (Round 2)**
  - Record & slice `child_wake.wav` into `tools/wake_dataset/positive/child/`.
  - Upload to Google Drive (plus any audio that caused a false trigger into `negative/`).
  - Re-run Colab (~5–10 min fine-tune or full retrain), replace `custom_wake_model.h`, and re-upload.
