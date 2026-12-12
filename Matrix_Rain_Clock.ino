#include <WiFi.h>
#include "time.h"
#include <TFT_eSPI.h>
#include <SPI.h>
#define CYD_LED_BLUE 17
#define CYD_LED_RED 4
#define CYD_LED_GREEN 16
TFT_eSPI tft = TFT_eSPI();

// ==========================================
// --- 1. NETWERK SETUP ---
// ==========================================
// WiFi-creditials
const char *ssid = "YOUR_SSID";
const char *password = "YOUR_PASSWORD";

// ==========================================
// --- 2. CONFIGURATION ---
// ==========================================
#define SPEED_MIN         0.65   
#define SPEED_MAX         0.95   
#define SPEED_MULTIPLIER  5      
#define FRAME_DELAY       25     

#define TIME_VISIBLE_MS   10000  
#define TIME_EVERY_MS     20000  

#define CHAR_STABILITY    5      
#define SEGMENT_SIZE      2      

#define COL_TIME          TFT_WHITE
#define COL_REGEN_HEAD    TFT_WHITE
#define COL_REGEN_TAIL    tft.color565(0, 180, 0)

// ==========================================
// --- 3. SCREEN DEFINITIONS ---
// ==========================================
#define SCREEN_WIDTH  320
#define SCREEN_HEIGHT 240
#define CHAR_WIDTH    6 
#define CHAR_HEIGHT   8
#define COLUMNS       (320 / CHAR_WIDTH)
#define ROWS          ((240+CHAR_HEIGHT) / CHAR_HEIGHT)

const uint8_t font_bits[10][7] = {
  {0x1F,0x11,0x11,0x11,0x11,0x11,0x1F}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
  {0x1F,0x01,0x01,0x1F,0x10,0x10,0x1F}, {0x1F,0x01,0x01,0x1F,0x01,0x01,0x1F},
  {0x11,0x11,0x11,0x1F,0x01,0x01,0x01}, {0x1F,0x10,0x10,0x1F,0x01,0x01,0x1F},
  {0x1F,0x10,0x10,0x1F,0x11,0x11,0x1F}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
  {0x1F,0x11,0x11,0x1F,0x11,0x11,0x1F}, {0x1F,0x11,0x11,0x1F,0x01,0x01,0x1F}
};

struct MatrixStream {
  int x;
  float y;
  float speed;
  int length;
  int revealY; 
};

MatrixStream streams[COLUMNS];
bool timeMask[COLUMNS][ROWS];
bool activeTime = false;
unsigned long timerMarker = 0;
uint32_t globalFrame = 0;

void updateTimeMask() {
  memset(timeMask, 0, sizeof(timeMask));
  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)) return;
  int digits[4] = {timeinfo.tm_hour/10, timeinfo.tm_hour%10, timeinfo.tm_min/10, timeinfo.tm_min%10};
  int startX = (COLUMNS / 2) - 22; 
  int startY = (ROWS / 2) - 7;

  for(int d=0; d<4; d++) {
    int xOff = startX + (d * 11) + (d > 1 ? 4 : 0); 
    for(int row=0; row<7; row++) {
      for(int col=0; col<5; col++) {
        if((font_bits[digits[d]][row] >> (4-col)) & 0x01) {
          for(int dx=0; dx<SEGMENT_SIZE; dx++) {
            for(int dy=0; dy<SEGMENT_SIZE; dy++) {
              int tx = xOff + col*SEGMENT_SIZE + dx;
              int ty = startY + row*SEGMENT_SIZE + dy;
              if(tx < COLUMNS && ty < ROWS) timeMask[tx][ty] = true;
            }
          }
        }
      }
    }
  }
}

void setup() {
   pinMode(CYD_LED_BLUE, OUTPUT); pinMode(CYD_LED_RED, OUTPUT); pinMode(CYD_LED_GREEN, OUTPUT);
  digitalWrite(CYD_LED_BLUE, HIGH); digitalWrite(CYD_LED_RED, HIGH); digitalWrite(CYD_LED_GREEN, LOW);
  tft.init();
  tft.setRotation(1);
  tft.fillScreen(TFT_BLACK);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(500);
  configTime(3600, 3600, "pool.ntp.org");
  for (int i = 0; i < COLUMNS; i++) {
    streams[i].x = i * CHAR_WIDTH;
    streams[i].y = random(-500, 0);
    streams[i].speed = random(SPEED_MIN*100, SPEED_MAX*100) / 100.0; 
    streams[i].length = random(12, 22);
    streams[i].revealY = -1;
  }
}

void loop() {
  unsigned long now = millis();
  globalFrame++;

  // Trigger time activation
  if (!activeTime && (now % TIME_EVERY_MS < 50)) {
    updateTimeMask();
    activeTime = true;
    timerMarker = now;
    for(int i=0; i<COLUMNS; i++) streams[i].revealY = -1;
  }
  
  // Deactivate after TIME_VISIBLE_MS has elapsed
  if (activeTime && (now - timerMarker > TIME_VISIBLE_MS)) {
    activeTime = false; 
  }

  for (int i = 0; i < COLUMNS; i++) {
    int gy = (int)streams[i].y / CHAR_HEIGHT;
    int eraseY_px = (int)streams[i].y - (streams[i].length * CHAR_HEIGHT);
    int ey_grid = eraseY_px / CHAR_HEIGHT;

    // --- A. ERASE (HARD LOCK ON TIME PIXELS) ---
    if (eraseY_px >= 0 && eraseY_px < SCREEN_HEIGHT) {
      // When the timer is active, the eraser must NEVER erase a pixel that is included in the timeMask.
      bool isLocked = (activeTime && ey_grid >= 0 && ey_grid < ROWS && timeMask[i][ey_grid]);
      if (!isLocked) {
        tft.fillRect(streams[i].x, eraseY_px, CHAR_WIDTH, CHAR_HEIGHT, TFT_BLACK);
      }
    }

    // --- B. DRAW RAIN ---
    if (gy >= 0 && gy < ROWS) {
      // Determine whether this grid cell is part of the clock
      bool isClockCell = (activeTime && timeMask[i][gy]);
      
      if (isClockCell) {
        // When the rain hits the clock, update revealY
        if (gy > streams[i].revealY) streams[i].revealY = gy;
      } else {
        // Only draw rain if it is NOT a clock-cell
        tft.setTextColor(COL_REGEN_HEAD, TFT_BLACK);
        tft.drawChar(random(33, 126), streams[i].x, gy * CHAR_HEIGHT, 1);
        
        int tail = gy - 1;
        if (tail >= 0 && !(activeTime && timeMask[i][tail])) {
          tft.setTextColor(COL_REGEN_TAIL, TFT_BLACK);
          tft.drawChar(random(33, 126), streams[i].x, tail * CHAR_HEIGHT, 1);
        }
      }
    }

    // --- C. DRAW/UPDATE CLOCK (SEPARATE FROM RAIN) ---
    // For each column, we quickly go through the rows of the clock to 'lock' them in place.
    if (activeTime) {
       for (int ry = 0; ry < ROWS; ry++) {
         if (timeMask[i][ry] && ry <= streams[i].revealY) {
           if (globalFrame % CHAR_STABILITY == 0) {
             tft.setTextColor(COL_TIME, TFT_BLACK);
             tft.drawChar(random(33, 126), streams[i].x, ry * CHAR_HEIGHT, 1);
           }
         }
       }
    }

    // --- D. MOVEMENT ---
    streams[i].y += streams[i].speed * SPEED_MULTIPLIER; 

    if (streams[i].y > SCREEN_HEIGHT + (streams[i].length * CHAR_HEIGHT) + 20) {
      streams[i].y = 0;
      streams[i].speed = random(SPEED_MIN*100, SPEED_MAX*100) / 100.0;
      // NEVER reset RevealY as long as activeTime is true!
      if (!activeTime) streams[i].revealY = -1;
    }
  }

  if (globalFrame % 50 == 0) tft.drawFastHLine(0, 0, SCREEN_WIDTH, TFT_BLACK);
  delay(FRAME_DELAY);
}
