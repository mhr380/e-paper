// ダッシュボードの設定。自分の環境に合わせて書き換える (Wi-Fi の設定は secrets.h)
#pragma once

// 天気を取得する場所 (気象庁のコード)。初期値は東京
//   JMA_OFFICE: 府県予報区  JMA_AREA: その中の地域  (一覧: https://www.jma.go.jp/bosai/common/const/area.json)
//   JMA_AMEDAS: 気温を見るアメダス地点            (一覧: https://www.jma.go.jp/bosai/amedas/const/amedastable.json)
#define JMA_OFFICE  "130000"
#define JMA_AREA    "130010"
#define JMA_AMEDAS  "44132"

// 更新間隔 (分)。この間 ESP32 はディープスリープする
#define UPDATE_MINUTES  30
