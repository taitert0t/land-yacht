#include <Arduino.h>

#include <Wire.h>
#include <U8g2lib.h>

// Define screen dimensions
#define SCREEN_WIDTH 128  // OLED width
#define SCREEN_HEIGHT 64  // OLED height
#define GLOBAL_X_OFFSET -1 // Shift everything left by 1 unit

// OLED Configuration
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

void drawFuelGauge(int level);
void drawWaterTankGauges(int freshwaterLevel, int graywaterLevel);

void setup() {
  Serial.begin(115200);

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize OLED
  u8g2.begin();
  Serial.println("OLED initialized!");
}

void loop() {
  // Clear OLED buffer
  u8g2.clearBuffer();

  // Draw gauges
  drawFuelGauge(33);         // Half-moon gauge with 33% fuel
  drawWaterTankGauges(60, 40); // Freshwater at 60%, graywater at 40%

  // Update OLED display
  u8g2.sendBuffer();

  delay(1000); // Update every second
}

// Function to draw a half-moon fuel gauge
void drawFuelGauge(int level) {
  int centerX = SCREEN_WIDTH / 4 + GLOBAL_X_OFFSET; // Apply offset
  int centerY = SCREEN_HEIGHT / 2;                 // Centered vertically
  int radius = 25;

  // Draw half-moon arc
  for (int angle = 180; angle <= 360; angle++) { // 180° to 360° for half-moon
    int x = centerX + radius * cos(radians(angle));
    int y = centerY + radius * sin(radians(angle));
    u8g2.drawPixel(x, y);
  }

  // Fill the radius based on the percentage
  int fillAngle = map(level, 0, 100, 180, 360); // Map level to angle
  for (int angle = 180; angle <= fillAngle; angle++) {
    for (int r = 0; r < radius - 2; r++) { // Fill from center to edge
      int x = centerX + r * cos(radians(angle));
      int y = centerY + r * sin(radians(angle));
      u8g2.drawPixel(x, y);
    }
  }

  // Draw needle
  int needleX = centerX + radius * cos(radians(fillAngle));
  int needleY = centerY + radius * sin(radians(fillAngle));
  u8g2.drawLine(centerX, centerY, needleX, needleY);

  // Add "E" and "F" markers
  u8g2.setFont(u8g2_font_7x13B_tr); // Use bold font for "E" and "F"
  u8g2.setCursor(centerX - radius - 2 + GLOBAL_X_OFFSET, centerY + 14); // Position for "E"
  u8g2.print("E");
  u8g2.setCursor(centerX + radius - 2 + GLOBAL_X_OFFSET, centerY + 14); // Position for "F"
  u8g2.print("F");

  // Add "Diesel" label closer to the gauge
  u8g2.setFont(u8g2_font_6x10_tr); // Use medium-bold font for "Diesel"
  u8g2.setCursor(centerX - 16 + GLOBAL_X_OFFSET, centerY + radius - 1); // Adjusted position
  u8g2.print("Diesel");
}

// Function to draw rectangular tank gauges with left-to-right fill bars
void drawWaterTankGauges(int freshwaterLevel, int graywaterLevel) {
  // Freshwater Tank (Top Right)
  int freshX = SCREEN_WIDTH / 2 + 5 + GLOBAL_X_OFFSET; // Right side, offset applied
  int freshY = 15;                   // Top-right position
  int freshWidth = SCREEN_WIDTH / 2 - 10;
  int freshHeight = 15;

  // Draw outer rectangle
  u8g2.drawFrame(freshX, freshY, freshWidth, freshHeight);

  // Draw fill bar (left to right)
  int freshFillWidth = map(freshwaterLevel, 0, 100, 0, freshWidth);
  u8g2.drawBox(freshX + 1, freshY + 1, freshFillWidth, freshHeight - 2);

  // Label
  u8g2.setFont(u8g2_font_6x10_tr); // Slightly smaller font for clarity
  u8g2.setCursor(freshX + GLOBAL_X_OFFSET, freshY - 2); // Adjusted for clarity
  u8g2.print("Freshwater");

  // Graywater Tank (Below Freshwater)
  int grayX = freshX;
  int grayY = freshY + freshHeight + 15; // Adjusted upward slightly
  int grayWidth = freshWidth;
  int grayHeight = 15;

  // Draw outer rectangle
  u8g2.drawFrame(grayX, grayY, grayWidth, grayHeight);

  // Draw fill bar (left to right)
  int grayFillWidth = map(graywaterLevel, 0, 100, 0, grayWidth);
  u8g2.drawBox(grayX + 1, grayY + 1, grayFillWidth, grayHeight - 2);

  // Label
  u8g2.setCursor(grayX + GLOBAL_X_OFFSET, grayY - 2); // Adjusted for clarity
  u8g2.print("Graywater");
}
