#pragma once

// PC-8801 バスマウス用のホストマウスキャプチャ (Bubilator88 と同じ仕様)。
//  - マウス有効時、クライアント領域のクリックでキャプチャ開始 (カーソル非表示・ロック)
//  - Control+Esc / (macOS) Command 単独タップ / メニュー表示 / フォーカス喪失 / 設定 OFF で解除
// Update() / IsCaptured() はメインスレッド専用。Consume*/GetButtons は
// エミュレーションスレッドから呼べる (atomic)。
namespace MouseCapture {

void Update(bool menuOpen, bool mouseEnabled);
bool IsCaptured();
// 解除に使った Esc をエミュレータへ渡さないための判定
bool SuppressEscape();

// エミュレーションスレッド用
void ConsumeMovement(long* dx, long* dy);
unsigned GetButtons();

}
