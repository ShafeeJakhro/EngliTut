# EngliTut — AI-Based Language Assistant for Visually Impaired

EngliTut is a wearable, voice-controlled English learning assistant built as a Final Year Project (FYP) at SZABIST University. It lets visually impaired users practice spoken English entirely through voice — no screen, no touch interface — and get instant, spoken feedback on grammar, pronunciation, and fluency.

Traditional language-learning apps rely heavily on visual interfaces, which shuts out blind and low-vision learners from independent practice. EngliTut solves this with a push-to-talk wearable device connected to an AI backend that transcribes speech, corrects it, explains mistakes, and speaks the feedback back — all hands-free and audio-only.

## How it works

```
[ESP32 wearable]  --WiFi-->  [Flask server on PC]  -->  [Groq Whisper: speech-to-text]
      ^                              |                            |
      |                              v                            v
   Speaker <---- PCM audio <---- [LLaMA-3.3-70B: grammar correction /   [Text-to-Speech]
                                  mistake analysis]  <---------------------/
```

1. User presses a button on the wearable → red LED on → records ~10s of audio via an analog mic.
2. Audio is sent over WiFi to a Flask server running on a PC.
3. The server band-pass filters and denoises the audio, then sends it to **Groq's Whisper (whisper-large-v3)** for transcription.
4. The transcript goes to **LLaMA-3.3-70B (via Groq)** for either:
   - **Practice Mode** — returns a corrected version of what the user said.
   - **Learning Mode** — explains each mistake, then asks the user to repeat it.
5. The response is converted to speech (pyttsx3 / gTTS) and streamed back to the ESP32, which plays it through a small speaker.
6. LEDs on the device indicate state: recording, processing, and playing.

## Hardware

| Component | Role | ESP32 Pin |
|---|---|---|
| HW-484 v0.2 (analog mic) | Captures speech | GPIO 34 (ADC1) |
| PAM8403 amplifier | Drives output speaker | GPIO 25 (DAC) |
| Push button | Trigger recording | GPIO 15 |
| Red / Yellow / Green LEDs | Recording / Processing / Playing indicators | GPIO 2 / 4 / 5 |

Full wiring notes are in [`esp32_englitut/WIRING_GUIDE.txt`](esp32_englitut/WIRING_GUIDE.txt).

## Software stack

- **Firmware**: Arduino/C++ on ESP32 ([`esp32_englitut/englitut_esp32/englitut_esp32.ino`](esp32_englitut/englitut_esp32/englitut_esp32.ino))
- **Backend**: Python + Flask ([`app.py`](app.py), [`esp32_server.py`](esp32_server.py))
- **Speech-to-text**: Groq-hosted Whisper (`whisper-large-v3`)
- **Language correction / feedback**: LLaMA-3.3-70B via Groq API
- **Text-to-speech**: pyttsx3 (offline) with gTTS fallback
- **Audio preprocessing**: `scipy` (Butterworth bandpass filter), `noisereduce`, `sounddevice`

## Project structure

```
├── app.py                    # Flask app (web/GUI-facing backend)
├── esp32_server.py           # Server that talks to the ESP32 wearable
├── esp32_server_debug.py     # Debug variant of the ESP32 server
├── main.py                   # CLI entry point (practice/learning modes)
├── audio_utils.py            # Recording, filtering, noise reduction
├── whisper_transcribe.py     # Groq Whisper transcription
├── llm_client.py             # LLaMA correction, feedback, TTS
├── recorder.py                # Mic recording helper
├── config.py                  # Audio/filter configuration
├── gui.html / index.html      # Front-end pages
├── esp32_englitut/
│   ├── englitut_esp32/englitut_esp32.ino   # ESP32 firmware
│   └── WIRING_GUIDE.txt                    # Hardware wiring reference
└── requirements.txt
```

## Setup

1. **Clone and install dependencies**
   ```bash
   git clone <this-repo-url>
   cd EngliTut
   pip install -r requirements.txt
   ```

2. **Configure environment variables** — copy `.env.example` to `.env` and add your own [Groq API key](https://console.groq.com):
   ```bash
   cp .env.example .env
   ```

3. **Flash the ESP32** — open `esp32_englitut/englitut_esp32/englitut_esp32.ino` in the Arduino IDE, update `WIFI_SSID`, `WIFI_PASS`, and `SERVER_IP` with your own network details, then upload to the board. Wire it up per `WIRING_GUIDE.txt`.

4. **Run the server**
   ```bash
   python esp32_server.py
   ```
   The console will print the PC's local IP — paste that into `SERVER_IP` in the firmware.

5. **Or run locally without hardware** (CLI mode):
   ```bash
   python main.py
   ```

## Project team

Developed as a Final Year Project at SZABIST University, Larkana Campus, under the supervision of Ms. Sana Ahsan.

- Shafiq ur Rehman
- Areesha Asif Ali Abbasi
- Shoaib Ahmed

## Keywords

Visually Impaired, Automatic Speech Recognition, Natural Language Processing, Text-to-Speech, Grammar Correction, Wearable Device, Inclusive Education
