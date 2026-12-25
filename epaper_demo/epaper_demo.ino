// WeAct Studio e-Paper モジュール + ESP32 で絵を描くサンプル
//
// 必要なライブラリ: GxEPD2 (Adafruit GFX も一緒に入ります)
//
// 配線 (WeAct e-Paper 8ピン → ESP32 DevKit)
//   VCC  → 3V3   ※5V は不可
//   GND  → GND
//   SDA  → GPIO23 (MOSI)
//   SCL  → GPIO18 (SCK)
//   CS   → GPIO5
//   D/C  → GPIO17
//   RES  → GPIO16
//   BUSY → GPIO4

#include <SPI.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeSansBold9pt7b.h>

// ---- ピン設定 (SDA/SCL 以外は好きな GPIO に変更可) ----
#define PIN_CS    5
#define PIN_DC    17
#define PIN_RST   16
#define PIN_BUSY  4

// ---- パネル選択: 手持ちのモジュールに合わせて 1 つだけ有効にする ----
// #define PANEL GxEPD2_154_D67          // 1.54" 白黒 200x200
// #define PANEL GxEPD2_213_BN           // 2.13" 白黒 250x122
// #define PANEL GxEPD2_290_BS           // 2.9"  白黒 296x128
#define PANEL GxEPD2_370_GDEY037T03      // 3.7"  白黒 416x240
// #define PANEL GxEPD2_420_GDEY042T81   // 4.2"  白黒 400x300

GxEPD2_BW<PANEL, PANEL::HEIGHT> display(PANEL(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY));

// 16x16 のハート (1 = 黒)。画像を出したいときはこの形式の配列に変換して drawBitmap で描く
const unsigned char HEART_16x16[] PROGMEM = {
  0b00000000, 0b00000000,
  0b00011100, 0b00111000,
  0b00111110, 0b01111100,
  0b01111111, 0b11111110,
  0b01111111, 0b11111110,
  0b01111111, 0b11111110,
  0b01111111, 0b11111110,
  0b00111111, 0b11111100,
  0b00011111, 0b11111000,
  0b00001111, 0b11110000,
  0b00000111, 0b11100000,
  0b00000011, 0b11000000,
  0b00000001, 0b10000000,
  0b00000000, 0b00000000,
  0b00000000, 0b00000000,
  0b00000000, 0b00000000,
};

// 画面サイズに合わせて風景を描く
void drawScene() {
  const int16_t W = display.width();
  const int16_t H = display.height();
  const int16_t ground = H * 3 / 4;

  display.fillScreen(GxEPD_WHITE);

  // 太陽
  const int16_t r = H / 8;
  const int16_t sx = W - r * 5 / 2;
  const int16_t sy = r * 2;
  display.fillCircle(sx, sy, r, GxEPD_BLACK);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4;
    display.drawLine(sx + cos(a) * (r + 4), sy + sin(a) * (r + 4),
                     sx + cos(a) * (r + 10), sy + sin(a) * (r + 10), GxEPD_BLACK);
  }

  // 山 (塗りつぶし + 輪郭だけ)
  display.fillTriangle(0, ground, W / 4, ground - H / 2, W / 2, ground, GxEPD_BLACK);
  display.drawTriangle(W / 4, ground, W * 2 / 5, ground - H / 3, W * 3 / 5, ground, GxEPD_BLACK);

  // 家
  const int16_t hw = H / 3;
  const int16_t hh = H / 4;
  const int16_t hx = W * 13 / 20;
  const int16_t hy = ground - hh;
  display.fillRect(hx, hy, hw, hh, GxEPD_WHITE);
  display.drawRect(hx, hy, hw, hh, GxEPD_BLACK);
  display.fillTriangle(hx - 6, hy, hx + hw / 2, hy - hh / 2, hx + hw + 6, hy, GxEPD_BLACK);
  display.fillRect(hx + hw / 6, ground - hh / 2, hw / 4, hh / 2, GxEPD_BLACK);        // ドア
  display.drawRect(hx + hw * 7 / 12, hy + hh / 5, hw / 4, hw / 4, GxEPD_BLACK);       // 窓

  // 地面 (市松模様の点で疑似グレー)
  display.drawFastHLine(0, ground, W, GxEPD_BLACK);
  for (int16_t y = ground + 2; y < H; y += 2) {
    for (int16_t x = (y / 2) % 2 * 2; x < W; x += 4) {
      display.drawPixel(x, y, GxEPD_BLACK);
    }
  }

  // 文字とビットマップ
  display.setFont(&FreeSansBold9pt7b);
  display.setTextColor(GxEPD_BLACK);
  display.setCursor(28, 20);
  display.print("Hello e-Paper!");
  display.drawBitmap(6, 6, HEART_16x16, 16, 16, GxEPD_BLACK);
}

// カエルの顔を描く (240 ドットの高さを基準に、画面サイズに合わせて拡大縮小)
void drawFrog() {
  const int16_t W = display.width();
  const int16_t H = display.height();
  const float s = H / 240.0f;
  const int16_t cx = W / 2;
  const int16_t cy = H * 140 / 240;
  const int16_t line = max(2, (int)(3 * s));  // 輪郭線の太さ

  display.fillScreen(GxEPD_WHITE);

  // 水面とさざ波 (顔より先に描いて、顔で上書きする)
  const int16_t water = cy + 50 * s;
  display.drawFastHLine(0, water, W, GxEPD_BLACK);
  for (int i = 0; i < 6; i++) {
    int16_t x = (i * 2 + 1) * W / 12 - 15 * s + (i % 2) * 20 * s;
    int16_t y = water + (12 + (i % 3) * 12) * s;
    display.drawFastHLine(x, y, 30 * s, GxEPD_BLACK);
  }

  // 顔: 黒で塗ってから一回り小さく白で塗ると、太い輪郭線になる
  const int16_t hw = 220 * s, hh = 130 * s, hr = 60 * s;
  display.fillRoundRect(cx - hw / 2, cy - hh / 2, hw, hh, hr, GxEPD_BLACK);
  display.fillRoundRect(cx - hw / 2 + line, cy - hh / 2 + line, hw - line * 2, hh - line * 2, hr - line, GxEPD_WHITE);

  // 目 (左右)
  for (int side = -1; side <= 1; side += 2) {
    const int16_t ex = cx + side * 55 * s;
    const int16_t ey = cy - 60 * s;
    const int16_t er = 32 * s;
    display.fillCircle(ex, ey, er, GxEPD_BLACK);
    display.fillCircle(ex, ey, er - line, GxEPD_WHITE);
    display.fillCircle(ex, ey + 2 * s, 15 * s, GxEPD_BLACK);              // 瞳
    display.fillCircle(ex - 5 * s, ey - 4 * s, 4 * s, GxEPD_WHITE);       // ハイライト

    // 鼻の穴
    display.fillCircle(cx + side * 10 * s, cy - 12 * s, max(1, (int)(2.5f * s)), GxEPD_BLACK);

    // ほっぺ (市松模様の点で疑似グレー)
    const int16_t bx = cx + side * 82 * s;
    const int16_t by = cy + 18 * s;
    const int16_t br = 13 * s;
    for (int16_t y = -br; y <= br; y++) {
      for (int16_t x = -br; x <= br; x++) {
        if (x * x + y * y <= br * br && ((x + y) & 1) == 0) {
          display.drawPixel(bx + x, by + y, GxEPD_BLACK);
        }
      }
    }
  }

  // 口: 楕円の下半分を小さな円でなぞって太い曲線にする
  for (int deg = 15; deg <= 165; deg++) {
    float a = deg * PI / 180;
    display.fillCircle(cx + cos(a) * 72 * s, cy + 5 * s + sin(a) * 32 * s, line / 2, GxEPD_BLACK);
  }

  // 文字とビットマップ
  display.setFont(&FreeSansBold9pt7b);
  display.setTextColor(GxEPD_BLACK);
  display.setCursor(28, 20);
  display.print("Kero Kero!");
  display.drawBitmap(6, 6, HEART_16x16, 16, 16, GxEPD_BLACK);
}

void setup() {
  Serial.begin(115200);

  // WeAct のモジュールはリセットパルス 50ms で初期化する
  display.init(115200, true, 50, false);
  display.setRotation(1);  // 横向き (0〜3 で 90 度ずつ回転)

  // ページ単位で描画するので、描画処理はこのループの中に書く
  display.setFullWindow();
  display.firstPage();
  do {
    drawFrog();  // drawScene() に戻すと風景になる
  } while (display.nextPage());

  // 電源を切っても表示は残る。パネル保護のため必ずスリープさせる
  display.hibernate();
  Serial.println("done");
}

void loop() {
}
