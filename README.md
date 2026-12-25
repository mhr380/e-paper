# e-Paper 天気ダッシュボード

ESP32 と電子ペーパーで作る、子供向けの天気ダッシュボードです。日付・今の気温・今日の天気と、3時間ごとの天気と気温を、すべてひらがなで表示します。

30分ごとに気象庁のデータを取りに行き、それ以外の時間はディープスリープするので、リポバッテリーで動かせます。

## 画面の内容

| 位置 | 内容 | 表示例 |
|---|---|---|
| 上段 | 日付と曜日、更新時刻 | 12がつ25にち(きん)　14:30 こうしん |
| 中段左 | 今日の天気のマークと名前 | はれ／ときどき くもり |
| 中段右 | 今の気温、最高・最低、降水確率 | 6.7ど／さいこう 9ど さいてい 5ど／あめのかくりつ 10% |
| 下段 | 3時間ごとの時刻・天気マーク・気温を6つ（18時間ぶん） | 18じ ☁ 6ど |

夜（18時〜朝6時）の晴れは、太陽ではなく月のマークになります。

## 必要なもの

- WeAct Studio 3.7インチ e-Paper モジュール（白黒、416x240）
- ESP32 ボード。次のどちらかに対応しています
  - Seeed Studio XIAO ESP32C3（電池で動かすならこちら）
  - ESP32 DevKit（ESP32-WROOM-32 系）
- 2.4GHz の Wi-Fi
- 電池で動かす場合: 3.7V のリポバッテリー（1セル、保護回路付き）

## 配線

| e-Paper | XIAO ESP32C3 | ESP32 DevKit |
|---|---|---|
| VCC | 3V3 | 3V3 |
| GND | GND | GND |
| SDA | D10 | GPIO23 |
| SCL | D8 | GPIO18 |
| CS | D3 | GPIO5 |
| D/C | D2 | GPIO17（TX2 と印字されていることがある） |
| RES | D1 | GPIO16（RX2 と印字されていることがある） |
| BUSY | D4 | GPIO4 |

VCC は必ず 3.3V につなぎます。5V は使えません。ピンの割り当ては、書き込み先のボードに応じてスケッチが自動で切り替えます。

### バッテリー（XIAO ESP32C3）

XIAO の裏面にある BAT+ と BAT- のパッドに、リポバッテリーの ＋ と − をはんだ付けします。逆接続の保護はないので、極性を間違えないでください。USB-C をつなぐと充電されます。

## セットアップ

[arduino-cli](https://arduino.github.io/arduino-cli/) を使います。

```sh
arduino-cli core install esp32:esp32
arduino-cli lib install GxEPD2 ArduinoJson
```

Wi-Fi の設定ファイルを、見本からコピーして作ります。

```sh
cp weather_dashboard/secrets.example.h weather_dashboard/secrets.h
```

`weather_dashboard/secrets.h` を開いて、SSID とパスワードを書き込みます。このファイルは `.gitignore` で除外してあります。`YOUR_SSID` のまま書き込むと、Wi-Fi につながずにサンプルの画面を表示します。

## 書き込み

```sh
# XIAO ESP32C3
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3 --upload --port COM4 weather_dashboard

# ESP32 DevKit
arduino-cli compile --fqbn esp32:esp32:esp32 --upload --port COM3 weather_dashboard
```

ポート名は `arduino-cli board list` で確認できます。VS Code では、`.vscode/tasks.json` のタスク「ESP32: コンパイルして書き込み」からも実行できます。

XIAO ESP32C3 は、ディープスリープ中は USB が切断されて PC から見えません。書き込むときは RESET ボタンを1回押してください。RESET で起動したときは、スリープに入る前に 20 秒待つので、その間に書き込めます。

## 設定

`weather_dashboard/config.h` で変更します。

| 項目 | 内容 | 初期値 |
|---|---|---|
| `JMA_OFFICE` | 気象庁の府県予報区コード | `130000`（東京都） |
| `JMA_AREA` | その中の地域コード | `130010`（東京地方） |
| `JMA_AMEDAS` | 今の気温を見るアメダス地点のコード | `44132`（東京） |
| `UPDATE_MINUTES` | 更新間隔（分） | `30` |

コードの一覧は、`config.h` のコメントにある URL で調べられます。

## 動作

- **更新の流れ**: 起動 → Wi-Fi 接続 → 時刻合わせ（NTP）→ 天気の取得 → 画面の書き換え → ディープスリープ、を繰り返します。
- **画面の書き換え**: ふだんは点滅しない部分更新です。残像を消すために、1日1回、午前3時を過ぎた最初の更新だけ、白黒に点滅する全面更新をします。RESET や電源投入の直後も全面更新です。時刻は `weather_dashboard.ino` の `FULL_REFRESH_HOUR` で変えられます。
- **失敗したとき**: Wi-Fi につながらないときは「Wi-Fiに つながりません」、天気が取れないときは「てんきが わかりません」と表示し、5分後にやり直します。
- **シリアルログ**: 115200bps で出力します。XIAO ESP32C3 は、PC からシリアルポートを開くとリセットされ、その回は全面更新になります。

### データの取得元

気象庁ホームページが配信している JSON を使っています。

- 天気予報（今日の天気、降水確率、最高・最低気温）
- 地域時系列予報（3時間ごとの天気と気温）
- アメダス（今の気温、今日これまでの最高・最低気温）

公式に仕様が公開された API ではないので、気象庁側の変更で動かなくなる可能性があります。

## フォント

画面の文字は、Windows に入っている BIZ UDPゴシックから必要な文字だけを 1bit のビットマップにしたものです（`weather_dashboard/jpfont.h`）。収録しているのは、英数字と記号、ひらがな全部、大きな数字です。

漢字やカタカナを表示したいときは、`tools/make_font.py` の `CHARS` に文字を足して作り直します。Python と Pillow が必要です。

```sh
python tools/make_font.py
```

## 電池残量の表示（オプション）

XIAO ESP32C3 には電池電圧を測る回路がないので、残量を表示するには分圧回路が必要です。

```
BAT+ ──[1MΩ]──┬──[1MΩ]── GND
              │
              ├── D0 (A0)
              │
           [0.1µF]
              │
             GND
```

回路を付けたら、`weather_dashboard.ino` の冒頭でコメントにしてある `PIN_BATTERY` と `BATTERY_DIVIDER` の2行を有効にします。画面右上が、更新時刻の代わりに電池マークと残量（%）になります。

## そのほかのスケッチ

| フォルダ | 内容 |
|---|---|
| `epaper_demo` | 図形・文字・ビットマップを描く最小のサンプル（ESP32 DevKit 用）。冒頭の `#define PANEL` で 1.54 / 2.13 / 2.9 / 3.7 / 4.2 インチの白黒パネルを選べます |
| `epaper_diag` | 表示が出ないときの配線診断（ESP32 DevKit 用）。BUSY ピンの状態と、リセットやコマンドへのパネルの反応をシリアルに出します |
| `battery_test` | 分圧回路で読んだ電池電圧を、1秒ごとにシリアルに出します（XIAO ESP32C3 用） |
