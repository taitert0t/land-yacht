#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_MPU6050.h>

// Create an MPU6050 object
Adafruit_MPU6050 mpu;

void setup() {
  Serial.begin(115200);
  while (!Serial)
    delay(10); // Wait for Serial Monitor

  Serial.println("Initializing MPU6050...");

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize the MPU6050
  if (!mpu.begin()) {
    Serial.println("Failed to find MPU6050 chip!");
    while (1) delay(10); // Halt if MPU6050 not found
  }

  Serial.println("MPU6050 Initialized!");
}

void loop() {
  sensors_event_t a; // Accelerometer event data
  mpu.getAccelerometerSensor()->getEvent(&a); // Fetch accelerometer data

  // Calculate Pitch (Front-Back) and Roll (Left-Right)
  float pitch = atan2(a.acceleration.x, sqrt(a.acceleration.y * a.acceleration.y + a.acceleration.z * a.acceleration.z)) * 57.2958; // RAD_TO_DEG
  float roll = atan2(a.acceleration.y, sqrt(a.acceleration.x * a.acceleration.x + a.acceleration.z * a.acceleration.z)) * 57.2958;  // RAD_TO_DEG

  // Prepare Front/Back Output
  String frontBack = pitch > 0 ? "Front: " + String((int)pitch) + "°" 
                               : pitch < 0 ? "Back: " + String((int)-pitch) + "°"
                                           : "Level";

  // Prepare Left/Right Output
  String leftRight = "Left: ";
  leftRight += roll < 0 ? String((int)-roll) + "°  " : "      "; // Add Left value or spaces
  leftRight += "Right: ";
  leftRight += roll > 0 ? String((int)roll) + "°" : ""; // Add Right value or leave blank

  // Print to Serial Monitor
  Serial.println(frontBack);
  Serial.println(leftRight);
  Serial.println(); // Add a blank line for readability

  delay(1000); // Adjust delay as needed
}
