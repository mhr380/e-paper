// e-Paper 配線診断用スケッチ (ライブラリ不使用)
// BUSY ピンの状態と、リセット / コマンド送信に対するパネルの反応をシリアルに出す

#include <SPI.h>

#define PIN_CS    5
#define PIN_DC    17
#define PIN_RST   16
#define PIN_BUSY  4

void cmd(uint8_t c) {
  digitalWrite(PIN_DC, LOW);
  digitalWrite(PIN_CS, LOW);
  SPI.transfer(c);
  digitalWrite(PIN_CS, HIGH);
  digitalWrite(PIN_DC, HIGH);
}

void data(uint8_t d) {
  digitalWrite(PIN_CS, LOW);
  SPI.transfer(d);
  digitalWrite(PIN_CS, HIGH);
}

// BUSY が HIGH になるのを waitMs まで待ち、HIGH だった時間 (ms) を返す。HIGH にならなければ -1
long busyHighMs(uint32_t waitMs, uint32_t timeoutMs) {
  uint32_t t0 = millis();
  while (digitalRead(PIN_BUSY) == LOW) {
    if (millis() - t0 > waitMs) return -1;
  }
  uint32_t t1 = millis();
  while (digitalRead(PIN_BUSY) == HIGH) {
    if (millis() - t1 > timeoutMs) break;
  }
  return millis() - t1;
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("--- diag start ---");

  // 1. BUSY 線がパネルに駆動されているか (プルアップ/プルダウンに追従するなら未接続)
  pinMode(PIN_BUSY, INPUT_PULLUP);
  delay(20);
  int up = digitalRead(PIN_BUSY);
  pinMode(PIN_BUSY, INPUT_PULLDOWN);
  delay(20);
  int down = digitalRead(PIN_BUSY);
  pinMode(PIN_BUSY, INPUT);
  Serial.printf("BUSY pullup=%d pulldown=%d\n", up, down);

  pinMode(PIN_CS, OUTPUT);
  pinMode(PIN_DC, OUTPUT);
  pinMode(PIN_RST, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  digitalWrite(PIN_DC, HIGH);

  // 2. ハードウェアリセット
  digitalWrite(PIN_RST, HIGH);
  delay(50);
  digitalWrite(PIN_RST, LOW);
  delay(50);
  Serial.printf("BUSY during reset=%d\n", digitalRead(PIN_BUSY));
  digitalWrite(PIN_RST, HIGH);
  Serial.printf("BUSY high after reset: %ld ms\n", busyHighMs(100, 2000));
  delay(100);

  // 3. ソフトウェアリセットコマンド (SPI が届いていれば BUSY が一瞬 HIGH になる)
  SPI.begin();
  SPI.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
  cmd(0x12);
  Serial.printf("BUSY high after SWRESET: %ld ms\n", busyHighMs(100, 2000));
  delay(100);

  // 4. 全画面リフレッシュ (届いていれば画面が点滅し、BUSY が 1 秒以上 HIGH になる)
  cmd(0x22);
  data(0xF7);
  cmd(0x20);
  Serial.printf("BUSY high after refresh: %ld ms\n", busyHighMs(200, 20000));

  SPI.endTransaction();
  Serial.println("--- diag end ---");
}

void loop() {
}
