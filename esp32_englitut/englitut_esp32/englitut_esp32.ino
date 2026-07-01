/*
 * EngliTut — ESP32 Firmware
 * ==========================
 * Hardware:
 *   Mic       : HW-484 v0.2 (analog)  → GPIO 34
 *   Amplifier : PAM8403 (analog)      ← GPIO 25 (DAC output)
 *   LED Red   : GPIO 2  → 220Ω → GND  (Recording)
 *   LED Yellow: GPIO 4  → 220Ω → GND  (Processing)
 *   LED Green : GPIO 5  → 220Ω → GND  (Playing)
 *   Button    : GPIO 15 → GND          (Push to speak)
 *
 * Flow:
 *   Boot → connect WiFi → wait for button press → loop:
 *     1. Button pressed → RED LED on  → Record 10 sec from mic (GPIO 34)
 *     2. RED LED off    → YELLOW LED on → POST WAV to esp32_server.py on PC
 *     3. YELLOW LED off → GREEN LED on → Play PCM response through DAC (GPIO 25)
 *     4. GREEN LED off  → Wait for button press again (or say "exit" to stop)
 *
 * esp32_server.py must be running on your PC first.
 * Update WIFI_SSID, WIFI_PASS, and SERVER_IP below.
 */

#include <WiFi.h>

// ============================================================
// CONFIG — update these before uploading
// ============================================================

const char* WIFI_SSID   = "YOUR_WIFI_SSID";     // your WiFi name
const char* WIFI_PASS   = "YOUR_WIFI_PASSWORD";  // your WiFi password

// Run esp32_server.py on your PC — it prints the IP at startup
// Paste that IP here
const char* SERVER_IP   = "192.168.191.198";
const int   SERVER_PORT = 5000;
const char* SERVER_PATH = "/api/esp32/process";

// "practice" → corrects your speech
// "learning"  → explains your mistakes
const char* MODE = "practice";

// ============================================================
// PIN DEFINITIONS
// ============================================================

#define MIC_PIN        34    // HW-484 v0.2 analog output → GPIO 34 (input only)
#define SPEAKER_PIN    25    // DAC output → PAM8403 IN → speaker

#define LED_RED        2     // Recording indicator
#define LED_YELLOW     4     // Processing indicator
#define LED_GREEN      5     // Playing indicator

#define BUTTON_PIN     15    // Push button → GND (internal pull-up enabled)

// ============================================================
// AUDIO SETTINGS
// ============================================================

#define SAMPLE_RATE      8000                           // 8 kHz — good for speech
#define RECORD_SECONDS   5                             // 5 seconds input time
#define SAMPLE_COUNT     (SAMPLE_RATE * RECORD_SECONDS) // 80000 samples
#define SAMPLE_DELAY_US  125                            // 1/8000s = 125 µs per sample

// 8-bit samples → 80000 bytes ≈ 78 KB — fits in ESP32 PSRAM/heap
// Note: if you get memory issues, reduce RECORD_SECONDS to 7 or 5
uint8_t audioBuffer[SAMPLE_COUNT];

// ============================================================
// SESSION STATE
// Tracks whether user said "exit" in the last response
// The server sends back a flag in the X-Exit-Requested header
// ============================================================

bool sessionActive = true;  // becomes false when server detects "exit"

// ============================================================
// LED HELPERS
// ============================================================

void ledsOff() {
  digitalWrite(LED_RED,    LOW);
  digitalWrite(LED_YELLOW, LOW);
  digitalWrite(LED_GREEN,  LOW);
}

void ledRecording()  { ledsOff(); digitalWrite(LED_RED,    HIGH); }
void ledProcessing() { ledsOff(); digitalWrite(LED_YELLOW, HIGH); }
void ledPlaying()    { ledsOff(); digitalWrite(LED_GREEN,  HIGH); }

// Blink all 3 LEDs — used on boot to confirm wiring is correct
void ledStartupBlink() {
  for (int i = 0; i < 3; i++) {
    digitalWrite(LED_RED,    HIGH);
    digitalWrite(LED_YELLOW, HIGH);
    digitalWrite(LED_GREEN,  HIGH);
    delay(200);
    ledsOff();
    delay(200);
  }
}

// Blink red LED — used on error (WiFi fail, server fail)
void ledErrorBlink(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_RED, HIGH);
    delay(150);
    digitalWrite(LED_RED, LOW);
    delay(150);
  }
}

// ============================================================
// SILENCE DETECTION
// Skips sending if the user didn't say anything
// ============================================================

#define SILENCE_THRESHOLD  5     // max deviation from mid (128) = silent sample
#define SILENCE_RATIO      0.92  // if >92% of samples are silent → skip

bool isSilent() {
  int silentCount = 0;
  for (int i = 0; i < SAMPLE_COUNT; i++) {
    int deviation = abs((int)audioBuffer[i] - 128);
    if (deviation < SILENCE_THRESHOLD) silentCount++;
  }
  float ratio = (float)silentCount / SAMPLE_COUNT;
  Serial.printf("[SIL] Silence ratio: %.2f\n", ratio);
  return ratio > SILENCE_RATIO;
}

// ============================================================
// RECORD AUDIO — HW-484 analog mic on GPIO 34
// ============================================================

void recordMic() {
  Serial.println("[REC] Recording 10 seconds... speak now!");
  ledRecording();

  for (int i = 0; i < SAMPLE_COUNT; i++) {
    // HW-484 analog output → 12-bit ADC (0–4095)
    // Mid-rail ~1.65V ≈ raw 2048
    // Shift right 4 → 8-bit (0–255), centered around 128
    int raw = analogRead(MIC_PIN);         // 0 – 4095
    audioBuffer[i] = (uint8_t)(raw >> 4); // 0 – 255
    delayMicroseconds(SAMPLE_DELAY_US);
  }

  ledsOff();
  Serial.println("[REC] Done.");
}

// ============================================================
// BUILD WAV HEADER (44 bytes)
// Format: 8-bit unsigned PCM, mono, 8000 Hz
// ============================================================

void buildWavHeader(uint8_t* h, int numSamples, int sampleRate) {
  int dataBytes = numSamples;      // 1 byte per sample (8-bit)
  int fileSize  = 36 + dataBytes;  // total RIFF chunk size

  // RIFF chunk
  h[0]='R'; h[1]='I'; h[2]='F'; h[3]='F';
  h[4]= fileSize        & 0xFF;
  h[5]=(fileSize >>  8) & 0xFF;
  h[6]=(fileSize >> 16) & 0xFF;
  h[7]=(fileSize >> 24) & 0xFF;

  // WAVE identifier
  h[8]='W'; h[9]='A'; h[10]='V'; h[11]='E';

  // fmt sub-chunk
  h[12]='f'; h[13]='m'; h[14]='t'; h[15]=' ';
  h[16]=16; h[17]=0; h[18]=0; h[19]=0;  // sub-chunk size = 16
  h[20]=1;  h[21]=0;                     // audio format = PCM
  h[22]=1;  h[23]=0;                     // channels = 1 (mono)
  // sample rate (4 bytes LE)
  h[24]= sampleRate        & 0xFF;
  h[25]=(sampleRate >>  8) & 0xFF;
  h[26]=(sampleRate >> 16) & 0xFF;
  h[27]=(sampleRate >> 24) & 0xFF;
  // byte rate = sampleRate × channels × bitsPerSample/8 = sampleRate × 1
  h[28]= sampleRate        & 0xFF;
  h[29]=(sampleRate >>  8) & 0xFF;
  h[30]=(sampleRate >> 16) & 0xFF;
  h[31]=(sampleRate >> 24) & 0xFF;
  h[32]=1; h[33]=0;   // block align = 1 byte
  h[34]=8; h[35]=0;   // bits per sample = 8

  // data sub-chunk
  h[36]='d'; h[37]='a'; h[38]='t'; h[39]='a';
  h[40]= dataBytes        & 0xFF;
  h[41]=(dataBytes >>  8) & 0xFF;
  h[42]=(dataBytes >> 16) & 0xFF;
  h[43]=(dataBytes >> 24) & 0xFF;
}

// ============================================================
// SEND WAV TO PC → RECEIVE PCM → PLAY THROUGH DAC
// Returns true if server sent back X-Session-End: true (exit keyword detected)
// ============================================================

bool sendAndPlay() {
  // ── WiFi check / reconnect ─────────────────────────────────
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[NET] WiFi lost — reconnecting...");
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    int tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries < 20) {
      delay(500); Serial.print("."); tries++;
    }
    Serial.println();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("[NET] Reconnect failed. Skipping.");
      ledErrorBlink(4);
      return false;
    }
  }

  // ── Connect to PC server ───────────────────────────────────
  ledProcessing();

  WiFiClient client;
  Serial.printf("[NET] Connecting to %s:%d\n", SERVER_IP, SERVER_PORT);

  if (!client.connect(SERVER_IP, SERVER_PORT)) {
    Serial.println("[NET] Cannot connect to PC server!");
    Serial.println("      Make sure esp32_server.py is running.");
    ledsOff();
    ledErrorBlink(4);
    return false;
  }

  // ── Build and send WAV ─────────────────────────────────────
  uint8_t wavHeader[44];
  buildWavHeader(wavHeader, SAMPLE_COUNT, SAMPLE_RATE);
  int totalBytes = 44 + SAMPLE_COUNT;

  client.printf("POST %s HTTP/1.1\r\n", SERVER_PATH);
  client.printf("Host: %s:%d\r\n", SERVER_IP, SERVER_PORT);
  client.printf("Content-Type: audio/wav\r\n");
  client.printf("X-Mode: %s\r\n", MODE);
  client.printf("Content-Length: %d\r\n", totalBytes);
  client.printf("Connection: close\r\n");
  client.printf("\r\n");

  client.write(wavHeader, 44);

  // Send audio in 512-byte chunks (avoids stack overflow)
  for (int i = 0; i < SAMPLE_COUNT; i += 512) {
    int end = min(i + 512, SAMPLE_COUNT);
    client.write(audioBuffer + i, end - i);
  }

  Serial.println("[NET] Audio sent. Waiting for response...");

  // ── Wait for server response (30s timeout) ─────────────────
  unsigned long timeout = millis() + 30000;
  while (client.available() == 0) {
    if (millis() > timeout) {
      Serial.println("[NET] Timeout — server did not respond.");
      client.stop();
      ledsOff();
      ledErrorBlink(3);
      return false;
    }
    delay(10);
  }

  // ── Parse HTTP response headers ────────────────────────────
  int  responseCode   = 0;
  int  contentLength  = 0;
  bool headersDone    = false;
  bool exitRequested  = false;   // set if server detected "exit" keyword

  while (client.connected() && !headersDone) {
    String line = client.readStringUntil('\n');
    line.trim();

    if (line.startsWith("HTTP/") && responseCode == 0) {
      responseCode = line.substring(9, 12).toInt();
      Serial.printf("[NET] Server response: %d\n", responseCode);
    }
    if (line.startsWith("Content-Length:")) {
      contentLength = line.substring(15).toInt();
      Serial.printf("[NET] Audio response: %d bytes\n", contentLength);
    }
    // Server sets this header when it detects the word "exit" in transcript
    if (line.startsWith("X-Session-End: true")) {
      exitRequested = true;
      Serial.println("[NET] Server signalled session end (exit keyword detected).");
    }
    if (line.length() == 0) {
      headersDone = true;
    }
  }

  if (responseCode != 200 || contentLength == 0) {
    Serial.println("[NET] Bad response from server. Skipping playback.");
    client.stop();
    ledsOff();
    ledErrorBlink(3);
    return exitRequested;
  }

  // ── Play PCM bytes through DAC → PAM8403 → speaker ────────
  // Streaming byte-by-byte: no second buffer needed
  ledsOff();
  ledPlaying();
  Serial.println("[DAC] Playing response...");

  int bytesRemaining = contentLength;
  while (bytesRemaining > 0 && (client.available() > 0 || client.connected())) {
    if (client.available() > 0) {
      uint8_t b = client.read();
      dacWrite(SPEAKER_PIN, b);            // 8-bit value → DAC → PAM8403
      delayMicroseconds(SAMPLE_DELAY_US); // keep 8kHz playback rate
      bytesRemaining--;
    }
  }

  // Silence DAC (mid-rail = 128 ≈ 1.65V = silent for AC-coupled amp)
  dacWrite(SPEAKER_PIN, 128);

  client.stop();
  ledsOff();
  Serial.println("[DAC] Playback done.");

  return exitRequested;
}

// ============================================================
// WAIT FOR BUTTON PRESS
// Blocks until button is pressed (GPIO 15 pulled LOW)
// All LEDs off while waiting — shows device is idle/ready
// ============================================================

void waitForButton() {
  Serial.println("[BTN] Waiting for button press...");
  ledsOff();

  // Debounce: wait until button is actually released first
  // (in case it was still held from previous press)
  while (digitalRead(BUTTON_PIN) == LOW) {
    delay(10);
  }

  // Now wait for a fresh press
  while (digitalRead(BUTTON_PIN) == HIGH) {
    delay(20);
  }

  // Small debounce delay
  delay(50);
  Serial.println("[BTN] Button pressed!");
}

// ============================================================
// SETUP
// ============================================================

void setup() {
  Serial.begin(115200);
  delay(500);

  // ── Pin modes ───────────────────────────────────────────────
  pinMode(LED_RED,    OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_GREEN,  OUTPUT);
  ledsOff();

  // Button: internal pull-up — button connects GPIO 15 to GND
  // When not pressed → HIGH; when pressed → LOW
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  // ADC setup for HW-484
  // GPIO 34 is input-only — no pinMode needed for ADC
  analogReadResolution(12);                          // 12-bit: 0–4095
  analogSetPinAttenuation(MIC_PIN, ADC_11db);       // handle 0–3.3V full swing

  // DAC pin (GPIO 25) controlled by dacWrite() — no pinMode needed

  // ── Startup blink to confirm LEDs are wired correctly ──────
  ledStartupBlink();

  // ── Print boot info ─────────────────────────────────────────
  Serial.println("\n========================================");
  Serial.println("          EngliTut ESP32");
  Serial.println("========================================");
  Serial.printf("  Mic       : GPIO %d  (HW-484 analog)\n",  MIC_PIN);
  Serial.printf("  Speaker   : GPIO %d  (DAC → PAM8403)\n",  SPEAKER_PIN);
  Serial.printf("  LED Red   : GPIO %d  (Recording)\n",      LED_RED);
  Serial.printf("  LED Yellow: GPIO %d  (Processing)\n",     LED_YELLOW);
  Serial.printf("  LED Green : GPIO %d  (Playing)\n",        LED_GREEN);
  Serial.printf("  Button    : GPIO %d  (Push to speak)\n",  BUTTON_PIN);
  Serial.printf("  Mode      : %s\n",                        MODE);
  Serial.printf("  Server    : %s:%d\n",                     SERVER_IP, SERVER_PORT);
  Serial.println("========================================\n");

  // ── Connect to WiFi ─────────────────────────────────────────
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to WiFi");

  // Blink yellow while connecting
  while (WiFi.status() != WL_CONNECTED) {
    digitalWrite(LED_YELLOW, HIGH);
    delay(300);
    digitalWrite(LED_YELLOW, LOW);
    delay(300);
    Serial.print(".");
  }

  ledsOff();
  Serial.println("\nConnected!");
  Serial.printf("ESP32 IP : %s\n\n", WiFi.localIP().toString().c_str());

  // Green flash = ready
  digitalWrite(LED_GREEN, HIGH);
  delay(800);
  digitalWrite(LED_GREEN, LOW);

  Serial.println("Ready. Press the button to speak.");
}

// ============================================================
// LOOP
// ============================================================

void loop() {
  if (!sessionActive) {
    // Session ended (exit keyword was spoken)
    // All LEDs off, do nothing until reset
    ledsOff();
    Serial.println("[END] Session ended. Press RESET to start again.");
    delay(5000);
    return;
  }

  Serial.println("\n----------------------------------------");
  Serial.println("[IDLE] Press button to speak.");

  // ── Step 1: Wait for button press ──────────────────────────
  waitForButton();

  // ── Step 2: Record 10 seconds ──────────────────────────────
  recordMic();   // RED LED on inside this function

  // ── Step 3: Silence check ───────────────────────────────────
  if (isSilent()) {
    Serial.println("[SIL] No speech detected. Skipping.");
    // Fast blink red to signal nothing was heard
    for (int i = 0; i < 4; i++) {
      digitalWrite(LED_RED, HIGH); delay(100);
      digitalWrite(LED_RED, LOW);  delay(100);
    }
    return;
  }

  // ── Step 4: Send to server, play response ──────────────────
  // sendAndPlay() returns true if server detected "exit" keyword
  bool exitDetected = sendAndPlay();  // YELLOW → GREEN LEDs managed inside

  // ── Step 5: Check for exit ──────────────────────────────────
  if (exitDetected) {
    Serial.println("[END] Exit keyword detected. Ending session.");
    sessionActive = false;
    // All three LEDs on briefly to signal goodbye
    digitalWrite(LED_RED,    HIGH);
    digitalWrite(LED_YELLOW, HIGH);
    digitalWrite(LED_GREEN,  HIGH);
    delay(2000);
    ledsOff();
    return;
  }

  // ── Step 6: Pause then prompt for next input ────────────────
  // Green blink = ready for next sentence
  Serial.println("[READY] Speak again or say 'exit' to stop.");
  for (int i = 0; i < 2; i++) {
    digitalWrite(LED_GREEN, HIGH); delay(200);
    digitalWrite(LED_GREEN, LOW);  delay(200);
  }

  delay(500);
}
