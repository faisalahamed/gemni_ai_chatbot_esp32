import os
import subprocess
import sys

APP_DIR = os.path.dirname(os.path.abspath(__file__))
REQ_PATH = os.path.join(APP_DIR, "requirements.txt")

cmd = [sys.executable, "-m", "pip", "install", "--no-cache-dir"]
if os.path.isfile(REQ_PATH):
    cmd += ["-r", REQ_PATH]
else:
    cmd += ["flask>=3.0.0", "requests>=2.31.0", "edge-tts>=6.1.12", "python-dotenv>=1.0.1"]

print("Running:", " ".join(cmd))
subprocess.check_call(cmd)
print("Dependencies installed successfully!")
