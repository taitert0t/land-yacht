#include <Arduino.h>

#include <ESP32Servo.h>

// Pin Definitions
const int servoPin = 18; // Replace with your GPIO pin

// Servo Object
Servo myServo;

// PWM values
const int stopPWM = 1500;  // Stop rotation (neutral signal)
const int maxCwPWM = 2500; // Max clockwise speed
const int maxCcwPWM = 500; // Max counterclockwise speed

// Rotation state
bool isRotating = false; // Indicates if the servo is currently rotating
int currentPwmValue = stopPWM; // PWM value for the current movement
unsigned long rotationStartTime = 0; // Time when the rotation started
unsigned long rotationDuration = 0; // Duration for current rotation in milliseconds
const unsigned long oneRevolutionTime = 2050; // Time for one full revolution in milliseconds

void setup() {
  Serial.begin(115200);

  // Attach the servo
  myServo.attach(servoPin, 500, 2500); // Min and Max PWM values for the servo
  myServo.writeMicroseconds(stopPWM);  // Start at neutral
  Serial.println("Servo ready.");
  Serial.println("Commands:");
  Serial.println("- Enter a number for specific revolutions (e.g., 1.5 for 1.5 revolutions).");
  Serial.println("- Enter 'C' for clockwise rotation (max 30 seconds).");
  Serial.println("- Enter 'W' for counterclockwise rotation (max 25 seconds).");
  Serial.println("- Enter 'S' to stop the servo.");
}

void startSpecificRotation(float revolutions) {
  int pwmValue;
  if (revolutions > 0) {
    pwmValue = maxCwPWM; // Clockwise
  } else if (revolutions < 0) {
    pwmValue = maxCcwPWM; // Counterclockwise
    revolutions = -revolutions; // Convert to positive for duration calculation
  } else {
    Serial.println("No rotation specified.");
    return;
  }

  // Calculate the duration for the specified number of revolutions
  rotationDuration = revolutions * oneRevolutionTime;
  rotationStartTime = millis();
  isRotating = true;
  currentPwmValue = pwmValue;

  // Start the servo
  myServo.writeMicroseconds(pwmValue);
  Serial.printf("Started rotating %.2f revolutions. PWM: %d, Duration: %lu ms\n", revolutions, pwmValue, rotationDuration);
}

void stopRotation() {
  myServo.writeMicroseconds(stopPWM); // Stop the servo
  currentPwmValue = stopPWM;
  isRotating = false;

  unsigned long rotationEndTime = millis();
  float runtimeSeconds = (rotationEndTime - rotationStartTime) / 1000.0; // Convert to seconds
  Serial.printf("Servo stopped. Runtime: %.2f seconds\n", runtimeSeconds);
}

void startContinuousRotation(int pwmValue, unsigned long duration) {
  myServo.writeMicroseconds(pwmValue);
  currentPwmValue = pwmValue;
  isRotating = true;
  rotationStartTime = millis();
  rotationDuration = duration;

  if (pwmValue == maxCwPWM) {
    Serial.printf("Clockwise rotation started. Max runtime: %.2f seconds\n", duration / 1000.0);
  } else if (pwmValue == maxCcwPWM) {
    Serial.printf("Counterclockwise rotation started. Max runtime: %.2f seconds\n", duration / 1000.0);
  }
}

void loop() {
  // Check if the rotation duration has elapsed
  if (isRotating && (millis() - rotationStartTime >= rotationDuration)) {
    Serial.println("Rotation duration elapsed. Stopping the servo.");
    stopRotation();
  }

  // Check for serial input
  if (Serial.available()) {
    String input = Serial.readStringUntil('\n'); // Read input until newline
    input.trim(); // Remove whitespace

    // Handle commands
    if (input.toFloat() != 0) {
      float revolutions = input.toFloat();
      startSpecificRotation(revolutions); // Start rotation for specific revolutions
    } else if (input == "C") {
      startContinuousRotation(maxCwPWM, 30000); // Clockwise rotation with 30s max
    } else if (input == "W") {
      startContinuousRotation(maxCcwPWM, 25000); // Counterclockwise rotation with 25s max
    } else if (input == "S") {
      stopRotation(); // Stop immediately
    } else {
      Serial.println("Invalid command. Enter a number, 'C', 'W', or 'S'.");
    }
  }

  // Display current PWM value if the servo is rotating
  if (isRotating) {
    Serial.printf("Current PWM: %d\n", currentPwmValue);
    delay(1000); // Display PWM value every second
  }
}
