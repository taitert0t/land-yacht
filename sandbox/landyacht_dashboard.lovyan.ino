#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

void setup() {
  Serial.begin(115200);
  pinMode(21, OUTPUT);
  digitalWrite(21, HIGH);

  tft.init();
  tft.setRotation(1);
    tft.invertDisplay(true);

  tft.fillScreen(TFT_BLACK);
  tft.fillRect(0, 0, tft.width(), 8, TFT_RED);
  tft.fillRect(0, tft.height()-8, tft.width(), 8, TFT_RED);
  tft.fillRect(0, 0, 8, tft.height(), TFT_RED);
  tft.fillRect(tft.width()-8, 0, 8, tft.height(), TFT_RED);

  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextSize(2);
  tft.setCursor(20, 20);
  tft.print("ABCDE 12345");
  tft.setCursor(20, 50);
  tft.print("RED border?");
  tft.setCursor(20, 80);
  tft.print("WHITE text?");
  tft.setCursor(20, 110);
  tft.print("BLACK background?");
}

void loop() {}