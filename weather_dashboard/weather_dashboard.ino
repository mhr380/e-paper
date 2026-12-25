// 天気・気温・日付を日本語で表示する e-Paper ダッシュボード
// WeAct Studio 3.7" 白黒 (416x240) + ESP32
//
// 起動 → Wi-Fi 接続 → 時刻合わせ (NTP) → 気象庁から天気取得 → 描画 → ディープスリープ
// を UPDATE_MINUTES ごとに繰り返す。設定は config.h、Wi-Fi の設定は secrets.h。
//
// 必要なライブラリ: GxEPD2, ArduinoJson
// 配線: ESP32 DevKit    CS=5,  D/C=17, RES=16, BUSY=4,  SDA=23,  SCL=18
//       XIAO ESP32C3    CS=D3, D/C=D2, RES=D1, BUSY=D4, SDA=D10, SCL=D8

#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <GxEPD2_BW.h>
#include <driver/gpio.h>

#include "config.h"
#include "secrets.h"  // Wi-Fi の設定。secrets.example.h をコピーして作る
#include "jpfont.h"

// ピン設定はボードの種類で自動的に切り替わる
#if CONFIG_IDF_TARGET_ESP32C3
// Seeed XIAO ESP32C3 (SCL → D8, SDA → D10)
#define PIN_CS    D3
#define PIN_DC    D2
#define PIN_RST   D1
#define PIN_BUSY  D4
// 電池残量を表示したいときは、分圧回路を付けて下の 2 行を有効にする (付けないなら無効のまま)
//   BAT+ ──[1MΩ]──┬──[1MΩ]── GND の中点を A0 (D0) へ。中点と GND の間に 0.1µF
// #define PIN_BATTERY      A0
// #define BATTERY_DIVIDER  2.0f   // (上側の抵抗 + 下側の抵抗) / 下側の抵抗
#else
// ESP32 DevKit (SCL → GPIO18, SDA → GPIO23)
#define PIN_CS    5
#define PIN_DC    17
#define PIN_RST   16
#define PIN_BUSY  4
#endif

#define PANEL GxEPD2_370_GDEY037T03
GxEPD2_BW<PANEL, PANEL::HEIGHT> display(PANEL(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY));

enum Icon { ICON_SUN, ICON_MOON, ICON_PARTLY, ICON_CLOUD, ICON_RAIN, ICON_SNOW, ICON_THUNDER };

#define HOUR_SLOTS 6  // 画面下に並べる 3 時間ごとの予報の数

// ふだんは点滅しない部分更新。残像を消すための点滅する全面更新は、1 日 1 回この時刻 (時) を過ぎた最初の更新で行う
#define FULL_REFRESH_HOUR 3
// 最後に全面更新した「日」。ディープスリープをまたいで覚えておく (日付は FULL_REFRESH_HOUR に切り替わる)
RTC_DATA_ATTR int lastFullRefreshDay = -1;

// 動作確認用の記録。リセットしても消えない場所に置き、起動時にシリアルへ出す
// (PC からシリアルポートを開くと XIAO がリセットされるので、定期更新の様子はこうしないと見えない)
#define STATS_MAGIC 0x57A75001
RTC_NOINIT_ATTR uint32_t statsMagic;
RTC_NOINIT_ATTR uint32_t statsPartial;   // 部分更新した回数
RTC_NOINIT_ATTR uint32_t statsFull;      // 全面更新した回数
RTC_NOINIT_ATTR uint32_t statsLastMs;    // 最後の画面更新にかかった時間
RTC_NOINIT_ATTR uint32_t statsLastMode;  // 最後の更新が部分更新なら 1

struct Day {
  char label[20];  // "はれ" など。未取得なら空
  char sub[40];    // "のち くもり" など。なければ空
  Icon icon;
  float tmax;      // 不明なら NAN
  float tmin;
  int precip;      // 降水確率 (%)。不明なら -1
};

// 3 時間ごとの予報
struct Hour {
  int hour;        // 何時からの予報か (0〜23)
  Icon icon;
  float temp;      // 不明なら NAN
};

struct Weather {
  float temp;      // 現在の気温。不明なら NAN
  int humidity;    // 不明なら -1
  Day days[3];     // 今日・明日・明後日 (画面に出すのは今日だけ)
  Hour hours[HOUR_SLOTS];
  int hourCount;
};

// ---------- 日本語テキスト ----------

// UTF-8 の文字列から 1 文字取り出して p を進める
uint16_t nextCodepoint(const char*& p) {
  uint8_t c = *p++;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0) {
    uint16_t cp = (c & 0x1F) << 6;
    cp |= (*p++ & 0x3F);
    return cp;
  }
  if ((c & 0xF0) == 0xE0) {
    uint16_t cp = (c & 0x0F) << 12;
    cp |= (*p++ & 0x3F) << 6;
    cp |= (*p++ & 0x3F);
    return cp;
  }
  while ((*p & 0xC0) == 0x80) p++;  // BMP 外は非対応
  return '?';
}

const JpGlyph* findGlyph(const JpFont& font, uint16_t code) {
  int lo = 0, hi = font.count - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    uint16_t c = font.glyphs[mid].code;
    if (c == code) return &font.glyphs[mid];
    if (c < code) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

int textWidth(const JpFont& font, const char* text) {
  int w = 0;
  while (*text) {
    const JpGlyph* g = findGlyph(font, nextCodepoint(text));
    if (g) w += g->width;
  }
  return w;
}

// (x, y) を左上として文字列を描き、描いた幅を返す。フォントにない文字は飛ばす
int drawText(const JpFont& font, int x, int y, const char* text) {
  int x0 = x;
  while (*text) {
    const JpGlyph* g = findGlyph(font, nextCodepoint(text));
    if (!g) continue;
    display.drawBitmap(x, y, font.bitmap + g->offset, g->width, font.height, GxEPD_BLACK);
    x += g->width;
  }
  return x - x0;
}

void drawTextRight(const JpFont& font, int xRight, int y, const char* text) {
  drawText(font, xRight - textWidth(font, text), y, text);
}

void drawTextCentered(const JpFont& font, int xCenter, int y, const char* text) {
  drawText(font, xCenter - textWidth(font, text) / 2, y, text);
}

// ---------- 天気アイコン ----------

void thickLine(float x0, float y0, float x1, float y1, int r) {
  int steps = max(fabs(x1 - x0), fabs(y1 - y0)) + 1;
  for (int i = 0; i <= steps; i++) {
    float t = (float)i / steps;
    display.fillCircle(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, r, GxEPD_BLACK);
  }
}

void drawSun(int cx, int cy, float s) {
  int lw = max(1, (int)(s / 28));
  display.fillCircle(cx, cy, s * 0.22f, GxEPD_BLACK);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4;
    thickLine(cx + cos(a) * s * 0.31f, cy + sin(a) * s * 0.31f,
              cx + cos(a) * s * 0.43f, cy + sin(a) * s * 0.43f, lw);
  }
}

// 白抜きの雲。黒で描いてから一回り小さく白で塗って輪郭線にする
void drawCloud(int cx, int cy, float s) {
  int lw = max(2, (int)(s / 20));
  for (int pass = 0; pass < 2; pass++) {
    int d = pass ? lw : 0;
    uint16_t color = pass ? GxEPD_WHITE : GxEPD_BLACK;
    display.fillCircle(cx - s * 0.22f, cy + s * 0.02f, s * 0.20f - d, color);
    display.fillCircle(cx + s * 0.02f, cy - s * 0.10f, s * 0.27f - d, color);
    display.fillCircle(cx + s * 0.27f, cy + s * 0.04f, s * 0.18f - d, color);
    display.fillRoundRect(cx - s * 0.42f + d, cy + d, s * 0.87f - d * 2, s * 0.24f - d * 2,
                          max(1.0f, s * 0.12f - d), color);
  }
}

void drawIcon(Icon icon, int cx, int cy, float s) {
  int lw = max(1, (int)(s / 28));
  switch (icon) {
    case ICON_SUN:
      drawSun(cx, cy, s);
      break;
    case ICON_MOON:
      // 黒い円を、ずらした白い円で欠けさせて三日月にする
      display.fillCircle(cx, cy, s * 0.34f, GxEPD_BLACK);
      display.fillCircle(cx + s * 0.16f, cy - s * 0.10f, s * 0.29f, GxEPD_WHITE);
      break;
    case ICON_PARTLY:
      drawSun(cx + s * 0.18f, cy - s * 0.16f, s * 0.75f);
      drawCloud(cx - s * 0.06f, cy + s * 0.12f, s * 0.8f);
      break;
    case ICON_CLOUD:
      drawCloud(cx, cy + s * 0.05f, s);
      break;
    case ICON_RAIN:
      drawCloud(cx, cy - s * 0.12f, s * 0.9f);
      for (int i = -1; i <= 1; i++) {
        float x = cx + i * s * 0.22f + s * 0.04f;
        thickLine(x, cy + s * 0.20f, x - s * 0.08f, cy + s * 0.40f, lw);
      }
      break;
    case ICON_SNOW:
      drawCloud(cx, cy - s * 0.12f, s * 0.9f);
      for (int i = -1; i <= 1; i++) {
        display.fillCircle(cx + i * s * 0.22f, cy + s * (i == 0 ? 0.38f : 0.24f), max(1.0f, s * 0.045f), GxEPD_BLACK);
      }
      break;
    case ICON_THUNDER:
      drawCloud(cx, cy - s * 0.12f, s * 0.9f);
      display.fillTriangle(cx + s * 0.08f, cy + s * 0.12f, cx - s * 0.12f, cy + s * 0.33f,
                           cx + s * 0.04f, cy + s * 0.33f, GxEPD_BLACK);
      display.fillTriangle(cx - s * 0.04f, cy + s * 0.27f, cx + s * 0.14f, cy + s * 0.27f,
                           cx - s * 0.08f, cy + s * 0.50f, GxEPD_BLACK);
      break;
  }
}

// ---------- 天気の言葉 ----------

struct Kind {
  const char* word;   // 気象庁の予報文での書き方
  const char* name;   // 画面に出すひらがな
};
static const Kind KINDS[] = {
  { "晴れ",   "はれ" },
  { "くもり", "くもり" },
  { "雨",     "あめ" },
  { "雪",     "ゆき" },
};
enum { KIND_SUNNY, KIND_CLOUDY, KIND_RAIN, KIND_SNOW, KIND_COUNT };

// text の from 以降で最初に出てくる天気 (skip は除く) を探す。なければ -1
int findKind(const char* from, int skip, const char*& pos) {
  int found = -1;
  for (int k = 0; k < KIND_COUNT; k++) {
    if (k == skip) continue;
    const char* p = strstr(from, KINDS[k].word);
    if (p && (found < 0 || p < pos)) {
      found = k;
      pos = p;
    }
  }
  return found;
}

// 気象庁の予報文 ("くもり　時々　晴れ" など) を、ひらがなの表示 ("くもり" と "ときどき はれ") とアイコンにする
void summarize(const char* text, Day& day) {
  const char* p1 = nullptr;
  int first = findKind(text, -1, p1);
  if (first < 0) return;

  const char* p2 = nullptr;
  int second = findKind(p1, first, p2);
  const char* joint = "のち";
  if (second >= 0) {
    String between = String(p1).substring(0, p2 - p1);
    if (between.indexOf("所により") >= 0) second = -1;  // 一部地域だけの話は省く
    else if (between.indexOf("時々") >= 0) joint = "ときどき";
    else if (between.indexOf("一時") >= 0) joint = "いちじ";
  }

  strlcpy(day.label, KINDS[first].name, sizeof(day.label));
  if (second >= 0) snprintf(day.sub, sizeof(day.sub), "%s %s", joint, KINDS[second].name);

  switch (first) {
    case KIND_SUNNY:
      day.icon = second < 0 ? ICON_SUN : ICON_PARTLY;
      break;
    case KIND_CLOUDY:
      day.icon = second == KIND_SUNNY ? ICON_PARTLY
               : second == KIND_RAIN  ? ICON_RAIN
               : second == KIND_SNOW  ? ICON_SNOW
               : ICON_CLOUD;
      break;
    case KIND_RAIN:
      day.icon = strstr(text, "雷") ? ICON_THUNDER : ICON_RAIN;
      break;
    default:
      day.icon = ICON_SNOW;
  }
}

// 予報文がない日 (週間予報) は、天気コードの百の位から大まかに決める
void summarizeCode(const char* code, Day& day) {
  int kind = code[0] - '1';
  if (kind < 0 || kind >= KIND_COUNT) return;
  static const Icon ICONS[] = { ICON_SUN, ICON_CLOUD, ICON_RAIN, ICON_SNOW };
  strlcpy(day.label, KINDS[kind].name, sizeof(day.label));
  day.icon = ICONS[kind];
}

// 3 時間ごとの予報の天気 ("晴れ" "くもり" など) をアイコンにする。夜の晴れは月
Icon hourIcon(const char* weather, int hour) {
  if (strstr(weather, "雪")) return ICON_SNOW;
  if (strstr(weather, "雨")) return ICON_RAIN;
  if (strstr(weather, "晴")) return (hour >= 18 || hour < 6) ? ICON_MOON : ICON_SUN;
  return ICON_CLOUD;
}

// ---------- 画面 ----------

void formatPercent(char* buf, size_t size, const char* label, int value) {
  if (value < 0) snprintf(buf, size, "%s --%%", label);
  else snprintf(buf, size, "%s %d%%", label, value);
}

// 気温を整数の文字列にする。不明なら "--"
String tempText(float value) {
  return isnan(value) ? String("--") : String(value, 0);
}

// 電池マーク (幅 24 x 高さ 12)。中の塗りつぶしが残量
void drawBattery(int x, int y, int percent) {
  display.drawRect(x, y, 22, 12, GxEPD_BLACK);
  display.fillRect(x + 22, y + 3, 2, 6, GxEPD_BLACK);
  display.fillRect(x + 2, y + 2, 18 * constrain(percent, 0, 100) / 100, 8, GxEPD_BLACK);
}

// updated: 更新時刻 ("14:30")。batteryPercent: 電池残量。電池がなければ -1
void drawDashboard(const Weather& w, const struct tm& now, const char* updated, int batteryPercent) {
  static const char* WEEKDAYS[] = { "にち", "げつ", "か", "すい", "もく", "きん", "ど" };
  const int W = display.width();
  char buf[96];

  display.fillScreen(GxEPD_WHITE);

  // 上段: 日付と、右端に更新時刻 (電池があるときは電池マークと残量)
  snprintf(buf, sizeof(buf), "%dがつ%dにち(%s)", now.tm_mon + 1, now.tm_mday, WEEKDAYS[now.tm_wday]);
  drawText(FONT_M, 10, 6, buf);
  if (batteryPercent >= 0) {
    snprintf(buf, sizeof(buf), "%d%%", batteryPercent);
    int bx = W - 10 - textWidth(FONT_S, buf);
    drawText(FONT_S, bx, 14, buf);
    drawBattery(bx - 4 - 24, 18, batteryPercent);
  } else {
    // 時刻の下に「こうしん」を 2 段で、中心をそろえて出す
    const int cx = W - 10 - textWidth(FONT_S, "こうしん") / 2;
    drawTextCentered(FONT_S, cx, 2, updated);
    drawTextCentered(FONT_S, cx, 23, "こうしん");
  }
  display.fillRect(0, 46, W, 2, GxEPD_BLACK);

  // 中段左: 今日の天気
  const Day& today = w.days[0];
  if (today.label[0]) {
    drawIcon(today.icon, 75, 82, 60);
    drawTextCentered(FONT_M, 75, 112, today.label);
    drawTextCentered(FONT_S, 75, 146, today.sub);
  }

  // 中段右: 現在の気温と今日の予報
  if (isnan(w.temp)) strcpy(buf, "--");
  else snprintf(buf, sizeof(buf), "%.1f", w.temp);
  int x = 150 + drawText(FONT_L, 150, 50, buf);
  drawText(FONT_M, x + 4, 84, "ど");

  String tmax = tempText(today.tmax), tmin = tempText(today.tmin);
  snprintf(buf, sizeof(buf), "さいこう %sど  さいてい %sど", tmax.c_str(), tmin.c_str());
  if (textWidth(FONT_S, buf) > W - 10 - 152) {
    // 氷点下の 2 桁などで幅が足りないときは短い書き方にする
    snprintf(buf, sizeof(buf), "さいこう %s° さいてい %s°", tmax.c_str(), tmin.c_str());
  }
  drawText(FONT_S, 152, 124, buf);
  formatPercent(buf, sizeof(buf), "あめのかくりつ", today.precip);
  drawText(FONT_S, 152, 146, buf);

  // 下段: 3 時間ごとの天気と気温
  display.drawFastHLine(0, 170, W, GxEPD_BLACK);
  const int colW = W / HOUR_SLOTS;
  for (int i = 0; i < w.hourCount; i++) {
    const Hour& h = w.hours[i];
    const int cx = colW * i + colW / 2;
    snprintf(buf, sizeof(buf), "%dじ", h.hour);
    drawTextCentered(FONT_S, cx, 172, buf);
    drawIcon(h.icon, cx, 205, 24);
    snprintf(buf, sizeof(buf), "%sど", tempText(h.temp).c_str());
    drawTextCentered(FONT_S, cx, 218, buf);
  }
}

void drawMessage(const char* message) {
  display.fillScreen(GxEPD_WHITE);
  drawTextCentered(FONT_M, display.width() / 2, display.height() / 2 - FONT_M.height / 2, message);
}

// draw() の中身を画面に出す。partial が true なら点滅しない部分更新、false なら点滅する全面更新
template <typename F>
void show(F draw, bool partial = false) {
  if (partial) display.setPartialWindow(0, 0, display.width(), display.height());
  else display.setFullWindow();
  display.firstPage();
  do {
    draw();
  } while (display.nextPage());
  // 部分更新は「前の画面」をパネルが覚えている必要があるので、完全なスリープ (hibernate) にはせず
  // 駆動電源だけ切る
  display.powerOff();
}

// ---------- ネットワーク ----------

bool connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(500);  // 最大 20 秒
  if (WiFi.status() == WL_CONNECTED) return true;

  // 原因調査用: 状態コードと、ESP32 から見えているアクセスポイントをシリアルに出す
  Serial.printf("WiFi status=%d, target SSID=\"%s\"\n", WiFi.status(), WIFI_SSID);
  WiFi.disconnect();
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; i++) {
    Serial.printf("  AP: \"%s\" ch=%d rssi=%d\n", WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i));
  }
  Serial.printf("scan end (%d found)\n", n);
  return false;
}

// 接続に失敗することがあるので 3 回まで試す
bool httpGet(const String& url, String& body) {
  for (int attempt = 0; attempt < 3; attempt++) {
    WiFiClientSecure client;
    client.setInsecure();  // 証明書の検証を省略 (天気データなので簡易に)
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(client, url)) return false;
    int status = http.GET();
    if (status == HTTP_CODE_OK) {
      body = http.getString();
      http.end();
      return true;
    }
    Serial.printf("HTTP %d: %s\n", status, url.c_str());
    http.end();
    delay(500);
  }
  return false;
}

bool getJson(const String& url, JsonDocument& doc) {
  String body;
  if (!httpGet(url, body)) return false;
  DeserializationError err = deserializeJson(doc, body);
  if (err) Serial.printf("JSON error (%s): %s\n", err.c_str(), url.c_str());
  return !err;
}

// 気象庁の値は "11" のような文字列で、未発表だと "" になる
bool readNumber(JsonVariant v, float& out) {
  const char* s = v | "";
  if (!*s) return false;
  out = atof(s);
  return true;
}

// areas の中から code の地域を探す。なければ先頭
JsonObject findArea(JsonArray areas, const char* code) {
  for (JsonObject a : areas) {
    if (strcmp(a["area"]["code"] | "", code) == 0) return a;
  }
  return areas[0];
}

// "2026-11-18T17:00:00+09:00" が今日から何日目か (0〜2)。範囲外は -1
int dayIndex(const char* time, const char dates[3][11]) {
  for (int i = 0; i < 3; i++) {
    if (strncmp(time, dates[i], 10) == 0) return i;
  }
  return -1;
}

// 天気予報 (今日〜明後日の天気・降水確率・最高/最低気温)
bool fetchForecast(Weather& w, const char dates[3][11]) {
  JsonDocument doc;
  if (!getJson(String("https://www.jma.go.jp/bosai/forecast/data/forecast/") + JMA_OFFICE + ".json", doc)) return false;

  // 短期予報: 天気の文章
  JsonObject series = doc[0]["timeSeries"][0];
  JsonObject area = findArea(series["areas"], JMA_AREA);
  JsonArray times = series["timeDefines"];
  for (size_t j = 0; j < times.size(); j++) {
    int d = dayIndex(times[j] | "", dates);
    if (d >= 0) summarize(area["weathers"][j] | "", w.days[d]);
  }

  // 短期予報: 6 時間ごとの降水確率 → その日の最大値
  series = doc[0]["timeSeries"][1];
  area = findArea(series["areas"], JMA_AREA);
  times = series["timeDefines"];
  for (size_t j = 0; j < times.size(); j++) {
    int d = dayIndex(times[j] | "", dates);
    float pop;
    if (d >= 0 && readNumber(area["pops"][j], pop)) w.days[d].precip = max(w.days[d].precip, (int)pop);
  }

  // 短期予報: 気温 (0 時の欄が最低、9 時の欄が最高)
  series = doc[0]["timeSeries"][2];
  area = findArea(series["areas"], JMA_AMEDAS);
  times = series["timeDefines"];
  for (size_t j = 0; j < times.size(); j++) {
    const char* time = times[j] | "";
    int d = dayIndex(time, dates);
    float t;
    if (d < 0 || !readNumber(area["temps"][j], t)) continue;
    if (strncmp(time + 11, "00", 2) == 0) w.days[d].tmin = t; else w.days[d].tmax = t;
  }
  // 朝を過ぎると今日の最低気温の欄には最高と同じ値が入るので、未発表として扱う
  if (w.days[0].tmin == w.days[0].tmax) w.days[0].tmin = NAN;

  // 週間予報: 短期予報で埋まらなかったところを補う
  series = doc[1]["timeSeries"][0];
  area = findArea(series["areas"], JMA_AREA);
  times = series["timeDefines"];
  for (size_t j = 0; j < times.size(); j++) {
    int d = dayIndex(times[j] | "", dates);
    if (d < 0) continue;
    float pop;
    if (!w.days[d].label[0]) summarizeCode(area["weatherCodes"][j] | "", w.days[d]);
    if (w.days[d].precip < 0 && readNumber(area["pops"][j], pop)) w.days[d].precip = pop;
  }
  series = doc[1]["timeSeries"][1];
  area = findArea(series["areas"], JMA_AMEDAS);
  times = series["timeDefines"];
  for (size_t j = 0; j < times.size(); j++) {
    int d = dayIndex(times[j] | "", dates);
    if (d < 0) continue;
    if (isnan(w.days[d].tmin)) readNumber(area["tempsMin"][j], w.days[d].tmin);
    if (isnan(w.days[d].tmax)) readNumber(area["tempsMax"][j], w.days[d].tmax);
  }

  return w.days[0].label[0] || w.days[1].label[0];
}

// アメダスの最新の観測値 (現在の気温・湿度、今日これまでの最高/最低)
bool fetchAmedas(Weather& w) {
  String latest;  // "2026-11-18T21:10:00+09:00"
  if (!httpGet("https://www.jma.go.jp/bosai/amedas/data/latest_time.txt", latest) || latest.length() < 13) return false;

  // 観測値は 3 時間ごとのファイルに分かれている
  char block[16];
  snprintf(block, sizeof(block), "%s%s%s_%02d", latest.substring(0, 4).c_str(), latest.substring(5, 7).c_str(),
           latest.substring(8, 10).c_str(), (int)(latest.substring(11, 13).toInt() / 3 * 3));
  JsonDocument doc;
  if (!getJson(String("https://www.jma.go.jp/bosai/amedas/data/point/") + JMA_AMEDAS + "/" + block + ".json", doc)) return false;

  JsonObject newest;
  const char* newestKey = "";
  for (JsonPair kv : doc.as<JsonObject>()) {
    if (strcmp(kv.key().c_str(), newestKey) > 0) {
      newestKey = kv.key().c_str();
      newest = kv.value();
    }
  }
  if (newest.isNull()) return false;

  w.temp = newest["temp"][0] | NAN;
  w.humidity = newest["humidity"][0] | -1;
  if (isnan(w.days[0].tmax)) w.days[0].tmax = newest["maxTemp"][0] | NAN;
  if (isnan(w.days[0].tmin)) w.days[0].tmin = newest["minTemp"][0] | NAN;
  return true;
}

// "2026-12-25T18:00:00+09:00" を時刻に直す。hour にはその「時」を入れる。読めなければ 0
time_t parseTime(const char* text, int& hour) {
  int y, mo, d;
  if (sscanf(text, "%d-%d-%dT%d", &y, &mo, &d, &hour) != 4) return 0;
  struct tm t = {};
  t.tm_year = y - 1900;
  t.tm_mon = mo - 1;
  t.tm_mday = d;
  t.tm_hour = hour;
  return mktime(&t);
}

// 時系列予報 (3 時間ごとの天気と気温)。今の時間帯から HOUR_SLOTS 個ぶん取り出す
bool fetchHourly(Weather& w) {
  JsonDocument doc;
  if (!getJson(String("https://www.jma.go.jp/bosai/jmatile/data/wdist/VPFD/") + JMA_AREA + ".json", doc)) return false;

  JsonArray times = doc["areaTimeSeries"]["timeDefines"];
  JsonArray weathers = doc["areaTimeSeries"]["weather"];
  JsonArray pointTimes = doc["pointTimeSeries"]["timeDefines"];
  JsonArray temps = doc["pointTimeSeries"]["temperature"];
  const time_t current = time(nullptr);

  for (size_t i = 0; i < times.size() && w.hourCount < HOUR_SLOTS; i++) {
    const char* start = times[i]["dateTime"] | "";
    int hour;
    time_t t = parseTime(start, hour);
    if (t == 0 || t + 3 * 3600 <= current) continue;  // もう終わった時間帯

    Hour& h = w.hours[w.hourCount++];
    h.hour = hour;
    h.icon = hourIcon(weathers[i] | "", hour);
    h.temp = NAN;
    // 気温は別の表にあるので、同じ時刻の欄を探す
    for (size_t j = 0; j < pointTimes.size(); j++) {
      if (strcmp(pointTimes[j]["dateTime"] | "", start) == 0) {
        h.temp = temps[j] | NAN;
        break;
      }
    }
  }
  return w.hourCount > 0;
}

bool fetchWeather(Weather& w, const struct tm& now) {
  // 今日・明日・明後日の日付 ("2026-11-18")
  char dates[3][11];
  for (int i = 0; i < 3; i++) {
    struct tm t = now;
    t.tm_mday += i;
    mktime(&t);
    strftime(dates[i], sizeof(dates[i]), "%Y-%m-%d", &t);
  }

  w.temp = NAN;
  w.humidity = -1;
  w.hourCount = 0;
  for (Day& d : w.days) d = { "", "", ICON_CLOUD, NAN, NAN, -1 };

  if (!fetchForecast(w, dates)) return false;
  if (!fetchHourly(w)) Serial.println("hourly forecast failed");
  if (!fetchAmedas(w)) Serial.println("AMeDAS failed (forecast only)");
  return true;
}

// 電池残量 (%) を返す。電池や分圧回路がつながっていなければ -1
int readBatteryPercent() {
#ifdef PIN_BATTERY
  analogSetPinAttenuation(PIN_BATTERY, ADC_11db);  // 約 2.5V まで測れる設定
  uint32_t sum = 0, lo = UINT32_MAX, hi = 0;
  for (int i = 0; i < 16; i++) {
    uint32_t mv = analogReadMilliVolts(PIN_BATTERY);
    sum += mv;
    lo = min(lo, mv);
    hi = max(hi, mv);
    delay(2);
  }
  float volts = sum / 16.0f * BATTERY_DIVIDER / 1000.0f;
  Serial.printf("battery: %.2fV (pin %lu-%lumV)\n", volts, (unsigned long)lo, (unsigned long)hi);
  if (volts < 2.5f) return -1;  // ピンが浮いているときの値

  // リポ 1 セルの電圧と残量の目安 (電圧は残量に比例しないので表で換算する)
  static const struct { float volts; int percent; } TABLE[] = {
    { 4.20f, 100 }, { 4.06f, 90 }, { 3.98f, 80 }, { 3.92f, 70 }, { 3.87f, 60 }, { 3.82f, 50 },
    { 3.79f, 40 },  { 3.77f, 30 }, { 3.74f, 20 }, { 3.68f, 10 }, { 3.45f, 5 },  { 3.00f, 0 },
  };
  const int n = sizeof(TABLE) / sizeof(TABLE[0]);
  if (volts >= TABLE[0].volts) return 100;
  for (int i = 1; i < n; i++) {
    if (volts >= TABLE[i].volts) {
      float t = (volts - TABLE[i].volts) / (TABLE[i - 1].volts - TABLE[i].volts);
      return TABLE[i].percent + t * (TABLE[i - 1].percent - TABLE[i].percent) + 0.5f;
    }
  }
  return 0;
#else
  return -1;
#endif
}

void sleepMinutes(int minutes) {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  // RESET ボタンや電源投入で起動したときは、すぐには眠らない。XIAO はスリープ中 USB が切れて
  // 書き込めないので、RESET を押せばこの間に書き込める (定期更新での起動では待たない)
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_TIMER) {
    Serial.println("waiting 20s for upload");
    delay(20000);
  }
  // スリープ中にパネルがリセットされて画面の記憶が消えないよう、リセット線を HIGH のまま保つ
  gpio_hold_en((gpio_num_t)PIN_RST);
  gpio_deep_sleep_hold_en();
  Serial.printf("sleep %d min\n", minutes);
  Serial.flush();
  esp_sleep_enable_timer_wakeup((uint64_t)minutes * 60 * 1000000ULL);
  esp_deep_sleep_start();
}

void setup() {
  Serial.begin(115200);

  // Wi-Fi や画面を使い始めると電圧が下がるので、その前に測る
  int battery = readBatteryPercent();

  // 定期更新で起きたときは、パネルが前の画面を覚えているので初期化の全面書き換えを省く。
  // RESET や電源投入のときは、一度まっさらにしてから描く
  const bool timerWake = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
  if (statsMagic != STATS_MAGIC) {
    statsMagic = STATS_MAGIC;
    statsPartial = statsFull = statsLastMs = statsLastMode = 0;
  }
  Serial.printf("stats: partial=%lu full=%lu last=%s %lums\n", (unsigned long)statsPartial, (unsigned long)statsFull,
                statsLastMode ? "partial" : "full", (unsigned long)statsLastMs);
  gpio_hold_dis((gpio_num_t)PIN_RST);
  display.init(115200, !timerWake, 50, false);
  display.setRotation(1);

  // Wi-Fi 未設定のときは、レイアウト確認用のサンプルを出して止まる
  if (strcmp(WIFI_SSID, "YOUR_SSID") == 0) {
    Weather sample = { 18.5f, 55, {
      { "はれ", "ときどき くもり", ICON_PARTLY, 21, 12, 20 },
      { "あめ", "", ICON_RAIN, 17, 11, 80 },
      { "はれ", "", ICON_SUN, 19, 9, 0 },
    }, {
      { 9, ICON_SUN, 14 }, { 12, ICON_SUN, 20 }, { 15, ICON_CLOUD, 19 },
      { 18, ICON_RAIN, 16 }, { 21, ICON_CLOUD, 14 }, { 0, ICON_MOON, 12 },
    }, HOUR_SLOTS };
    struct tm now = {};
    now.tm_mon = 10;
    now.tm_mday = 18;
    now.tm_wday = 3;
    show([&] { drawDashboard(sample, now, "--:--", battery); });
    Serial.println("sample shown (set WIFI_SSID in secrets.h)");
    return;
  }

  if (!connectWiFi()) {
    Serial.println("WiFi failed");
    show([] { drawMessage("Wi-Fiに つながりません"); });
    sleepMinutes(5);
  }

  // 日本時間に合わせる
  configTzTime("JST-9", "ntp.nict.jp", "pool.ntp.org");
  struct tm now;
  bool timeOk = getLocalTime(&now, 15000);

  Weather weather;
  if (!timeOk || !fetchWeather(weather, now)) {
    Serial.println(timeOk ? "weather failed" : "NTP failed");
    show([] { drawMessage("てんきが わかりません"); });
    sleepMinutes(5);
  }

  const Day& d = weather.days[0];
  Serial.printf("today: icon=%d sub=%d max=%.0f min=%.0f pop=%d\n", d.icon, d.sub[0] != 0, d.tmax, d.tmin, d.precip);
  for (int i = 0; i < weather.hourCount; i++) {
    const Hour& h = weather.hours[i];
    Serial.printf("  %02d:00 icon=%d temp=%.0f\n", h.hour, h.icon, h.temp);
  }
  Serial.printf("now: %.1fC %d%%\n", weather.temp, weather.humidity);

  char updated[24];
  snprintf(updated, sizeof(updated), "%d:%02d", now.tm_hour, now.tm_min);
  // ふだんは点滅しない部分更新。残像が溜まるので、1 日 1 回 FULL_REFRESH_HOUR 時を過ぎたら全面更新で消す。
  // 時刻を FULL_REFRESH_HOUR 時間ぶん戻した日付を「日」とすると、その時刻に日が変わる
  struct tm shifted = now;
  shifted.tm_hour -= FULL_REFRESH_HOUR;
  mktime(&shifted);
  const int refreshDay = shifted.tm_year * 366 + shifted.tm_yday;
  const bool partial = timerWake && refreshDay == lastFullRefreshDay;
  if (!partial) lastFullRefreshDay = refreshDay;
  const uint32_t started = millis();
  show([&] { drawDashboard(weather, now, updated, battery); }, partial);
  statsLastMs = millis() - started;
  statsLastMode = partial;
  if (partial) statsPartial++; else statsFull++;
  Serial.printf("dashboard updated (%s, %lu ms)\n", partial ? "partial" : "full", (unsigned long)statsLastMs);

  sleepMinutes(UPDATE_MINUTES);
}

void loop() {
}
