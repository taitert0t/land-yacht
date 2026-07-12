#include <U8g2lib.h>
#include <Wire.h>

// Initialize U8g2 for SSD1309 with I2C
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

void setup() {
  Serial.begin(115200);

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize U8g2
  u8g2.begin();
  Serial.println("OLED initialized successfully!");

  // Draw "Hello World!" to the screen
  u8g2.clearBuffer();                  // Clear the internal buffer
  u8g2.setFont(u8g2_font_ncenB08_tr); // Set a readable font
  u8g2.drawStr(0, 24, "Hello World!"); // Draw the text string
  u8g2.sendBuffer();                   // Transfer the buffer to the display
}

void loop() {
  // Do nothing in the loop
}
