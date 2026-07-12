// Fuel Sender Test Script for ESP32-S3

// Pin Definitions
#define FUEL_SENSOR_PIN 4

// Calibration factor for ADC voltage adjustment
float calibrationFactor = 1.0; // Adjust this to fine-tune voltage calculation

void setup() {
  Serial.begin(115200); // Start serial communication
  pinMode(FUEL_SENSOR_PIN, INPUT); // Set fuel sensor pin as input
  analogSetAttenuation(ADC_11db);  // Set ADC range to 0–3.3V
}

void loop() {
  int rawADC = analogRead(FUEL_SENSOR_PIN);  // Read raw ADC value
  float voltage = rawADC * (3.3 / 4095.0) * calibrationFactor;  // Convert ADC to voltage

  // Use the 100Ω pull-up resistor
  float pullUpResistor = 100.0; // Pull-up resistor value in ohms

  // Calculate the resistance of the fuel sender
  float senderResistance = pullUpResistor * ((voltage / (3.3 - voltage)));

  // Map resistance to percentage based on a 0–90Ω sender range, with a buffer
  float fuelLevel = (senderResistance - 10) / 80.0 * 100.0; // Adjust range to 10–90Ω
  fuelLevel = constrain(fuelLevel, 0, 100); // Clamp values between 0 and 100

  // Output all results to Serial Monitor
  Serial.print("Raw ADC: "); Serial.print(rawADC);
  Serial.print(" | Voltage: "); Serial.print(voltage, 3);
  Serial.print(" | Resistance: "); Serial.print(senderResistance, 1);
  Serial.print(" | Fuel Level: "); Serial.println(fuelLevel, 1);

  delay(100); // Update every 500ms
}
