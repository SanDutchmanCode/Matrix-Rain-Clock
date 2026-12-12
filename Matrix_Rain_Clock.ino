#include <WiFi.h>
#include "time.h"
#include <TFT_eSPI.h>
#include <SPI.h>

#define CYD_LED_BLUE  17
#define CYD_LED_RED   4
#define CYD_LED_GREEN 16

TFT_eSPI tft = TFT_eSPI();

// ==========================================
// --- 1. NETWORK SETUP ---
// ==========================================
const char *ssid     = "YOUR_SSID";
const char *password = "YOUR_PASSWORD";

// ==========================================
// --- 2. CONFIGURATION ---
// ==========================================
#define SPEED_MIN         0.65f
#define SPEED_MAX         0.95f
#define SPEED_MULTIPLIER  5
#define FRAME_DELAY       20

#define TIME_VISIBLE_MS   10000UL  // How long the formed clock stays visible
#define TIME_EVERY_MS     22000UL  // Interval between clock cycles
#define DISSOLVE_STEP_MS  35UL     // Speed at which digits crumble away

#define CHAR_STABILITY    5
#define SEGMENT_SIZE      2

#define COL_TIME          TFT_WHITE
#define COL_REGEN_HEAD    TFT_WHITE

// ==========================================
// --- 3. SCREEN DEFINITIONS ---
// ==========================================
#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 240
#define CHAR_WIDTH    6
#define CHAR_HEIGHT   8
#define COLUMNS       (SCREEN_WIDTH / CHAR_WIDTH)   // 53
#define ROWS          (SCREEN_HEIGHT / CHAR_HEIGHT) // 30
#define PALETTE_SIZE  32

const uint8_t font_bits[10][7] = {
  {0x1F,0x11,0x11,0x11,0x11,0x11,0x1F}, // 0
  {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, // 1
  {0x1F,0x01,0x01,0x1F,0x10,0x10,0x1F}, // 2
  {0x1F,0x01,0x01,0x1F,0x01,0x01,0x1F}, // 3
  {0x11,0x11,0x11,0x1F,0x01,0x01,0x01}, // 4
  {0x1F,0x10,0x10,0x1F,0x01,0x01,0x1F}, // 5
  {0x1F,0x10,0x10,0x1F,0x11,0x11,0x1F}, // 6
  {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, // 7
  {0x1F,0x11,0x11,0x1F,0x11,0x11,0x1F}, // 8
  {0x1F,0x11,0x11,0x1F,0x01,0x01,0x1F}  // 9
};

enum CellTimeState : uint8_t {
  TIME_CELL_NONE = 0,     // Not part of the clock
  TIME_CELL_PENDING,  // Part of the clock, not yet formed by rain
  TIME_CELL_LOCKED    // Formed and visible as a clock cell
};

struct MatrixStream {
  int   x;
  float y;
  float speed;
  int   length;
  int   depthShift;    // Gives each stream its own depth layer (foreground vs. background)
  int   revealY;
  int   lastHeadRow;
  int   lastTailRow;
  char  tailChars[ROWS];
  uint16_t tailColor[ROWS];
  char  timeChars[ROWS];
  bool  timeDrawn[ROWS];
};

MatrixStream  streams[COLUMNS];
uint16_t      greenPalette[PALETTE_SIZE];
CellTimeState timeState[COLUMNS][ROWS];

bool          clockPhaseActive = false;
bool          dissolving       = false;
unsigned long timerMarker      = 0;
unsigned long lastCycleTrigger = 0;
unsigned long lastDissolveStep = 0;
uint32_t      globalFrame      = 0;

static inline char fastRandomChar() {
  return (char)(33 + (esp_random() % 93)); // ASCII 33..125
}

void buildGreenPalette() {
  // From bright mint/lime green (index 0) to classic Matrix green and deep dark green (index PALETTE_SIZE-1)
  for (int i = 0; i < PALETTE_SIZE; i++) {
    float t = (float)i / (float)(PALETTE_SIZE - 1);
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    if (t < 0.20f) {
      // Right behind the head: fresh light-green glow
      float k = t / 0.20f;
      r = (uint8_t)(95 * (1.0f - k) + 15 * k);
      g = 255;
      b = (uint8_t)(65 * (1.0f - k) + 20 * k);
    } else if (t < 0.65f) {
      // Middle of the tail: rich green shades with subtle blue/yellow nuances
      float k = (t - 0.20f) / 0.45f;
      r = (uint8_t)(15 * (1.0f - k) + 4 * k);
      g = (uint8_t)(255 * (1.0f - k) + 125 * k);
      b = (uint8_t)(20 * (1.0f - k) + 18 * k);
    } else {
      // Back end of the tail: deep dark green
      float k = (t - 0.65f) / 0.35f;
      r = (uint8_t)(4 * (1.0f - k));
      g = (uint8_t)(125 * (1.0f - k) + 22 * k);
      b = (uint8_t)(18 * (1.0f - k) + 6 * k);
    }

    greenPalette[i] = tft.color565(r, g, b);
  }
}

uint16_t computeDynamicGreen(int streamIdx, int row, int headRow) {
  int dist = headRow - row;
  if (dist <= 0) return COL_REGEN_HEAD;

  int len = max(1, streams[streamIdx].length);
  // Position within the tail (0.0 = just behind head, 1.0 = end of tail)
  float ratio = (float)dist / (float)len;
  if (ratio > 1.0f) ratio = 1.0f;

  // Non-linear curve so transitions across the green spectrum stay clearly visible
  float curved = powf(ratio, 0.72f);
  int baseIdx  = (int)(curved * (PALETTE_SIZE - 1));

  // Add per-stream and per-cell/frame dynamic color depth
  int jitter = ((int)(esp_random() % 5) - 2) + streams[streamIdx].depthShift;
  if (((row * 3 + streamIdx + (int)(globalFrame / 2)) % 5) == 0) {
    jitter += ((int)(esp_random() % 3) - 1);
  }

  int finalIdx = constrain(baseIdx + jitter, 0, PALETTE_SIZE - 1);
  return greenPalette[finalIdx];
}

void prepareTimeMask() {
  memset(timeState, TIME_CELL_NONE, sizeof(timeState));

  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return;

  int digits[4] = {
    timeinfo.tm_hour / 10,
    timeinfo.tm_hour % 10,
    timeinfo.tm_min / 10,
    timeinfo.tm_min % 10
  };

  int startX = (COLUMNS / 2) - 22;
  int startY = (ROWS / 2) - 7;

  for (int d = 0; d < 4; d++) {
    int xOff = startX + (d * 11) + (d > 1 ? 4 : 0);
    for (int row = 0; row < 7; row++) {
      for (int col = 0; col < 5; col++) {
        if ((font_bits[digits[d]][row] >> (4 - col)) & 0x01) {
          for (int dx = 0; dx < SEGMENT_SIZE; dx++) {
            for (int dy = 0; dy < SEGMENT_SIZE; dy++) {
              int tx = xOff + col * SEGMENT_SIZE + dx;
              int ty = startY + row * SEGMENT_SIZE + dy;
              if (tx >= 0 && tx < COLUMNS && ty >= 0 && ty < ROWS) {
                timeState[tx][ty] = TIME_CELL_PENDING;
              }
            }
          }
        }
      }
    }
  }
}

bool anyTimeCellsRemaining() {
  for (int c = 0; c < COLUMNS; c++) {
    for (int r = 0; r < ROWS; r++) {
      if (timeState[c][r] != TIME_CELL_NONE) {
        return true;
      }
    }
  }
  return false;
}

void crumbleSingleCell(int col, int row) {
  if (col < 0 || col >= COLUMNS || row < 0 || row >= ROWS) return;
  if (timeState[col][row] == TIME_CELL_NONE) return;

  timeState[col][row] = TIME_CELL_NONE;
  streams[col].timeDrawn[row] = false;

  int x = streams[col].x;
  int headRow = (int)streams[col].y / CHAR_HEIGHT;
  int tailRow = headRow - streams[col].length;

  if (row <= headRow && row > tailRow) {
    uint16_t colRain = (row == headRow) ? COL_REGEN_HEAD : computeDynamicGreen(col, row, headRow);
    streams[col].tailColor[row] = colRain;
    tft.setTextColor(colRain, TFT_BLACK);
    tft.drawChar(streams[col].tailChars[row], x, row * CHAR_HEIGHT, 1);
  } else {
    tft.fillRect(x, row * CHAR_HEIGHT, CHAR_WIDTH, CHAR_HEIGHT, TFT_BLACK);
  }
}

void stepDissolveInRain(unsigned long now) {
  if (now - lastDissolveStep < DISSOLVE_STEP_MS) return;
  lastDissolveStep = now;

  int crumbledThisStep = 0;
  int targetCrumble    = 3 + (esp_random() % 4);

  for (int attempt = 0; attempt < 180 && crumbledThisStep < targetCrumble; attempt++) {
    int c = esp_random() % COLUMNS;
    int r = esp_random() % ROWS;

    if (timeState[c][r] == TIME_CELL_NONE) continue;

    int headRow = (int)streams[c].y / CHAR_HEIGHT;
    int tailRow = headRow - streams[c].length;
    bool rainPassing = (r <= headRow + 1 && r >= tailRow);

    if (rainPassing || ((esp_random() % 100) < 28)) {
      crumbleSingleCell(c, r);
      crumbledThisStep++;
    }
  }

  if (!anyTimeCellsRemaining()) {
    dissolving       = false;
    clockPhaseActive = false;
  }
}

void initStream(int i, bool initialRandomY) {
  streams[i].x           = i * CHAR_WIDTH;
  streams[i].y           = initialRandomY ? (float)((int)(esp_random() % 500) - 500) : 0.0f;
  streams[i].speed       = SPEED_MIN + ((esp_random() % (int)((SPEED_MAX - SPEED_MIN) * 100 + 1)) / 100.0f);
  streams[i].length      = 12 + (esp_random() % 11);
  streams[i].depthShift  = (int)(esp_random() % 7) - 3; // -3 (brighter/foreground) to +3 (darker/background)
  streams[i].lastHeadRow = -999;
  streams[i].lastTailRow = -999;
  if (!clockPhaseActive) {
    streams[i].revealY = -1;
  }
  for (int r = 0; r < ROWS; r++) {
    streams[i].tailChars[r] = fastRandomChar();
    streams[i].tailColor[r] = 0;
    streams[i].timeChars[r] = fastRandomChar();
    streams[i].timeDrawn[r] = false;
  }
}

void setup() {
  pinMode(CYD_LED_BLUE, OUTPUT);
  pinMode(CYD_LED_RED, OUTPUT);
  pinMode(CYD_LED_GREEN, OUTPUT);
  digitalWrite(CYD_LED_BLUE, HIGH);
  digitalWrite(CYD_LED_RED, HIGH);
  digitalWrite(CYD_LED_GREEN, LOW);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  buildGreenPalette();

  for (int i = 0; i < COLUMNS; i++) {
    initStream(i, true);
  }

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }

  configTime(0, 0, "pool.ntp.org");
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();

  unsigned long startNow = millis();
  timerMarker      = startNow;
  lastCycleTrigger = startNow;
  lastDissolveStep = startNow;
}

void loop() {
  unsigned long now = millis();
  globalFrame++;

  if (!clockPhaseActive && (now - lastCycleTrigger >= TIME_EVERY_MS)) {
    lastCycleTrigger = now;
    timerMarker      = now;
    dissolving       = false;
    clockPhaseActive = true;
    prepareTimeMask();

    for (int i = 0; i < COLUMNS; i++) {
      streams[i].revealY = -1;
      for (int r = 0; r < ROWS; r++) {
        streams[i].timeDrawn[r] = false;
      }
    }
  }

  if (clockPhaseActive && !dissolving && (now - timerMarker >= TIME_VISIBLE_MS)) {
    dissolving       = true;
    lastDissolveStep = now;
  }

  if (dissolving) {
    stepDissolveInRain(now);
  }

  bool refreshTimeChars = (clockPhaseActive && (globalFrame % CHAR_STABILITY == 0));

  for (int i = 0; i < COLUMNS; i++) {
    int x       = streams[i].x;
    int headRow = (int)streams[i].y / CHAR_HEIGHT;
    int tailRow = headRow - streams[i].length;

    // 1. Form clock cells as the rain head passes over them
    if (clockPhaseActive && !dissolving && headRow >= 0 && headRow < ROWS) {
      if (headRow > streams[i].revealY) {
        streams[i].revealY = headRow;
      }
      int maxReveal = min(ROWS - 1, headRow);
      for (int r = 0; r <= maxReveal; r++) {
        if (timeState[i][r] == TIME_CELL_PENDING) {
          timeState[i][r]       = TIME_CELL_LOCKED;
          streams[i].timeChars[r] = fastRandomChar();
          streams[i].timeDrawn[r] = false;
        }
      }
    }

    // 2. Update rain head and tail
    if (headRow != streams[i].lastHeadRow || tailRow != streams[i].lastTailRow) {
      if (headRow >= 0 && headRow < ROWS) {
        streams[i].tailChars[headRow] = fastRandomChar();
        streams[i].tailColor[headRow] = COL_REGEN_HEAD;
        tft.setTextColor(COL_REGEN_HEAD, TFT_BLACK);
        tft.drawChar(streams[i].tailChars[headRow], x, headRow * CHAR_HEIGHT, 1);
      }

      // Update visible tail cell colors as the head moves downward
      int startBody = max(0, tailRow + 1);
      int endBody   = min(ROWS - 1, headRow - 1);
      for (int r = startBody; r <= endBody; r++) {
        bool isLockedTimeCell = (clockPhaseActive && timeState[i][r] == TIME_CELL_LOCKED);
        if (!isLockedTimeCell) {
          uint16_t newCol = computeDynamicGreen(i, r, headRow);
          // Occasionally mutate a tail character for lively Matrix motion
          bool mutateChar = ((r + i + (int)globalFrame) % 6 == 0);
          if (newCol != streams[i].tailColor[r] || mutateChar) {
            if (mutateChar) {
              streams[i].tailChars[r] = fastRandomChar();
            }
            streams[i].tailColor[r] = newCol;
            tft.setTextColor(newCol, TFT_BLACK);
            tft.drawChar(streams[i].tailChars[r], x, r * CHAR_HEIGHT, 1);
          }
        }
      }

      // Erase trailing rows (never erase a still-locked TIME_CELL_LOCKED)
      if (tailRow > streams[i].lastTailRow) {
        int startErase = max(0, streams[i].lastTailRow + 1);
        int endErase   = min(ROWS - 1, tailRow);
        for (int r = startErase; r <= endErase; r++) {
          if (timeState[i][r] != TIME_CELL_LOCKED) {
            streams[i].tailColor[r] = 0;
            tft.fillRect(x, r * CHAR_HEIGHT, CHAR_WIDTH, CHAR_HEIGHT, TFT_BLACK);
          }
        }
      }

      streams[i].lastHeadRow = headRow;
      streams[i].lastTailRow = tailRow;
    }

    // 3. Draw / refresh locked clock cells (including while dissolving)
    if (clockPhaseActive) {
      for (int r = 0; r < ROWS; r++) {
        if (timeState[i][r] == TIME_CELL_LOCKED) {
          if (!streams[i].timeDrawn[r] || refreshTimeChars) {
            if (refreshTimeChars) {
              streams[i].timeChars[r] = fastRandomChar();
            }
            streams[i].timeDrawn[r] = true;
            tft.setTextColor(COL_TIME, TFT_BLACK);
            tft.drawChar(streams[i].timeChars[r], x, r * CHAR_HEIGHT, 1);
          }
        }
      }
    }

    // 4. Move the stream
    streams[i].y += streams[i].speed * SPEED_MULTIPLIER;

    int maxHeadY = SCREEN_HEIGHT + (streams[i].length * CHAR_HEIGHT) + 20;
    if (streams[i].y > maxHeadY) {
      initStream(i, false);
    }
  }

  delay(FRAME_DELAY);
}
