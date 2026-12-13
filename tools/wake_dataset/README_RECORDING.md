# Recording Guide — Custom Wake Word (Round 1: Your Voice)

## What to Record
1. **Positive (`my_wake.wav`)** — ~60–100 repetitions of your wake phrase in **1 long recording** (pause ~1 second between each repetition):
   - 25× normal tone, close (`0.5 m`)
   - 25× normal tone, far (`1.5–2.5 m`)
   - 20× slightly softer / faster / slower
   - 10–30× with light room noise (fan on or quiet TV in the background)
2. **Negative (`room_chatter.wav`)** — **3–5 minutes** of normal Bangla & English conversation, TV/YouTube audio, fan noise, and words that sound *similar* to your wake phrase (without saying the exact wake phrase).

> **Tip:** Phone voice recorder works great for Round 1. If it saves `.m4a` or `.mp3`, either install `ffmpeg` or export as `16 kHz` mono WAV.

## Auto-Slice & Verify Commands
Run from `c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK`:

```powershell
# 1. Slice your wake-phrase recording
python tools/wake_dataset/slice_and_prep.py --input my_wake.wav --out tools/wake_dataset/positive/parent --prefix parent

# 2. Slice your negative background/chatter recording into 2s chunks
python tools/wake_dataset/slice_and_prep.py --input room_chatter.wav --out tools/wake_dataset/negative --prefix neg --mode chunk --chunk-sec 2.0

# 3. Verify all clips are clean 16 kHz mono 16-bit PCM WAV
python tools/wake_dataset/slice_and_prep.py --verify tools/wake_dataset
```

## Adding Your Child's Voice Later (Round 2)
```powershell
python tools/wake_dataset/slice_and_prep.py --input child_wake.wav --out tools/wake_dataset/positive/child --prefix child
python tools/wake_dataset/slice_and_prep.py --verify tools/wake_dataset
```
Then upload the new `positive/child/` folder to Google Drive and re-run the Colab notebook.
