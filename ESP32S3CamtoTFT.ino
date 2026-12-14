#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include "esp_camera.h"
#include "mbedtls/base64.h"
#include <Arduino_GFX_Library.h>
#include "RichTextEngine.h"
#include <vector>

// ================= USER CONFIG =================
const char* WIFI_SSID     = "zero";
const char* WIFI_PASSWORD = "123456789";

// ================= OTA CONFIG =================
const char* OTA_HOSTNAME  = "esp32-aicam"; // Appears as esp32-aicam.local in Arduino IDE Network Ports
const char* OTA_PASSWORD  = "";            // Optional: set a password if desired

// ================= CAMERA ORIENTATION & QUALITY CONFIG =================
// Fixes mirrored camera sensor output (applies to BOTH live preview and SXGA JPEG sent to AI)
#define CAM_HMIRROR       1               // 1 = un-mirror horizontally, 0 = default sensor
#define CAM_VFLIP         0               // 1 = flip vertically if upside-down, 0 = normal
// Portrait rotation inside the 320x172 landscape display (full uncropped 3:4 scale-fit)
#define CAM_ROTATE_CW     1               // 1 = 90 deg clockwise, 0 = 90 deg counter-clockwise
// High-res JPEG sent to AI (SXGA = 1280x1024; quality: 10 = crisp, lower number = higher quality)
#define AI_CAPTURE_SIZE   FRAMESIZE_SXGA
#define AI_CAPTURE_QUAL   10

// ================= AI PROVIDER CONFIG =================
// --- ACTIVE PROVIDER: Zhipu BigModel (open.bigmodel.cn) ---
const char* AI_HOST          = "open.bigmodel.cn";
const char* AI_PATH          = "/api/paas/v4/chat/completions";
const char* AI_API_KEY       = "API-KEY";
const char* AI_MODEL         = "glm-4v-flash";
const char* AI_EXTRA_HEADERS = "";

// --- PREVIOUS PROVIDER: OpenRouter (comment out BigModel above and uncomment this block to swap) ---
// const char* AI_HOST          = "openrouter.ai";
// const char* AI_PATH          = "/api/v1/chat/completions";
// const char* AI_API_KEY       = "APIkey";
// // "openrouter/free" automatically routes to a free vision model.
// // You can also force one, e.g. "google/gemma-4-26b-a4b-it:free"
// const char* AI_MODEL         = "openrouter/free";
// const char* AI_EXTRA_HEADERS = "HTTP-Referer: https://esp32-aicam.local\r\nX-Title: ESP32-S3 AI Cam\r\n";

const char* AI_PROMPT = "The image may be rotated 90 degrees. Read any text or math in this image and answer it or solve it if it is a question or explain it concisely in the same language as the image. You may use Markdown and LaTeX math ($...$).";

// ================= BUTTON PINS ===============
#define BTN_1 3   // Camera Mode / Back / Standby
#define BTN_2 2   // Take Picture / Continuous Scroll Up
#define BTN_3 1   // Send to AI / Continuous Scroll Down

// ================= DISPLAY PINS =================
#define TFT_SCK   21
#define TFT_MOSI  47
#define TFT_RST   42
#define TFT_DC    41
#define TFT_CS    14
#define TFT_BLK   48

// ================= CAMERA PINS (ESP32-S3-CAM N16R8) =================
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM   4
#define SIOC_GPIO_NUM   5
#define Y9_GPIO_NUM    16
#define Y8_GPIO_NUM    17
#define Y7_GPIO_NUM    18
#define Y6_GPIO_NUM    12
#define Y5_GPIO_NUM    10
#define Y4_GPIO_NUM     8
#define Y3_GPIO_NUM     9
#define Y2_GPIO_NUM    11
#define VSYNC_GPIO_NUM  6
#define HREF_GPIO_NUM   7
#define PCLK_GPIO_NUM  13

// ================= DISPLAY, PORTRAIT VIEWFINDER & THEME =================
constexpr int SCREEN_W     = 320;
constexpr int SCREEN_H     = 172;
constexpr int STATUS_BAR_H = 18;
constexpr int VIEWPORT_H   = SCREEN_H - STATUS_BAR_H; // 154 px text viewport

// Portrait viewfinder centered inside 320x172 landscape display (full 3:4 scale-fit, zero crop)
constexpr int PREVIEW_W    = 128; // 128x172 (~3:4 exact aspect ratio, 4-byte aligned for fast SPI)
constexpr int PREVIEW_H    = 172;
constexpr int PREVIEW_X    = (SCREEN_W - PREVIEW_W) / 2; // 96 px empty/HUD margin on left & right
constexpr int SRC_CAM_W    = 320; // QVGA source width
constexpr int SRC_CAM_H    = 240; // QVGA source height

// Text metrics for UnicodeFont8x14 + CjkFont14x14 (Latin + Russian + Kazakh + Chinese + Math)
constexpr int SCROLLBAR_W       = 3;
constexpr int SCROLLBAR_X       = SCREEN_W - SCROLLBAR_W - 2;
constexpr int MAX_TEXT_WIDTH_PX = SCROLLBAR_X - RT_TEXT_LEFT_PAD - 4; // 305 px usable width

// UI Color Palette (RGB565)
constexpr uint16_t COL_BG         = 0x0842; // Deep obsidian slate
constexpr uint16_t COL_CARD       = 0x10A4; // Subtle dark card fill
constexpr uint16_t COL_BORDER     = 0x2968; // Crisp muted slate border
constexpr uint16_t COL_ACCENT     = 0x06BF; // Electric cyan
constexpr uint16_t COL_SUCCESS    = 0x2FE8; // Mint green
constexpr uint16_t COL_WARN       = 0xFD20; // Warm amber
constexpr uint16_t COL_ERR        = 0xF986; // Soft coral red
constexpr uint16_t COL_TEXT_MAIN  = 0xFFFF; // Crisp white
constexpr uint16_t COL_TEXT_MUTED = 0x9CF3; // Cool grey
constexpr uint16_t COL_BAR_BG     = 0x1149; // Deep navy status bar

Arduino_DataBus *bus = new Arduino_ESP32SPI(TFT_DC, TFT_CS, TFT_SCK, TFT_MOSI, GFX_NOT_DEFINED);
Arduino_GFX *gfx = new Arduino_ST7789(
  bus, TFT_RST, 1, true, 172, 320, 34, 0, 34, 0
);
// Offscreen buffer for flicker-free continuous pixel scrolling (allocated in PSRAM)
Arduino_Canvas *resultCanvas = new Arduino_Canvas(SCREEN_W, VIEWPORT_H, gfx, 0, 0, 0);
bool canvasReady = false;

// Portrait viewfinder transform buffer (44 KB in PSRAM) + fast scaling LUTs
uint16_t *previewBuf = nullptr;
uint16_t  lutX[PREVIEW_W]; // Maps 0..127 -> 0..239
uint16_t  lutY[PREVIEW_H]; // Maps 0..171 -> 0..319

// ================= STATE MACHINE =================
enum AppState { STATE_STANDBY, STATE_CAMERA, STATE_PREVIEW, STATE_RESULT };
AppState state = STATE_STANDBY;

bool cameraActive  = false;
bool otaStarted    = false;
bool otaInProgress = false;

uint8_t *capturedJpeg = nullptr;
size_t   capturedLen  = 0;

// Smooth continuous scrolling with subtle momentum glide
std::vector<StyledLine> richLines;
float scrollY            = 0.0f;
float scrollVel          = 0.0f;
int   maxScrollY         = 0;
int   lastRenderedScroll = -1;
int   lastRenderedPct    = -1;
unsigned long lastScrollTickMs = 0;

// Lightweight animation timers
unsigned long lastWifiCheckMs  = 0;
unsigned long lastAnimTickMs   = 0;
bool          lastStandbyWifi  = false;
uint8_t       animPhase        = 0;
bool          liveDotOn        = true;
int           lastUploadBarPct = -1;

// ================= NON-BLOCKING BUTTONS =================
struct ButtonState {
  uint8_t pin;
  bool lastRaw;
  bool stableState;
  bool pressedEvent;
  unsigned long lastBounceMs;
  unsigned long pressStartMs;

  void begin(uint8_t p) {
    pin = p;
    pinMode(pin, INPUT_PULLUP);
    bool r = (digitalRead(pin) == LOW);
    lastRaw = r;
    stableState = r;
    pressedEvent = false;
    lastBounceMs = millis();
    pressStartMs = 0;
  }

  void update() {
    bool raw = (digitalRead(pin) == LOW);
    unsigned long now = millis();
    if (raw != lastRaw) {
      lastRaw = raw;
      lastBounceMs = now;
    }
    if ((now - lastBounceMs) >= 35) {
      if (raw != stableState) {
        stableState = raw;
        if (stableState) {
          pressedEvent = true;
          pressStartMs = now;
        }
      }
    }
  }

  bool consumePress() {
    if (pressedEvent) {
      pressedEvent = false;
      return true;
    }
    return false;
  }

  bool isHeld() const {
    return stableState;
  }

  unsigned long holdDurationMs() const {
    return stableState ? (millis() - pressStartMs) : 0;
  }
};

ButtonState btn1, btn2, btn3;

void updateButtons() {
  btn1.update();
  btn2.update();
  btn3.update();
}

void clearButtonEvents() {
  btn1.consumePress();
  btn2.consumePress();
  btn3.consumePress();
}

// ================= VIEWFINDER LUT & ROTATE+SCALE =================
void initPreviewScaler() {
  for (int x = 0; x < PREVIEW_W; x++) {
    lutX[x] = (uint16_t)((x * SRC_CAM_H) / PREVIEW_W); // 0..239
  }
  for (int y = 0; y < PREVIEW_H; y++) {
    lutY[y] = (uint16_t)((y * SRC_CAM_W) / PREVIEW_H); // 0..319
  }
  previewBuf = (uint16_t *)ps_malloc(PREVIEW_W * PREVIEW_H * sizeof(uint16_t));
  if (!previewBuf) {
    previewBuf = (uint16_t *)malloc(PREVIEW_W * PREVIEW_H * sizeof(uint16_t));
  }
}

// Rotates 320x240 RGB565 frame 90 deg and scale-fits into 128x172 portrait buffer (zero crop)
bool renderRotatedPortraitPreview(const camera_fb_t *fb) {
  if (!fb || !previewBuf) return false;
  if (fb->format != PIXFORMAT_RGB565) return false;
  if (fb->len < (size_t)(SRC_CAM_W * SRC_CAM_H * 2)) return false;

  const uint16_t *src = (const uint16_t *)fb->buf;
  uint16_t *dst = previewBuf;

  for (int dy = 0; dy < PREVIEW_H; dy++) {
#if CAM_ROTATE_CW
    int sx = lutY[dy];
    for (int dx = 0; dx < PREVIEW_W; dx++) {
      int sy = (SRC_CAM_H - 1) - lutX[dx];
      *dst++ = src[sy * SRC_CAM_W + sx];
    }
#else
    int sx = (SRC_CAM_W - 1) - lutY[dy];
    for (int dx = 0; dx < PREVIEW_W; dx++) {
      int sy = lutX[dx];
      *dst++ = src[sy * SRC_CAM_W + sx];
    }
#endif
  }

  gfx->draw16bitBeRGBBitmap(PREVIEW_X, 0, previewBuf, PREVIEW_W, PREVIEW_H);
  return true;
}

// ================= CAMERA HELPERS =================
void deinitCamera() {
  if (cameraActive) {
    esp_camera_deinit();
    cameraActive = false;
    delay(40);
  }
}

void freeCapturedJpeg() {
  if (capturedJpeg) {
    free(capturedJpeg);
    capturedJpeg = nullptr;
  }
  capturedLen = 0;
}

bool initCamera(pixformat_t format, framesize_t size, int quality = 10) {
  deinitCamera();

  camera_config_t config = {}; // Zero-initialize all fields (critical on ESP32 core 3.x)
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = format;
  config.frame_size   = size;
  config.jpeg_quality = quality; // 10 = high quality, 63 = lowest
  config.fb_location  = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  config.fb_count     = (format == PIXFORMAT_RGB565) ? 2 : 1;
  config.grab_mode    = (config.fb_count > 1) ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Camera init failed: 0x%x\n", err);
    cameraActive = false;
    return false;
  }

  // Apply sensor orientation (un-mirror) & crisp text tuning in hardware
  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    s->set_hmirror(s, CAM_HMIRROR);
    s->set_vflip(s, CAM_VFLIP);
    s->set_sharpness(s, 2);
    s->set_gainceiling(s, GAINCEILING_4X);
    s->set_whitebal(s, 1);
    s->set_awb_gain(s, 1);
    s->set_exposure_ctrl(s, 1);
    s->set_aec2(s, 1);
  }

  cameraActive = true;
  return true;
}

// ================= LIGHTWEIGHT UI & ANIMATION HELPERS =================
uint16_t blend565(uint16_t bg, uint16_t fg, uint8_t alpha) {
  uint8_t br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
  uint8_t fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb = fg & 0x1F;
  uint8_t r = (br * (255 - alpha) + fr * alpha) / 255;
  uint8_t g = (bgc * (255 - alpha) + fgc * alpha) / 255;
  uint8_t b = (bb * (255 - alpha) + fb * alpha) / 255;
  return (r << 11) | (g << 5) | b;
}

void drawViewfinderBrackets(uint16_t col) {
  const int x0 = PREVIEW_X - 3;
  const int x1 = PREVIEW_X + PREVIEW_W + 2;
  const int y0 = 2;
  const int y1 = PREVIEW_H - 3;
  const int len = 10;

  // Top-left
  gfx->drawFastHLine(x0, y0, len, col);
  gfx->drawFastVLine(x0, y0, len, col);
  // Top-right
  gfx->drawFastHLine(x1 - len + 1, y0, len, col);
  gfx->drawFastVLine(x1, y0, len, col);
  // Bottom-left
  gfx->drawFastHLine(x0, y1, len, col);
  gfx->drawFastVLine(x0, y1 - len + 1, len, col);
  // Bottom-right
  gfx->drawFastHLine(x1 - len + 1, y1, len, col);
  gfx->drawFastVLine(x1, y1 - len + 1, len, col);
}

void drawCameraSideHUD(bool previewMode) {
  gfx->setFont((const GFXfont *)nullptr);
  gfx->setTextSize(1);

  // Clear left and right side panels cleanly
  gfx->fillRect(0, 0, PREVIEW_X - 4, SCREEN_H, COL_BG);
  gfx->fillRect(PREVIEW_X + PREVIEW_W + 4, 0, SCREEN_W - (PREVIEW_X + PREVIEW_W + 4), SCREEN_H, COL_BG);

  // Left panel (x: 6..88)
  if (!previewMode) {
    gfx->fillCircle(14, 16, 4, COL_ERR);
    gfx->setTextColor(COL_TEXT_MAIN);
    gfx->setCursor(24, 13);
    gfx->print("LIVE");

    // Resolution pill
    gfx->fillRoundRect(8, 32, 74, 18, 4, COL_CARD);
    gfx->drawRoundRect(8, 32, 74, 18, 4, COL_BORDER);
    gfx->setTextColor(COL_ACCENT);
    gfx->setCursor(16, 37);
    gfx->print("AI: SXGA");

    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setCursor(10, 62);
    gfx->print("Portrait");
    gfx->setCursor(10, 74);
    gfx->print("Full Fit");

    // Bottom [B1] Home pill
    gfx->fillRoundRect(8, 138, 74, 24, 5, COL_CARD);
    gfx->drawRoundRect(8, 138, 74, 24, 5, COL_BORDER);
    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setCursor(16, 146);
    gfx->print("[B1] Home");
  } else {
    // Preview mode left panel
    gfx->fillRoundRect(8, 12, 74, 20, 4, COL_CARD);
    gfx->drawRoundRect(8, 12, 74, 20, 4, COL_SUCCESS);
    gfx->setTextColor(COL_SUCCESS);
    gfx->setCursor(20, 18);
    gfx->print("FROZEN");

    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setCursor(10, 44);
    gfx->print("SXGA JPEG");
    gfx->setTextColor(COL_TEXT_MAIN);
    gfx->setCursor(10, 58);
    gfx->printf("%u KB", (unsigned)((capturedLen + 512) / 1024));

    // Bottom [B1] Retake pill
    gfx->fillRoundRect(8, 138, 74, 24, 5, COL_CARD);
    gfx->drawRoundRect(8, 138, 74, 24, 5, COL_WARN);
    gfx->setTextColor(COL_WARN);
    gfx->setCursor(13, 146);
    gfx->print("[B1] Back");
  }

  // Right panel (x: 232..314)
  const int rx = PREVIEW_X + PREVIEW_W + 10;
  if (!previewMode) {
    // Camera shutter icon hint
    gfx->drawCircle(rx + 36, 54, 16, COL_BORDER);
    gfx->fillCircle(rx + 36, 54, 11, COL_ACCENT);
    gfx->fillCircle(rx + 36, 54, 8, COL_BG);
    gfx->fillCircle(rx + 36, 54, 5, COL_TEXT_MAIN);

    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setCursor(rx + 18, 78);
    gfx->print("Capture");

    // Bottom [B2] Snap pill
    gfx->fillRoundRect(rx, 138, 74, 24, 5, COL_CARD);
    gfx->drawRoundRect(rx, 138, 74, 24, 5, COL_ACCENT);
    gfx->setTextColor(COL_ACCENT);
    gfx->setCursor(rx + 10, 146);
    gfx->print("[B2] Snap");
  } else {
    // Preview mode right panel: Send to AI CTA
    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setCursor(rx + 6, 44);
    gfx->print("Ready to");
    gfx->setCursor(rx + 6, 56);
    gfx->print("analyze");

    gfx->fillRoundRect(rx, 126, 74, 36, 6, 0x0A83); // Deep green fill
    gfx->drawRoundRect(rx, 126, 74, 36, 6, COL_SUCCESS);
    gfx->setTextColor(COL_SUCCESS);
    gfx->setCursor(rx + 12, 135);
    gfx->print("[B3]");
    gfx->setTextColor(COL_TEXT_MAIN);
    gfx->setCursor(rx + 12, 148);
    gfx->print("Send AI");
  }

  drawViewfinderBrackets(previewMode ? COL_SUCCESS : COL_ACCENT);
}

void showStatusCard(const char *title, const char *subtitle, uint16_t accentCol, bool withProgressBar = false) {
  gfx->setFont((const GFXfont *)nullptr);
  gfx->fillScreen(COL_BG);

  gfx->fillRoundRect(18, 28, SCREEN_W - 36, 116, 10, COL_CARD);
  gfx->drawRoundRect(18, 28, SCREEN_W - 36, 116, 10, COL_BORDER);
  gfx->fillRoundRect(18, 28, SCREEN_W - 36, 4, 2, accentCol);

  gfx->setTextColor(accentCol);
  gfx->setTextSize(2);
  int16_t x1, y1;
  uint16_t w, h;
  gfx->getTextBounds(title, 0, 0, &x1, &y1, &w, &h);
  gfx->setCursor(max(24, (SCREEN_W - (int)w) / 2), 48);
  gfx->print(title);

  if (subtitle) {
    gfx->setTextColor(COL_TEXT_MUTED);
    gfx->setTextSize(1);
    gfx->getTextBounds(subtitle, 0, 0, &x1, &y1, &w, &h);
    gfx->setCursor(max(24, (SCREEN_W - (int)w) / 2), 76);
    gfx->print(subtitle);
  }

  if (withProgressBar) {
    gfx->drawRoundRect(44, 98, SCREEN_W - 88, 16, 5, COL_BORDER);
    lastUploadBarPct = -1;
  }
}

void updateStatusProgress(int pct, uint16_t fillCol) {
  pct = constrain(pct, 0, 100);
  if (pct == lastUploadBarPct || (pct < 100 && pct - lastUploadBarPct < 3)) return;
  lastUploadBarPct = pct;

  const int bx = 46, by = 100, bw = SCREEN_W - 92, bh = 12;
  int fillW = (bw * pct) / 100;
  if (fillW > 0) {
    gfx->fillRoundRect(bx, by, fillW, bh, 3, fillCol);
  }

  gfx->fillRect(130, 120, 60, 12, COL_CARD);
  gfx->setFont((const GFXfont *)nullptr);
  gfx->setTextSize(1);
  gfx->setTextColor(COL_TEXT_MAIN);
  gfx->setCursor(148, 122);
  gfx->printf("%3d%%", pct);
}

// Smooth lightweight bouncing 3-dot animation (only repaints a tiny 66x18 region)
void animateThinkingDots() {
  unsigned long now = millis();
  if (now - lastAnimTickMs < 95) return;
  lastAnimTickMs = now;
  animPhase = (animPhase + 1) % 12;

  const int cx = SCREEN_W / 2;
  const int cy = 108;
  gfx->fillRect(cx - 34, cy - 10, 68, 20, COL_CARD);

  for (int i = 0; i < 3; i++) {
    int phase = (animPhase + 12 - i * 3) % 12;
    int lift = (phase < 4) ? (phase == 1 || phase == 2 ? -4 : -2) : 0;
    uint8_t alpha = (phase < 4) ? 255 : 90;
    uint16_t col = blend565(COL_CARD, COL_ACCENT, alpha);
    gfx->fillCircle(cx - 20 + i * 20, cy + lift, (phase < 4) ? 4 : 3, col);
  }
}

// Smooth sliding pill animation for Wi-Fi connection screen
void animateBootProgress(uint8_t step) {
  const int tx = 46, ty = 100, tw = SCREEN_W - 92, th = 12;
  const int pillW = 48;
  int pos = (step * 7) % (tw - pillW + 1);
  gfx->fillRect(tx, ty, tw, th, COL_CARD);
  gfx->fillRoundRect(tx + pos, ty + 1, pillW, th - 2, 4, COL_ACCENT);
}

void drawStandbyScreen() {
  gfx->setFont((const GFXfont *)nullptr);
  gfx->fillScreen(COL_BG);

  // Header bar
  gfx->fillRect(0, 0, SCREEN_W, 30, COL_CARD);
  gfx->drawFastHLine(0, 30, SCREEN_W, COL_BORDER);
  gfx->setTextColor(COL_TEXT_MAIN);
  gfx->setTextSize(2);
  gfx->setCursor(14, 8);
  gfx->print("ESP32 AI CAM");

  bool wifiUp = (WiFi.status() == WL_CONNECTED);
  lastStandbyWifi = wifiUp;

  // Status badge top-right
  gfx->setTextSize(1);
  gfx->setCursor(256, 12);
  gfx->setTextColor(wifiUp ? COL_SUCCESS : COL_WARN);
  gfx->print(wifiUp ? "ONLINE" : "OFFLINE");
  gfx->fillCircle(246, 15, 4, wifiUp ? COL_SUCCESS : COL_WARN);

  // Main CTA card
  gfx->fillRoundRect(24, 44, SCREEN_W - 48, 42, 8, COL_CARD);
  gfx->drawRoundRect(24, 44, SCREEN_W - 48, 42, 8, COL_ACCENT);
  gfx->setTextColor(COL_ACCENT);
  gfx->setTextSize(2);
  gfx->setCursor(44, 58);
  gfx->print("[BTN 1] Open Cam");

  // Info card footer (WiFi IP, Model, OTA)
  gfx->fillRoundRect(16, 98, SCREEN_W - 32, 64, 6, COL_CARD);
  gfx->drawRoundRect(16, 98, SCREEN_W - 32, 64, 6, COL_BORDER);
  gfx->setTextSize(1);

  gfx->setCursor(26, 108);
  if (wifiUp) {
    gfx->setTextColor(COL_ACCENT);
    gfx->printf("WiFi: %s  (%s)", WIFI_SSID, WiFi.localIP().toString().c_str());
  } else {
    gfx->setTextColor(COL_WARN);
    gfx->printf("WiFi: Reconnecting to %s...", WIFI_SSID);
  }

  gfx->setCursor(26, 126);
  gfx->setTextColor(COL_TEXT_MUTED);
  gfx->printf("AI: %s  |  Capture: SXGA", AI_MODEL);

  gfx->setCursor(26, 144);
  gfx->setTextColor(otaStarted && wifiUp ? COL_SUCCESS : COL_TEXT_MUTED);
  gfx->printf("OTA: %s (%s.local)", (otaStarted && wifiUp) ? "Ready" : "Waiting WiFi", OTA_HOSTNAME);
}

// Subtle breathing indicator dot on Standby (repaints only an 8x8 dot)
void animateStandbyDot() {
  unsigned long now = millis();
  if (now - lastAnimTickMs < 65) return;
  lastAnimTickMs = now;
  animPhase = (animPhase + 1) % 32;
  uint8_t wave = (animPhase < 16) ? (animPhase * 16) : ((31 - animPhase) * 16);
  uint8_t alpha = 85 + (wave * 170) / 255;
  uint16_t baseCol = lastStandbyWifi ? COL_SUCCESS : COL_WARN;
  gfx->fillCircle(246, 15, 4, blend565(COL_CARD, baseCol, alpha));
}

// ================= CAPTURE HIGH-RES SXGA JPEG =================
bool captureHighResPhoto() {
  // Crisp camera shutter flash animation on viewfinder
  gfx->fillRect(PREVIEW_X, 0, PREVIEW_W, PREVIEW_H, RGB565_WHITE);
  delay(65);
  if (previewBuf) {
    gfx->draw16bitBeRGBBitmap(PREVIEW_X, 0, previewBuf, PREVIEW_W, PREVIEW_H);
  }
  drawViewfinderBrackets(COL_WARN);

  // Small pill in right panel showing capture in progress (leaves frozen photo unobstructed)
  const int rx = PREVIEW_X + PREVIEW_W + 10;
  gfx->fillRoundRect(rx, 126, 74, 36, 6, COL_CARD);
  gfx->drawRoundRect(rx, 126, 74, 36, 6, COL_WARN);
  gfx->setFont((const GFXfont *)nullptr);
  gfx->setTextSize(1);
  gfx->setTextColor(COL_WARN);
  gfx->setCursor(rx + 8, 136);
  gfx->print("Capturing");
  gfx->setCursor(rx + 18, 148);
  gfx->print("SXGA...");

  freeCapturedJpeg();

  // SXGA (1280x1024) high-quality JPEG for sharp text OCR
  if (!initCamera(PIXFORMAT_JPEG, AI_CAPTURE_SIZE, AI_CAPTURE_QUAL)) {
    return false;
  }

  // Discard 3 warm-up frames so auto-exposure and white balance settle cleanly at SXGA
  for (int i = 0; i < 3; i++) {
    camera_fb_t *warm = esp_camera_fb_get();
    if (warm) esp_camera_fb_return(warm);
    delay(70);
  }

  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb || fb->len == 0) {
    if (fb) esp_camera_fb_return(fb);
    deinitCamera();
    return false;
  }

  capturedJpeg = (uint8_t *)ps_malloc(fb->len);
  if (!capturedJpeg) {
    capturedJpeg = (uint8_t *)malloc(fb->len);
  }
  if (!capturedJpeg) {
    esp_camera_fb_return(fb);
    deinitCamera();
    Serial.println("Failed to allocate capturedJpeg buffer");
    return false;
  }

  memcpy(capturedJpeg, fb->buf, fb->len);
  capturedLen = fb->len;
  esp_camera_fb_return(fb);

  // Turn off camera sensor while in preview/AI mode to save power & free DMA
  deinitCamera();
  Serial.printf("Captured SXGA JPEG: %u bytes\n", (unsigned)capturedLen);
  return true;
}

// ================= OTA SETUP =================
void setupOTA() {
  if (otaStarted || WiFi.status() != WL_CONNECTED) return;

  ArduinoOTA.setHostname(OTA_HOSTNAME);
  if (strlen(OTA_PASSWORD) > 0) {
    ArduinoOTA.setPassword(OTA_PASSWORD);
  }

  ArduinoOTA.onStart([]() {
    otaInProgress = true;
    // Free camera & image buffers so DMA/PSRAM never collides with flash writes
    deinitCamera();
    freeCapturedJpeg();

    showStatusCard("OTA Updating...", OTA_HOSTNAME, COL_ACCENT, true);
    Serial.println("\n[OTA] Update started");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    if (total == 0) return;
    int pct = (int)((progress * 100ULL) / total);
    updateStatusProgress(pct, COL_SUCCESS);
  });

  ArduinoOTA.onEnd([]() {
    otaInProgress = false;
    showStatusCard("OTA Complete!", "Rebooting device...", COL_SUCCESS, false);
    Serial.println("\n[OTA] Update complete, rebooting");
  });

  ArduinoOTA.onError([](ota_error_t error) {
    otaInProgress = false;
    const char *msg = "Unknown Error";
    if (error == OTA_AUTH_ERROR)         msg = "Auth Failed";
    else if (error == OTA_BEGIN_ERROR)   msg = "Begin Failed";
    else if (error == OTA_CONNECT_ERROR) msg = "Connect Failed";
    else if (error == OTA_RECEIVE_ERROR) msg = "Receive Failed";
    else if (error == OTA_END_ERROR)     msg = "End Failed";

    Serial.printf("[OTA] Error[%u]: %s\n", error, msg);
    showStatusCard("OTA Failed!", msg, COL_ERR, false);
    delay(2000);
    state = STATE_STANDBY;
    drawStandbyScreen();
  });

  ArduinoOTA.begin();
  otaStarted = true;
  Serial.printf("[OTA] Ready at %s (%s.local)\n",
                WiFi.localIP().toString().c_str(), OTA_HOSTNAME);
}

// ================= WIFI RECONNECT HELPER =================
bool ensureWiFiConnected(unsigned long timeoutMs = 8000) {
  if (WiFi.status() == WL_CONNECTED) {
    if (!otaStarted) setupOTA();
    return true;
  }

  WiFi.disconnect(false);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  WiFi.setSleep(false);

  unsigned long start = millis();
  uint8_t step = 0;
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
    animateBootProgress(step++);
    delay(80);
    yield();
  }

  if (WiFi.status() == WL_CONNECTED) {
    WiFi.setSleep(false);
    setupOTA();
    return true;
  }
  return false;
}

// ================= NETWORK / TLS HELPERS =================
String escapeJsonString(const char *src) {
  String out;
  out.reserve(strlen(src) + 16);
  while (*src) {
    char c = *src++;
    switch (c) {
      case '\"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b";  break;
      case '\f': out += "\\f";  break;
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

bool writeChunkedTLS(WiFiClientSecure &client, const uint8_t *data, size_t len,
                     size_t *sentAccum = nullptr, size_t totalBytes = 0) {
  uint8_t tmp[1024]; // Copy 1KB at a time into internal RAM for mbedTLS
  size_t sent = 0;
  unsigned long lastProgress = millis();

  while (sent < len) {
    if (!client.connected()) {
      Serial.printf("TLS disconnected at %u / %u bytes\n", (unsigned)sent, (unsigned)len);
      return false;
    }
    size_t chunk = min((size_t)sizeof(tmp), len - sent);
    memcpy(tmp, data + sent, chunk);

    size_t written = client.write(tmp, chunk);
    if (written > 0) {
      sent += written;
      lastProgress = millis();
      if (sentAccum && totalBytes > 0) {
        *sentAccum += written;
        int pct = (int)(((*sentAccum) * 100ULL) / totalBytes);
        updateStatusProgress(pct, COL_ACCENT);
      }
    } else {
      if (millis() - lastProgress > 15000) {
        Serial.printf("TLS write timeout at %u / %u bytes\n", (unsigned)sent, (unsigned)len);
        return false;
      }
      delay(10);
    }
    yield();
  }
  return true;
}

// Reliable line reader with explicit millisecond timeout + optional live thinking animation
bool readLineTimeout(WiFiClientSecure &client, String &outLine, unsigned long timeoutMs, bool animateWait = false) {
  outLine = "";
  unsigned long start = millis();
  while (millis() - start < timeoutMs) {
    while (client.available()) {
      int ch = client.read();
      if (ch < 0) break;
      if (ch == '\n') {
        outLine.trim();
        return true;
      }
      if (ch != '\r') {
        outLine += (char)ch;
      }
    }
    if (!client.connected() && !client.available()) {
      outLine.trim();
      return outLine.length() > 0;
    }
    if (animateWait) {
      animateThinkingDots();
    }
    delay(5);
    yield();
  }
  return false;
}

// ================= SEND TO AI PROVIDER =================
String sendImageToAI() {
  if (!capturedJpeg || capturedLen == 0) {
    return "Error: No image captured.";
  }

  if (WiFi.status() != WL_CONNECTED) {
    showStatusCard("Reconnecting...", WIFI_SSID, COL_WARN, true);
    if (!ensureWiFiConnected(8000)) {
      return "Error: WiFi not connected. Check hotspot/router.";
    }
  }

  showStatusCard("Uploading SXGA...", AI_MODEL, COL_ACCENT, true);
  WiFi.setSleep(false);

  // 1. Base64 encode JPEG into PSRAM
  size_t b64MaxLen = ((capturedLen + 2) / 3) * 4 + 4;
  unsigned char *b64Buf = (unsigned char *)ps_malloc(b64MaxLen);
  if (!b64Buf) return "Error: PSRAM base64 alloc failed.";

  size_t b64Len = 0;
  int b64Ret = mbedtls_base64_encode(b64Buf, b64MaxLen, &b64Len, capturedJpeg, capturedLen);
  if (b64Ret != 0 || b64Len == 0) {
    free(b64Buf);
    return "Error: Base64 encoding failed (" + String(b64Ret) + ").";
  }

  String escapedModel  = escapeJsonString(AI_MODEL);
  String escapedPrompt = escapeJsonString(AI_PROMPT);

  // OpenAI-compatible vision chat completions payload (works on both BigModel & OpenRouter)
  String prefix;
  prefix.reserve(256 + escapedModel.length());
  prefix  = "{\"model\":\"";
  prefix += escapedModel;
  prefix += "\",\"stream\":false,\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,";

  String suffix;
  suffix.reserve(64 + escapedPrompt.length());
  suffix  = "\"}},{\"type\":\"text\",\"text\":\"";
  suffix += escapedPrompt;
  suffix += "\"}]}]}";

  size_t totalLen = prefix.length() + b64Len + suffix.length();

  Serial.printf("Provider: %s | Model: %s\n", AI_HOST, AI_MODEL);
  Serial.printf("SXGA JPEG: %u B | Total JSON: %u B | Free Heap: %u B | Free PSRAM: %u B\n",
                (unsigned)capturedLen, (unsigned)totalLen,
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());

  // 2. Connect via TLS (retry once on transient failure)
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(45000);           // Stream read timeout in MILLISECONDS (ESP32 core 3.x!)
  client.setConnectionTimeout(15000); // TCP connect timeout in MILLISECONDS
  client.setHandshakeTimeout(20);     // TLS handshake timeout in SECONDS

  bool connected = false;
  for (int attempt = 1; attempt <= 2; attempt++) {
    if (client.connect(AI_HOST, 443)) {
      connected = true;
      break;
    }
    char errBuf[96] = {0};
    client.lastError(errBuf, sizeof(errBuf));
    Serial.printf("TLS connect attempt %d failed: %s\n", attempt, errBuf);
    client.stop();
    if (attempt == 1) delay(500);
  }

  if (!connected) {
    free(b64Buf);
    return String("Error: Cannot connect to ") + AI_HOST + " (TLS/DNS failed).";
  }

  // 3. Build HTTP headers
  String headers;
  headers.reserve(384);
  headers  = "POST ";
  headers += AI_PATH;
  headers += " HTTP/1.1\r\n";
  headers += "Host: ";
  headers += AI_HOST;
  headers += "\r\n";
  headers += "User-Agent: ESP32-S3-AICam/2.1\r\n";
  headers += "Accept: application/json\r\n";
  headers += "Accept-Encoding: identity\r\n";
  headers += "Content-Type: application/json\r\n";
  headers += "Authorization: Bearer ";
  headers += AI_API_KEY;
  headers += "\r\n";
  if (strlen(AI_EXTRA_HEADERS) > 0) {
    headers += AI_EXTRA_HEADERS;
  }
  headers += "Content-Length: ";
  headers += String((unsigned long)totalLen);
  headers += "\r\n";
  headers += "Connection: close\r\n\r\n";

  // 4. Stream headers + JSON body in 1KB chunks with live upload progress bar
  size_t grandTotal = headers.length() + totalLen;
  size_t sentAccum  = 0;

  bool ok = writeChunkedTLS(client, (const uint8_t *)headers.c_str(), headers.length(), &sentAccum, grandTotal) &&
            writeChunkedTLS(client, (const uint8_t *)prefix.c_str(), prefix.length(), &sentAccum, grandTotal) &&
            writeChunkedTLS(client, (const uint8_t *)b64Buf, b64Len, &sentAccum, grandTotal) &&
            writeChunkedTLS(client, (const uint8_t *)suffix.c_str(), suffix.length(), &sentAccum, grandTotal);

  free(b64Buf);

  if (!ok) {
    client.stop();
    return "Error: Upload dropped mid-send. Try again.";
  }

  Serial.println("Upload complete! Waiting for AI response...");
  showStatusCard("AI Thinking...", AI_MODEL, COL_ACCENT, false);
  animPhase = 0;
  lastAnimTickMs = 0;

  // 5. Read HTTP status line & headers (handling optional 100 Continue)
  int httpCode = 0;
  bool isChunked = false;
  long contentLength = -1;

  for (int respBlock = 0; respBlock < 2; respBlock++) {
    String statusLine;
    if (!readLineTimeout(client, statusLine, 50000, true)) {
      client.stop();
      return "Error: AI response timeout (no HTTP status).";
    }
    Serial.println("HTTP: " + statusLine);

    httpCode = 0;
    int sp = statusLine.indexOf(' ');
    if (sp > 0) httpCode = statusLine.substring(sp + 1).toInt();

    isChunked = false;
    contentLength = -1;

    String hdr;
    while (readLineTimeout(client, hdr, 15000, false)) {
      if (hdr.length() == 0) break;
      String lower = hdr;
      lower.toLowerCase();
      if (lower.startsWith("transfer-encoding:") && lower.indexOf("chunked") >= 0) {
        isChunked = true;
      } else if (lower.startsWith("content-length:")) {
        contentLength = hdr.substring(15).toInt();
      }
    }

    if (httpCode == 100) {
      continue; // Skip "100 Continue"
    }
    break;
  }

  // 6. Read HTTP body cleanly (chunked, exact content-length, or until EOF)
  String response;
  response.reserve((contentLength > 0 && contentLength < 32768) ? (size_t)contentLength + 16 : 4096);
  const size_t MAX_RESP_BYTES = 48 * 1024;
  unsigned long readStart = millis();
  char buf[512];

  if (isChunked) {
    while ((millis() - readStart < 45000) && response.length() < MAX_RESP_BYTES) {
      String lenLine;
      if (!readLineTimeout(client, lenLine, 15000, true)) break;
      if (lenLine.length() == 0) {
        if (!client.connected() && !client.available()) break;
        continue;
      }

      int semi = lenLine.indexOf(';');
      if (semi >= 0) lenLine = lenLine.substring(0, semi);
      lenLine.trim();

      char *endPtr = nullptr;
      unsigned long chunkLen = strtoul(lenLine.c_str(), &endPtr, 16);
      if (endPtr == lenLine.c_str()) {
        Serial.println("Invalid chunk size line: " + lenLine);
        break;
      }
      if (chunkLen == 0) break;

      size_t remaining = chunkLen;
      while (remaining > 0 && (millis() - readStart < 45000)) {
        int avail = client.available();
        if (avail > 0) {
          size_t toRead = min((size_t)avail, min(remaining, sizeof(buf) - 1));
          int got = client.read((uint8_t *)buf, toRead);
          if (got > 0) {
            if (response.length() < MAX_RESP_BYTES) {
              buf[got] = '\0';
              response += buf;
            }
            remaining -= got;
          }
        } else if (!client.connected()) {
          break;
        } else {
          animateThinkingDots();
          delay(5);
          yield();
        }
      }

      String dummy;
      readLineTimeout(client, dummy, 2000, false);
    }
  } else {
    while ((millis() - readStart < 45000) && response.length() < MAX_RESP_BYTES) {
      if (contentLength >= 0 && (long)response.length() >= contentLength) {
        break;
      }
      int avail = client.available();
      if (avail > 0) {
        size_t toRead = min((size_t)avail, sizeof(buf) - 1);
        if (contentLength >= 0) {
          size_t left = (size_t)(contentLength - (long)response.length());
          toRead = min(toRead, left);
        }
        int got = client.read((uint8_t *)buf, toRead);
        if (got > 0) {
          buf[got] = '\0';
          response += buf;
        }
      } else if (!client.connected()) {
        break;
      } else {
        animateThinkingDots();
        delay(5);
        yield();
      }
    }
  }

  client.stop();
  Serial.printf("Response code: %d | Body: %u bytes\n", httpCode, (unsigned)response.length());

  if (response.length() == 0) {
    return "Error: Empty response from server (HTTP " + String(httpCode) + ").";
  }

  // 7. Parse JSON using lightweight filter (prevents heap bloat on large metadata)
  JsonDocument filter;
  filter["choices"][0]["message"]["content"] = true;
  filter["choices"][0]["message"]["reasoning_content"] = true;
  filter["error"]["message"] = true;
  filter["error"]["code"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, response, DeserializationOption::Filter(filter));

  if (!err) {
    if (doc["error"]["message"].is<const char *>()) {
      String errMsg = doc["error"]["message"].as<String>();
      return "API Error (" + String(httpCode) + "): " + errMsg;
    }

    if (httpCode == 200) {
      if (doc["choices"][0]["message"]["content"].is<const char *>()) {
        String content = doc["choices"][0]["message"]["content"].as<String>();
        content.trim();
        if (content.length() > 0) return content;
      }
      if (doc["choices"][0]["message"]["reasoning_content"].is<const char *>()) {
        String rc = doc["choices"][0]["message"]["reasoning_content"].as<String>();
        rc.trim();
        if (rc.length() > 0) return rc;
      }
    }
  } else {
    Serial.printf("JSON parse error: %s\n", err.c_str());
    Serial.println("Raw snippet: " + response.substring(0, 300));
  }

  if (httpCode != 200) {
    return "API Error " + String(httpCode) + ": " + response.substring(0, 220);
  }
  return "Parse error: " + response.substring(0, 220);
}

// ================= RICH MARKDOWN + MATH + UTF-8 LAYOUT =================
void prepareTextLines(const String &rawText) {
  scrollY = 0.0f;
  scrollVel = 0.0f;
  lastRenderedScroll = -1;
  lastRenderedPct = -1;

  prepareRichLines(rawText, richLines, MAX_TEXT_WIDTH_PX);

  int totalContentH = RT_TEXT_TOP_PAD + (int)richLines.size() * RT_LINE_HEIGHT + RT_TEXT_BOT_PAD;
  maxScrollY = max(0, totalContentH - VIEWPORT_H);
}

// ================= CONTINUOUS FLICKER-FREE RESULT DISPLAY =================
void drawResultStatusBar(bool fullRedraw) {
  int pct = (maxScrollY > 0) ? (int)((scrollY * 100.0f) / (float)maxScrollY + 0.5f) : 100;
  pct = constrain(pct, 0, 100);
  if (!fullRedraw && pct == lastRenderedPct) return;
  lastRenderedPct = pct;

  gfx->setFont((const GFXfont *)nullptr);
  gfx->setTextSize(1);

  if (fullRedraw) {
    gfx->fillRect(0, VIEWPORT_H, SCREEN_W, STATUS_BAR_H, COL_BAR_BG);
    gfx->drawFastHLine(0, VIEWPORT_H, SCREEN_W, COL_BORDER);
    gfx->setTextColor(COL_TEXT_MAIN);
    gfx->setCursor(8, VIEWPORT_H + 5);
    gfx->print("[B1]Cam  [B2]Hold Up  [B3]Hold Dn");
  } else {
    gfx->fillRect(256, VIEWPORT_H + 1, 64, STATUS_BAR_H - 1, COL_BAR_BG);
  }

  gfx->setTextColor(COL_ACCENT);
  gfx->setCursor(268, VIEWPORT_H + 5);
  if (maxScrollY == 0) {
    gfx->print("  All");
  } else if ((int)roundf(scrollY) <= 0) {
    gfx->print("  Top");
  } else if ((int)roundf(scrollY) >= maxScrollY) {
    gfx->print("  End");
  } else {
    gfx->printf(" %3d%%", pct);
  }
}

void drawResultViewport(bool forceRedraw = false, int yRevealOffset = 0) {
  int scrollInt = constrain((int)roundf(scrollY), 0, maxScrollY);
  if (!forceRedraw && yRevealOffset == 0 && scrollInt == lastRenderedScroll) return;
  if (yRevealOffset == 0) lastRenderedScroll = scrollInt;

  Arduino_GFX *target = canvasReady ? (Arduino_GFX *)resultCanvas : gfx;

  if (canvasReady) {
    target->fillScreen(COL_BG);
  } else {
    target->fillRect(0, 0, SCREEN_W, VIEWPORT_H, COL_BG);
  }

  drawRichLines(target, richLines, scrollInt, yRevealOffset, SCREEN_W, VIEWPORT_H, SCROLLBAR_X);

  // Smooth rounded scrollbar indicator when content exceeds viewport
  if (maxScrollY > 0) {
    const int trackY = 4;
    const int trackH = VIEWPORT_H - 8;
    target->fillRoundRect(SCROLLBAR_X, trackY, SCROLLBAR_W, trackH, 1, COL_CARD);

    int totalH = maxScrollY + VIEWPORT_H;
    int thumbH = max(14, (trackH * VIEWPORT_H) / totalH);
    int thumbY = trackY + (int)(((long)(trackH - thumbH) * scrollInt) / maxScrollY);
    target->fillRoundRect(SCROLLBAR_X, thumbY, SCROLLBAR_W, thumbH, 1, COL_ACCENT);
  }

  if (canvasReady) {
    resultCanvas->flush();
  } else {
    gfx->setTextBound(0, 0, SCREEN_W, SCREEN_H);
  }

  drawResultStatusBar(forceRedraw);
}

// Quick lightweight ease-out slide-in when AI result arrives (~120ms)
void playResultRevealAnim() {
  drawResultStatusBar(true);
  if (canvasReady) {
    const int offsets[] = {18, 10, 4, 1, 0};
    for (int o : offsets) {
      drawResultViewport(true, o);
      delay(16);
    }
  } else {
    drawResultViewport(true, 0);
  }
}

void enterCameraMode() {
  gfx->setFont((const GFXfont *)nullptr);
  gfx->fillScreen(COL_BG);
  if (initCamera(PIXFORMAT_RGB565, FRAMESIZE_QVGA)) {
    drawCameraSideHUD(false);
    lastAnimTickMs = millis();
    liveDotOn = true;
    state = STATE_CAMERA;
  } else {
    showStatusCard("Camera Init Failed!", "Press BTN 1 to retry", COL_ERR, false);
    state = STATE_STANDBY;
  }
  clearButtonEvents();
}

// ================= SETUP & LOOP =================
void setup() {
  Serial.begin(115200);

  btn1.begin(BTN_1);
  btn2.begin(BTN_2);
  btn3.begin(BTN_3);

  pinMode(TFT_BLK, OUTPUT);
  digitalWrite(TFT_BLK, HIGH);

  gfx->begin(40000000);
  canvasReady = resultCanvas->begin(GFX_SKIP_OUTPUT_BEGIN);
  initPreviewScaler();
  Serial.printf("Canvas: %s | Portrait Buf: %s\n",
                canvasReady ? "READY" : "FALLBACK",
                previewBuf ? "READY" : "FAILED");

  showStatusCard("Connecting WiFi...", WIFI_SSID, COL_ACCENT, true);

  WiFi.mode(WIFI_STA);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(OTA_HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  WiFi.setSleep(false); // Prevents TLS upload stalls on mobile hotspots

  unsigned long start = millis();
  uint8_t step = 0;
  while (WiFi.status() != WL_CONNECTED && (millis() - start) < 10000) {
    animateBootProgress(step++);
    delay(75);
  }

  if (WiFi.status() == WL_CONNECTED) {
    setupOTA();
  }

  drawStandbyScreen();
}

void loop() {
  // Always service OTA when WiFi is connected
  if (otaStarted) {
    ArduinoOTA.handle();
  }
  if (otaInProgress) {
    delay(5);
    return;
  }

  // Periodic background WiFi/OTA check (every 5 seconds)
  unsigned long now = millis();
  if (now - lastWifiCheckMs >= 5000) {
    lastWifiCheckMs = now;
    bool wifiUp = (WiFi.status() == WL_CONNECTED);
    if (wifiUp && !otaStarted) {
      setupOTA();
    } else if (!wifiUp && state != STATE_CAMERA) {
      WiFi.reconnect();
    }
    if (state == STATE_STANDBY && wifiUp != lastStandbyWifi) {
      drawStandbyScreen();
    }
  }

  updateButtons();

  if (state == STATE_STANDBY) {
    animateStandbyDot();
    if (btn1.consumePress()) {
      enterCameraMode();
    }
    delay(10);
  }
  else if (state == STATE_CAMERA) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb) {
      renderRotatedPortraitPreview(fb);
      esp_camera_fb_return(fb);
    } else {
      delay(10);
    }

    // Subtle blinking LIVE dot (every 650ms, tiny 8x8 circle only)
    if (now - lastAnimTickMs >= 650) {
      lastAnimTickMs = now;
      liveDotOn = !liveDotOn;
      gfx->fillCircle(14, 16, 4, liveDotOn ? COL_ERR : COL_CARD);
    }

    if (btn1.consumePress()) {
      deinitCamera();
      state = STATE_STANDBY;
      drawStandbyScreen();
    }
    else if (btn2.consumePress()) {
      if (captureHighResPhoto()) {
        drawCameraSideHUD(true);
        clearButtonEvents();
        state = STATE_PREVIEW;
      } else {
        showStatusCard("Capture Failed!", "Returning to camera...", COL_ERR, false);
        delay(1000);
        enterCameraMode();
      }
    }
  }
  else if (state == STATE_PREVIEW) {
    if (btn1.consumePress()) {
      enterCameraMode();
    }
    else if (btn3.consumePress()) {
      String answer = sendImageToAI();
      prepareTextLines(answer);
      lastScrollTickMs = millis();
      clearButtonEvents();
      state = STATE_RESULT;
      playResultRevealAnim();
    }
    delay(10);
  }
  else if (state == STATE_RESULT) {
    if (btn1.consumePress()) {
      enterCameraMode();
      return;
    }

    // Continuous pixel-smooth scrolling with gentle momentum glide
    unsigned long dtMs = now - lastScrollTickMs;
    if (dtMs >= 16) { // ~60 Hz update cadence
      lastScrollTickMs = now;
      float dt = min(dtMs, 60UL) / 1000.0f;

      bool upHeld   = btn2.isHeld();
      bool downHeld = btn3.isHeld();

      if (upHeld && !downHeld) {
        float holdSec = min(btn2.holdDurationMs() / 1000.0f, 0.7f);
        scrollVel = -(85.0f + (holdSec / 0.7f) * 115.0f); // Smooth -85 -> -200 px/s
      }
      else if (downHeld && !upHeld) {
        float holdSec = min(btn3.holdDurationMs() / 1000.0f, 0.7f);
        scrollVel = +(85.0f + (holdSec / 0.7f) * 115.0f); // Smooth +85 -> +200 px/s
      }
      else {
        // Gentle coast/glide decay after releasing button
        scrollVel *= 0.80f;
        if (fabsf(scrollVel) < 6.0f) scrollVel = 0.0f;
      }

      if (scrollVel != 0.0f) {
        float nextY = constrain(scrollY + scrollVel * dt, 0.0f, (float)maxScrollY);
        if (nextY == scrollY) {
          scrollVel = 0.0f; // Hit top/bottom boundary
        } else {
          scrollY = nextY;
          drawResultViewport(false);
        }
      }
    }

    if (!btn2.isHeld() && !btn3.isHeld() && scrollVel == 0.0f) {
      delay(8); // Low-CPU idle when stationary
    }
  }
}
