#include <ESP32Servo.h>

Servo myServo;

const int servoPin = 8; // Pin 8 for servo control

// PWM values for 180° servo operation
const int stopPWM = 1500;  // Neutral position (stop)
const int cwPWM = 500;     // 0° (fully clockwise)
const int ccwPWM = 2500;   // 180° (fully counterclockwise)

void setup() {
  Serial.begin(115200);
  
  // Attach the servo with the correct 180° range
  myServo.attach(servoPin, 500, 2500);

  Serial.println("Servo ready for control.");
  Serial.println("Commands:");
  Serial.println("1 - Rotate CCW to 180°");
  Serial.println("2 - Stop");
  Serial.println("3 - Rotate CW to 0°");
}

void loop() {
  // Check for serial input
  if (Serial.available()) {
    String input = Serial.readStringUntil('\n'); // Read input until newline
    input.trim(); // Remove whitespace

    if (input == "1") {
      Serial.println("Rotating CCW to 180°...");
      myServo.writeMicroseconds(ccwPWM);
    } else if (input == "2") {
      Serial.println("Stopping the servo...");
      myServo.writeMicroseconds(stopPWM); // Stop movement
    } else if (input == "3") {
      Serial.println("Rotating CW to 0°...");
      myServo.writeMicroseconds(cwPWM);
    } else {
      Serial.println("Invalid command. Enter 1, 2, or 3.");
    }
  }
}

