#include <U8g2lib.h>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// Initialize U8g2 for SSD1309 with I2C
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// Initialize MPU6050
Adafruit_MPU6050 mpu;

void setup() {
  Serial.begin(115200);

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize U8g2
  u8g2.begin();
  Serial.println("OLED initialized successfully!");

  // Initialize MPU6050
  if (!mpu.begin()) {
    Serial.println("Failed to find MPU6050 chip!");
    while (1) {
      delay(10);
    }
  }
  Serial.println("MPU6050 initialized successfully!");
}

void loop() {
  // Read gyroscope data
  sensors_event_t accel, gyro, temp;
  mpu.getEvent(&accel, &gyro, &temp);

  // Calculate pitch and roll
  float pitch = atan2(accel.acceleration.x, sqrt(accel.acceleration.y * accel.acceleration.y + accel.acceleration.z * accel.acceleration.z)) * 180 / PI;
  float roll = atan2(accel.acceleration.y, accel.acceleration.z) * 180 / PI;

  // Round pitch and roll to the nearest whole number
  pitch = round(pitch);
  roll = round(roll);

  // Debug output
  Serial.print("Roll: ");
  Serial.print(roll);
  Serial.print(" Pitch: ");
  Serial.println(pitch);

  // Clear the buffer
  u8g2.clearBuffer();

  // Exaggerate tilt lines for visual clarity
  float exaggeratedPitch = pitch * 2.0; // Scale pitch by 2x
  float exaggeratedRoll = roll * 2.0;   // Scale roll by 2x

  // Draw the left half of the display (Pitch - Car-like profile)
  int leftCenterX = 32; // Center of the left half
  int centerY = 38;     // Lowered center to accommodate text

  // === Starting Point for Roof ===
  int startX = 15; // Starting X coordinate for the roof
  int startY = 25; // Starting Y coordinate for the roof
  int roofWidth = 40;  // Length of the flat roof
  int cornerRadius = 5; // Radius of the rounded corners

  // === Draw the Roofline ===
  // Front rounded corner (arc)
  u8g2.drawCircle(startX + cornerRadius, startY + cornerRadius, cornerRadius, U8G2_DRAW_UPPER_LEFT);

  // Flat roof line
  u8g2.drawLine(startX + cornerRadius, startY, startX + cornerRadius + roofWidth, startY);

  // Back rounded corner (arc)
  u8g2.drawCircle(startX + cornerRadius + roofWidth, startY + cornerRadius, cornerRadius, U8G2_DRAW_UPPER_RIGHT);

  // === Draw the Windshield ===
  // Starting point of the windshield (slightly left and below the roof curve)
  int windshieldStartX = startX + cornerRadius - 10; 
  int windshieldStartY = startY + cornerRadius + 8;

  // Ending point of the windshield (where the front roof curve begins)
  int windshieldEndX = startX + cornerRadius - 6;
  int windshieldEndY = startY + cornerRadius + 1; 

  // Draw the windshield line
  u8g2.drawLine(windshieldStartX, windshieldStartY, windshieldEndX, windshieldEndY);


// === Draw the Hood ===
// Starting point of the hood (5 pixels below the windshield start)
int hoodStartX = windshieldStartX -7;         // Same X as windshieldStart
int hoodStartY = windshieldStartY + 5;    // 5 pixels below windshieldStartY

// Ending point of the hood (10 pixels to the left of windshield start)
int hoodEndX = windshieldStartX;     // 10 pixels left of hoodStartX
int hoodEndY = windshieldStartY;          // Same height as windshieldStartY

// Draw the hood line
u8g2.drawLine(hoodStartX, hoodStartY, hoodEndX, hoodEndY);

// === Draw the Engine Line ===
// Start point of the engine line (same as hoodStart)
int engineLineStartX = hoodStartX;         
int engineLineStartY = hoodStartY;

// End point of the engine line (5 pixels below the start)
int engineLineEndX = engineLineStartX;     
int engineLineEndY = engineLineStartY + 7; 

// Draw the vertical line for the engine
u8g2.drawLine(engineLineStartX, engineLineStartY, engineLineEndX, engineLineEndY);


// Back Line Start Coordinates
int backCornerX = startX + cornerRadius + roofWidth;       // Center of the back radius
int backCornerY = startY +  cornerRadius;              // Bottom of the radius

// Back Vertical Line
int backLineStartX = backCornerX + 5;          
int backLineStartY = backCornerY ;

int backLineEndX = backLineStartX;         // Same X for vertical line
int backLineEndY = backLineStartY + 20;    // Extend downward

// Draw the vertical line
u8g2.drawLine(backLineStartX, backLineStartY, backLineEndX, backLineEndY);

// === Draw the Bottom Line ===
// Start point: Bottom of the engine line
int bottomLineStartX = engineLineEndX;         
int bottomLineStartY = engineLineEndY + 1;    // Move the line down by 2

// End point: Bottom of the back line
int bottomLineEndX = backLineEndX;         
int bottomLineEndY = backLineEndY + 1;       // Move the line down by 2
int bottomLineLength = bottomLineEndX - bottomLineStartX;


// Draw the rounded corner at the engine line (lower-left)
u8g2.drawCircle(bottomLineStartX + cornerRadius, bottomLineStartY, cornerRadius, U8G2_DRAW_LOWER_LEFT);

// Draw the rounded corner at the back line (lower-right)
u8g2.drawCircle(bottomLineEndX - cornerRadius, bottomLineEndY, cornerRadius, U8G2_DRAW_LOWER_RIGHT);

// Draw the flat horizontal bottom line at the bottom of the corners
u8g2.drawLine(bottomLineStartX + cornerRadius, bottomLineStartY + cornerRadius, bottomLineEndX - cornerRadius, bottomLineEndY + cornerRadius);

// === Draw the Window ===
// Position and dimensions
int windowX = windshieldEndX + 5;  // 2 pixels to the right of windshield end
int windowY = windshieldEndY -1;     // Aligned with windshield end Y
int windowWidth = 10;              // Window width
int windowHeight = 12;             // Window height
int windowRadius = 2;             // Corner radius for the curved square

// Draw the window (small curved square)
u8g2.drawRFrame(windowX, windowY, windowWidth, windowHeight, windowRadius);

// === Wheel Parameters ===
int wheelRadius = 6;            // Outer radius of the wheels
int donutThickness = 1;         // Thickness of the donut ring
int innerRadius = wheelRadius - donutThickness; // Radius for hollow center

// === Front Wheel Position ===
int frontWheelX = bottomLineStartX + (bottomLineLength / 4);  // 25% point of bottom line
int frontWheelY = bottomLineStartY + cornerRadius + 1;       // Adjusted slightly below the body

// === Rear Wheel Position ===
int rearWheelX = bottomLineStartX + (3 * bottomLineLength / 4); // 75% point of bottom line
int rearWheelY = bottomLineStartY + cornerRadius + 1;          // Adjusted slightly below the body

// === Draw the Front Wheel (Donut Style) ===
// Outer filled circle (entire wheel)
u8g2.drawDisc(frontWheelX, frontWheelY, wheelRadius);

// Inner filled circle (hollow center)
u8g2.setDrawColor(0); // Set draw color to black to erase the center
u8g2.drawDisc(frontWheelX, frontWheelY, innerRadius);
u8g2.setDrawColor(1); // Reset draw color to white for subsequent drawings

// === Draw the Rear Wheel (Donut Style) ===
// Outer filled circle (entire wheel)
u8g2.drawDisc(rearWheelX, rearWheelY, wheelRadius);

// Inner filled circle (hollow center)
u8g2.setDrawColor(0); // Set draw color to black to erase the center
u8g2.drawDisc(rearWheelX, rearWheelY, innerRadius);
u8g2.setDrawColor(1); // Reset draw color to white for subsequent drawings


// Draw pitch level line (pivoting at center, exaggerated)
  int pitchLeftY = centerY - map(exaggeratedPitch, -30, 30, -10, 10); // Left side of exaggerated pitch
  int pitchRightY = centerY + map(exaggeratedPitch, -30, 30, -10, 10); // Right side of exaggerated pitch
  u8g2.drawLine(leftCenterX - 20, pitchLeftY, leftCenterX + 20, pitchRightY);



  //===========RIGHT HALF OF SCREEN ==========/

  // Draw the right half of the display (Roll - Square vehicle with rounded corners)
  int rightCenterX = 96; // Center of the right half
  int squareSize = 40;   // Size of the square

  // Draw square for roll visualization with rounded corners
  u8g2.drawRFrame(rightCenterX - squareSize / 2, centerY - squareSize / 2, squareSize, squareSize, 5);

  // Draw tail lights as circles inside the square
  u8g2.drawCircle(rightCenterX - squareSize / 2 + 7, centerY + squareSize / 2 - 7, 3, U8G2_DRAW_ALL);
  u8g2.drawCircle(rightCenterX + squareSize / 2 - 7, centerY + squareSize / 2 - 7, 3, U8G2_DRAW_ALL);

  // Draw roll level line (pivoting at center, exaggerated)
  int rollLeftY = centerY - map(exaggeratedRoll, -30, 30, -10, 10); // Left side of exaggerated roll
  int rollRightY = centerY + map(exaggeratedRoll, -30, 30, -10, 10); // Right side of exaggerated roll
  u8g2.drawLine(rightCenterX - squareSize / 2, rollLeftY, rightCenterX + squareSize / 2, rollRightY);

//===========Text Degrees =======/
  
// Draw centered numeric values for Pitch and Roll
u8g2.setFont(u8g2_font_6x10_mf); // Font that supports degree symbol
u8g2.setCursor(16, 10); // Centered in left half for Pitch
u8g2.print((int)pitch); // Cast to integer to remove decimals
u8g2.print("\xB0");     // Add degree symbol
u8g2.setCursor(88, 10); // Centered in right half for Roll
u8g2.print((int)roll);  // Cast to integer to remove decimals
u8g2.print("\xB0");     // Add degree symbol


//-------Bullseye-----//

// Bullseye Positions
int pitchBullseyeX = leftCenterX; // Center of the left drawing
int pitchBullseyeY = centerY;    // Center line of the display
int rollBullseyeX = rightCenterX; // Center of the right square
int rollBullseyeY = centerY;     // Center line of the display

// Draw bullseye for Pitch when within range
if (abs(pitch) <= 2.5) {
  u8g2.drawCircle(pitchBullseyeX, pitchBullseyeY, 6, U8G2_DRAW_ALL); // Larger bullseye
  u8g2.drawLine(pitchBullseyeX - 3, pitchBullseyeY, pitchBullseyeX + 3, pitchBullseyeY); // Horizontal "+"
  u8g2.drawLine(pitchBullseyeX, pitchBullseyeY - 3, pitchBullseyeX, pitchBullseyeY + 3); // Vertical "+"
}

// Draw bullseye for Roll when within range
if (abs(roll) <= 2.5) {
  u8g2.drawCircle(rollBullseyeX, rollBullseyeY, 6, U8G2_DRAW_ALL); // Larger bullseye
  u8g2.drawLine(rollBullseyeX - 3, rollBullseyeY, rollBullseyeX + 3, rollBullseyeY); // Horizontal "+"
  u8g2.drawLine(rollBullseyeX, rollBullseyeY - 3, rollBullseyeX, rollBullseyeY + 3); // Vertical "+"
}







  // Send the buffer to the display
  u8g2.sendBuffer();

  // Refresh delay
  delay(100);
}
