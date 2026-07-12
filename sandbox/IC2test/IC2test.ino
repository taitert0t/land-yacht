#include <Wire.h>
#include <DHT.h>

// DHT22 settings
#define DHTPIN 4          // GPIO pin for DHT22 data line
#define DHTTYPE DHT22     // Define the DHT sensor type
DHT dht(DHTPIN, DHTTYPE); // Initialize the DHT object

void setup() {
  Serial.begin(115200);             // Start serial communication
  Serial.println("Setup started...");

  // Initialize I2C with custom SDA and SCL pins
  Wire.begin(8, 10);                // Use GPIO 8 (SDA) and GPIO 10 (SCL)
  Serial.println("I2C initialized.");

  // I2C Scanner
  Serial.println("\nI2C Scanner starting...");
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.print("I2C device found at address 0x");
      if (address < 16) Serial.print("0"); // Pad single-digit hex addresses
      Serial.println(address, HEX);
      delay(10);
    }
  }
  Serial.println("I2C scan complete.");

  // Initialize the DHT22 sensor
  Serial.println("Initializing DHT22...");
  dht.begin();
  Serial.println("DHT22 initialized.");
}

void loop() {
  // Read temperature and humidity from DHT22
  Serial.println("Reading DHT22 data...");
  float temperature = dht.readTemperature();
  float humidity = dht.readHumidity();

  // Check if the readings are valid
  if (isnan(temperature) || isnan(humidity)) {
    Serial.println("Failed to read from DHT sensor!");
  } else {
    Serial.print("Temperature: ");
    Serial.print(temperature);
    Serial.println("°C");

    Serial.print("Humidity: ");
    Serial.print(humidity);
    Serial.println("%");
  }

  delay(2000); // Wait 2 seconds between readings
}
