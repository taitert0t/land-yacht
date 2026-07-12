#include <Adafruit_Sensor.h>
#include <DHT.h>
#include <DHT_U.h>

// Define the pin and type for the DHT sensor
#define DHTPIN 9        // GPIO pin where DHT is connected
#define DHTTYPE DHT22   // DHT 22 (AM2302)

// Initialize the DHT sensor
DHT dht(DHTPIN, DHTTYPE);

void setup() {
  Serial.begin(115200); // Start serial communication for debugging
  Serial.println(F("DHT22 Test!"));

  dht.begin(); // Initialize the sensor
}

void loop() {
  // Wait a few seconds between readings
  delay(2000);

  // Read temperature as Celsius (the default)
  float temperature = dht.readTemperature();
  // Read temperature as Fahrenheit (if preferred)
  float temperatureF = dht.readTemperature(true);
  // Read humidity
  float humidity = dht.readHumidity();

  // Check if any reads failed and exit early
  if (isnan(temperature) || isnan(humidity)) {
    Serial.println(F("Failed to read from DHT sensor!"));
    return;
  }

  // Compute heat index
  float heatIndex = dht.computeHeatIndex(temperature, humidity, false);

  // Print readings to Serial Monitor
  Serial.print(F("Humidity: "));
  Serial.print(humidity);
  Serial.print(F("%  Temperature: "));
  Serial.print(temperature);
  Serial.print(F("°C "));
  Serial.print(temperatureF);
  Serial.print(F("°F  Heat index: "));
  Serial.print(heatIndex);
  Serial.println(F("°C"));
}
