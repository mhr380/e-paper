// バッテリー電圧の読み取りテスト (XIAO ESP32C3)
// BAT+ ──[1MΩ]──┬──[1MΩ]── GND、中点を D0 (A0) へ。中点と GND の間に 0.1µF

#define PIN_BATTERY    A0
#define DIVIDER_RATIO  2.0f   // (上側の抵抗 + 下側の抵抗) / 下側の抵抗

void setup() {
  Serial.begin(115200);
  analogSetPinAttenuation(PIN_BATTERY, ADC_11db);  // 約 2.5V まで測れる設定
}

void loop() {
  // 16 回読んで平均する
  uint32_t sum = 0;
  uint32_t lo = UINT32_MAX, hi = 0;
  for (int i = 0; i < 16; i++) {
    uint32_t mv = analogReadMilliVolts(PIN_BATTERY);
    sum += mv;
    lo = min(lo, mv);
    hi = max(hi, mv);
    delay(2);
  }
  float pin = sum / 16.0f;
  Serial.printf("pin=%.0fmV (min %lu, max %lu)  battery=%.2fV\n", pin, (unsigned long)lo, (unsigned long)hi,
                pin * DIVIDER_RATIO / 1000.0f);
  delay(1000);
}
