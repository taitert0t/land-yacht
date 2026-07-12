#include <Wire.h>
#include <U8g2lib.h>
#include <DHT.h>

// OLED Configuration
U8G2_SSD1309_128X64_NONAME2_F_HW_I2C u8g2(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// DHT22 Configuration
#define DHTPIN 9       // GPIO9 (Change to your actual pin)
#define DHTTYPE DHT22  // DHT 22 (AM2302)
DHT dht(DHTPIN, DHTTYPE);

void setup() {
  Serial.begin(115200);

  // Initialize I2C on GPIO7 (SDA) and GPIO8 (SCL)
  Wire.begin(7, 8);

  // Initialize OLED
  u8g2.begin();
  Serial.println("OLED initialized!");

  // Initialize DHT22
  dht.begin();
  Serial.println("DHT22 initialized!");
}

void loop() {
  // Read temperature and humidity
  float temperature = dht.readTemperature(); // Celsius by default
  float humidity = dht.readHumidity();

  // Check for read errors
  if (isnan(temperature) || isnan(humidity)) {
    Serial.println("Failed to read from DHT22 sensor!");
    return; // Skip this loop iteration
  }

  // Clear OLED buffer
  u8g2.clearBuffer();

  // Display "Temperature" on OLED
  u8g2.setFont(u8g2_font_ncenB08_tr); // Set readable font
  u8g2.setCursor(0, 20);
  u8g2.print("Temp: ");
  u8g2.print(temperature, 1); // One decimal place
  u8g2.print(" C");

  // Display "Humidity" on OLED
  u8g2.setCursor(0, 40);
  u8g2.print("Humidity: ");
  u8g2.print(humidity, 1); // One decimal place
  u8g2.print(" %");

  // Update OLED display
  u8g2.sendBuffer();

  // Print to Serial Monitor (for debugging)
  Serial.print("Temperature: ");
  Serial.print(temperature);
  Serial.print(" C, Humidity: ");
  Serial.print(humidity);
  Serial.println(" %");

  delay(2000); // Update every 2 seconds
}
