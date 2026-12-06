#include "mouse_capture.h"
#include "raylib.h"
#include <atomic>
#include <cmath>

namespace MouseCapture {

namespace {
// ステータスバーの高さ (disk_dialog.cpp の右クリック判定と同じ値)
constexpr int kStatusBarHeight = 24;

bool captured = false;
bool suppressEsc = false;
bool commandArmed = false;
bool ignoreLeftUntilUp = false;  // キャプチャ開始のクリックはゲームへ渡さない
int skipFrames = 0;              // カーソルロック直後の座標ジャンプ対策
float remX = 0.0f, remY = 0.0f;

std::atomic<long> accX{0}, accY{0};
std::atomic<unsigned> buttons{0};

// エミュレーション側が読まない間 (一時停止等) に溜まり続けないよう上限を設ける
constexpr long kMaxAccum = 127;
void AddClamped(std::atomic<long>& a, long v) {
    long cur = a.load();
    long next;
    do {
        next = cur + v;
        if (next > kMaxAccum) next = kMaxAccum;
        if (next < -kMaxAccum) next = -kMaxAccum;
    } while (!a.compare_exchange_weak(cur, next));
}

void Begin() {
    captured = true;
    commandArmed = false;
    ignoreLeftUntilUp = true;
    skipFrames = 2;
    remX = remY = 0.0f;
    accX = 0; accY = 0; buttons = 0;
    DisableCursor();  // 非表示 + ロック (相対移動)
}

void End() {
    if (!captured) return;
    captured = false;
    commandArmed = false;
    EnableCursor();
    accX = 0; accY = 0; buttons = 0;
}

bool InClientArea() {
    Vector2 p = GetMousePosition();
    return p.x >= 0 && p.y >= 0 && p.x < GetScreenWidth() &&
           p.y < GetScreenHeight() - kStatusBarHeight;
}

#ifdef __APPLE__
// Command 単独タップで解除 (ショートカットは別キーを先に押すので誤爆しない)
void TrackCommandTap() {
    bool cmd = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    if (IsKeyPressed(KEY_LEFT_SUPER) || IsKeyPressed(KEY_RIGHT_SUPER)) {
        commandArmed = true;
    } else if (cmd) {
        if (GetKeyPressed() != 0 || IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ||
            IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))
            commandArmed = false;
    } else if (commandArmed) {
        commandArmed = false;
        End();
    }
}
#endif
}  // namespace

void Update(bool menuOpen, bool mouseEnabled) {
    if (!IsKeyDown(KEY_ESCAPE)) suppressEsc = false;

    if (captured) {
        bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
        if (ctrl && IsKeyPressed(KEY_ESCAPE)) { suppressEsc = true; End(); return; }
        if (!mouseEnabled || menuOpen || !IsWindowFocused()) { End(); return; }
#ifdef __APPLE__
        TrackCommandTap();
        if (!captured) return;
#endif
        if (skipFrames > 0) {
            --skipFrames;
            (void)GetMouseDelta();
        } else {
            // 小数部を持ち越して低速移動でも滑らかに
            Vector2 d = GetMouseDelta();
            float fx = d.x + remX, fy = d.y + remY;
            long ix = (long)std::trunc(fx), iy = (long)std::trunc(fy);
            remX = fx - (float)ix; remY = fy - (float)iy;
            AddClamped(accX, ix);
            AddClamped(accY, iy);
        }
        if (ignoreLeftUntilUp && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) ignoreLeftUntilUp = false;
        unsigned b = 0;
        if (!ignoreLeftUntilUp && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) b |= 1;
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) b |= 2;
        buttons = b;
        return;
    }

    if (mouseEnabled && !menuOpen && IsWindowFocused() &&
        IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && InClientArea()) {
        Begin();
    }
}

bool IsCaptured() { return captured; }
bool SuppressEscape() { return suppressEsc; }

void ConsumeMovement(long* dx, long* dy) {
    *dx = accX.exchange(0);
    *dy = accY.exchange(0);
}

unsigned GetButtons() { return buttons; }

}  // namespace MouseCapture
