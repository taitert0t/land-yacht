#include <Arduino.h>

#include <Wire.h>
#include <U8g2lib.h>

// Pin Definitions
#define FUEL_SENSOR_PIN 4

// Calibration factor for ADC voltage adjustment
float calibrationFactor = 1.0; // Adjust this to fine-tune voltage calculation

// Define screen dimensions
#define SCREEN_WIDTH 128  // OLED width
#define SCREEN_HEIGHT 64  // OLED height
#define GLOBAL_X_OFFSET -1 // Shift everything left by 1 unit

// OLED Configuration
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C u8g2(U8G2_R2, /* reset=*/ U8X8_PIN_NONE); // Rotate screen 180 degrees

// Timing for non-blocking updates
unsigned long lastUpdate = 0;
const unsigned long updateInterval = 100; // Update every 100ms

// Global variable for stabilizing fuel level display
float lastDisplayedFuelLevel = -1;

void drawFuelGauge(float level);
void drawWaterTankGauges(int freshwaterLevel, int graywaterLevel);

void setup() {
  Serial.begin(115200); // Start serial communication
  pinMode(FUEL_SENSOR_PIN, INPUT); // Set fuel sensor pin as input
  analogSetAttenuation(ADC_11db);  // Set ADC range to 0–3.3V

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize OLED
  u8g2.begin();
  Serial.println("OLED initialized!");
}

void loop() {
  // Check if it's time to update
  if (millis() - lastUpdate >= updateInterval) {
    lastUpdate = millis();

    // Read and average ADC values for smoothing
    const int numSamples = 10;
    int totalADC = 0;
    for (int i = 0; i < numSamples; i++) {
      totalADC += analogRead(FUEL_SENSOR_PIN);
    }
    int rawADC = totalADC / numSamples;

    // Convert ADC to voltage
    float voltage = rawADC * (3.3 / 4095.0) * calibrationFactor;

    // Use the 100Ω pull-up resistor
    float pullUpResistor = 100.0; // Pull-up resistor value in ohms

    // Calculate the resistance of the fuel sender
    float senderResistance = pullUpResistor * ((voltage / (3.3 - voltage)));

    // Map resistance to percentage based on a 0–90Ω sender range, with a buffer
    float fuelLevel = (senderResistance - 10) / 80.0 * 100.0; // Adjust range to 10–90Ω
    fuelLevel = constrain(fuelLevel, 0, 100); // Clamp values between 0 and 100

    // Stabilize the fuel level display
    float tolerance = 1.0; // Allowable fluctuation range
    if (lastDisplayedFuelLevel < 0 || abs(fuelLevel - lastDisplayedFuelLevel) > tolerance) {
      // Update the display value if it's outside the tolerance
      lastDisplayedFuelLevel = fuelLevel;
    } else if (fuelLevel < lastDisplayedFuelLevel) {
      // If within tolerance, show the lower value
      lastDisplayedFuelLevel = fuelLevel;
    }

    // Log to Serial Monitor
    Serial.print("Raw ADC: "); Serial.print(rawADC);
    Serial.print(" | Voltage: "); Serial.print(voltage, 3);
    Serial.print(" | Resistance: "); Serial.print(senderResistance, 1);
    Serial.print(" | Fuel Level: "); Serial.println(fuelLevel, 1);

    // Clear OLED buffer
    u8g2.clearBuffer();

    // Draw gauges
    drawFuelGauge(lastDisplayedFuelLevel); // Use stabilized fuel level
    drawWaterTankGauges(60, 40);          // Freshwater and graywater placeholders

    // Update OLED display
    u8g2.sendBuffer();
  }
}

// Function to draw a half-moon fuel gauge
void drawFuelGauge(float level) {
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
  u8g2.setFont(u8g2_font_5x8_tr); // Smaller font for tighter display
  u8g2.setCursor(centerX - radius - 2 + GLOBAL_X_OFFSET, centerY + radius - 2); // Align with "E"
  u8g2.print("Diesel");

  // Display percentage next to "Diesel"
  char fuelLevelText[6];
  sprintf(fuelLevelText, "%.0f%%", level);      // Format level as a percentage
  u8g2.setCursor(centerX + radius - u8g2.getStrWidth(fuelLevelText), centerY + radius - 2); // Align percentage
  u8g2.print(fuelLevelText);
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
