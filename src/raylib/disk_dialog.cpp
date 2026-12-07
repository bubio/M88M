#include "mouse_capture.h"
#include "disk_dialog.h"
#include "raylib.h"
#define RAYGUI_MALLOC(sz) malloc(sz)
#include "raygui.h"
#include "style_cyber.h"
#ifdef __HAIKU__
typedef char nfdchar_t;
typedef enum { NFD_ERROR, NFD_OKAY, NFD_CANCEL } nfdresult_t;
#else
#include "nfd.h"
#endif
#include "config.h"
#include "pc88.h"
#include "paths.h"
#include "status.h"
#include "core_runner.h"
#include "common/file.h"
#include <string>
#include <vector>
#include <sys/stat.h>
#include <cctype>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef M88M_VERSION_STR
#error "M88M_VERSION_STR is not defined (set by CMakeLists.txt from project VERSION)"
#endif

#ifdef __HAIKU__
#include <Application.h>
#include <Entry.h>
#include <FilePanel.h>
#include <Looper.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <OS.h>
#endif

namespace {
static const char* kDiskImageFilter = "d88,d77,88i,dim,dx9,784,dsk,m3u,m3u8";

#ifdef __HAIKU__
class HaikuFileDialogLooper : public BLooper {
public:
    HaikuFileDialogLooper()
        : BLooper("M88M file dialog"),
          doneSem(create_sem(0, "M88M file dialog done")),
          result(NFD_CANCEL) {
    }

    ~HaikuFileDialogLooper() override {
        if (doneSem >= 0) delete_sem(doneSem);
    }

    void MessageReceived(BMessage* message) override {
        if (!message) {
            Finish(NFD_ERROR);
            return;
        }

        if (message->what == B_REFS_RECEIVED) {
            entry_ref ref;
            if (message->FindRef("refs", 0, &ref) == B_OK) {
                BEntry entry(&ref, true);
                BPath path;
                if (entry.InitCheck() == B_OK && entry.GetPath(&path) == B_OK && path.Path()) {
                    selectedPath = path.Path();
                    Finish(NFD_OKAY);
                    return;
                }
            }
            Finish(NFD_ERROR);
            return;
        }

        if (message->what == B_CANCEL) {
            Finish(NFD_CANCEL);
            return;
        }

        BLooper::MessageReceived(message);
    }

    sem_id DoneSem() const { return doneSem; }
    nfdresult_t Result() const { return result; }
    const std::string& SelectedPath() const { return selectedPath; }

private:
    void Finish(nfdresult_t dialogResult) {
        result = dialogResult;
        if (doneSem >= 0) release_sem(doneSem);
    }

    sem_id doneSem;
    nfdresult_t result;
    std::string selectedPath;
};

static bool MakeHaikuDirectoryRef(const char* path, entry_ref& ref) {
    if (!path || !path[0]) return false;

    BEntry entry(path, true);
    if (entry.InitCheck() != B_OK || !entry.IsDirectory()) return false;

    return entry.GetRef(&ref) == B_OK;
}

static nfdresult_t OpenHaikuDiskImageDialog(nfdchar_t** outPath, const nfdchar_t* defaultPath) {
    if (!outPath) return NFD_ERROR;
    *outPath = nullptr;

    HaikuFileDialogLooper* looper = new HaikuFileDialogLooper();
    if (looper->DoneSem() < 0) {
        delete looper;
        return NFD_ERROR;
    }

    thread_id looperThread = looper->Run();
    if (looperThread < 0) {
        delete looper;
        return NFD_ERROR;
    }

    BMessenger target(looper);
    entry_ref startRef;
    entry_ref* startRefPtr = MakeHaikuDirectoryRef(defaultPath, startRef) ? &startRef : nullptr;
    BFilePanel* panel = new BFilePanel(B_OPEN_PANEL, &target, startRefPtr, B_FILE_NODE, false);
    panel->Show();

    status_t waitStatus = acquire_sem(looper->DoneSem());
    nfdresult_t result = (waitStatus == B_OK) ? looper->Result() : NFD_ERROR;
    std::string selectedPath = looper->SelectedPath();

    delete panel;

    if (looper->Lock()) looper->Quit();

    if (result == NFD_OKAY) {
        *outPath = (nfdchar_t*)std::malloc(selectedPath.size() + 1);
        if (!*outPath) return NFD_ERROR;
        std::memcpy(*outPath, selectedPath.c_str(), selectedPath.size() + 1);
    }

    return result;
}
#endif

static nfdresult_t OpenDiskImageDialog(nfdchar_t** outPath, const nfdchar_t* defaultPath) {
#ifdef __HAIKU__
    return OpenHaikuDiskImageDialog(outPath, defaultPath);
#else
    nfdfilteritem_t filterItem[1] = { { "Disk Image", kDiskImageFilter } };
    return NFD_OpenDialog(outPath, filterItem, 1, defaultPath);
#endif
}

static const char* NfdResultName(nfdresult_t result) {
    switch (result) {
        case NFD_OKAY: return "OKAY";
        case NFD_CANCEL: return "CANCEL";
        case NFD_ERROR: return "ERROR";
        default: return "UNKNOWN";
    }
}

static void FreeNfdPath(nfdchar_t* path) {
#ifdef __HAIKU__
    free(path);
#else
    NFD_FreePath(path);
#endif
}

static int HexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static std::string PercentDecodePath(const std::string& input) {
    std::string output;
    output.reserve(input.size());

    for (size_t i = 0; i < input.size(); i++) {
        if (input[i] == '%' && i + 2 < input.size()) {
            int hi = HexValue(input[i + 1]);
            int lo = HexValue(input[i + 2]);
            if (hi >= 0 && lo >= 0) {
                output.push_back((char)((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        output.push_back(input[i]);
    }

    return output;
}

static std::string NormalizeSelectedPath(const char* rawPath) {
    if (!rawPath || !rawPath[0]) return {};

    std::string path(rawPath);
    while (!path.empty() && (path.back() == '\r' || path.back() == '\n')) {
        path.pop_back();
    }

    const std::string filePrefix = "file://";
    if (path.rfind(filePrefix, 0) != 0) {
        // 素のファイルパス。ここで percent-decode すると "SAVE%20DATA.d88" の
        // ようにリテラルで %XX を含むファイル名が壊れる
        return path;
    }

    path.erase(0, filePrefix.size());
    const std::string localhost = "localhost";
    if (path.rfind(localhost, 0) == 0) {
        path.erase(0, localhost.size());
    }
    if (path.empty() || path[0] != '/') {
        path.insert(path.begin(), '/');
    }

    return PercentDecodePath(path);
}

struct StateSlotInfo {
    bool exists = false;
    std::string modified;
};

static std::string FormatTime(time_t t) {
    char buf[64] = {};
    struct tm tmv;
    if (localtime_s(&tmv, &t) == 0) {
        strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tmv);
    }
    return buf[0] ? std::string(buf) : std::string("Unknown");
}

static StateSlotInfo ReadStateSlotInfo(const std::string& path) {
    StateSlotInfo info;
    long long mtime = Paths::GetFileModTime(path);
    if (mtime == 0) return info;

    info.exists = true;
    info.modified = FormatTime((time_t)mtime);
    return info;
}
}

static bool ContainsJapanese(const std::string& s) {
    for (size_t i = 0; i < s.length(); i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80) return true;
    }
    return false;
}

static const char* GetFileNameOnly(const char* path) {
    const char* f1 = strrchr(path, '/');
    const char* f2 = strrchr(path, '\\');
    const char* f = (f1 > f2) ? f1 : f2;
    return f ? f + 1 : path;
}

// D88 のディスクタイトルは 16 バイト固定長で、NUL や空白が詰められている。
// find_last_not_of(" \0", n) は探索集合が C 文字列として解釈されるため実際には
// " " だけになり埋め込み NUL を落とせない。明示的に切り詰める。
static std::string TrimDiskTitle(const char* raw) {
    if (!raw) return std::string();
    size_t len = 0;
    while (len < 16 && raw[len]) len++;
    std::string s(raw, len);
    size_t last = s.find_last_not_of(' ');
    if (last == std::string::npos) return std::string();
    s.resize(last + 1);
    return s;
}

// 書き込み禁止マークの鍵のサイズ。raygui のアイコン素の大きさ (16px) の 90%。
static const float kKeyIconSize = 16.0f * 0.9f;

static std::string StripExtension(std::string name) {
    size_t dot = name.find_last_of('.');
    if (dot != std::string::npos) {
        name.resize(dot);
    }
    return name;
}

static std::string GetDirFromPath(const std::string& path) {
    size_t last = path.find_last_of("/\\");
    if (last != std::string::npos) {
        return path.substr(0, last);
    }
    return "";
}

UIManager::UIManager() :
    showMenu(false), modalState(MODAL_NONE), quitOpenedMenu(false), showSettings(false), showStateDialog(false), showRecentDialog(false),
    selectingDiskForDrive(-1), selectingBothDrives(false), selectorSlideT(1.0f), selectorSlideDir(1),
    recentDiskTargetDrive(-1), activeTab(0), settingsTabScroll(0),
    currentStateSlot(0),
    diskScrollOffset({ 0, 0 }),
    recentScrollOffset({ 0, 0 }),
    wpCacheDrive(-1),
    statusWriteProtect{ false, false },
    statusWpIndex{ -1, -1 },
    windowScale(0), isFullscreen(false),
    basicModeEdit(false), windowScaleEdit(false),
    cpuModeEdit(false), port44Edit(false), portA8Edit(false), samplingEdit(false), keyboardEdit(false),
    speedEdit(false), eramEdit(false), bufferEdit(false), masterVolEdit(false),
    volFmEdit(false), volSsgEdit(false), volAdpcmEdit(false), volRhythmEdit(false),
    mouseSensEdit(false),
    bufferVal(100), mouseSensVal(10),
    systemScroll({ 0, 0 }),
    mixerScroll({ 0, 0 }),
    inputScroll({ 0, 0 }),
    lastAccessedDir(""),
    resetPending(false)
{
    for (int i = 0; i < 6; i++) volRhythmDetailEdit[i] = false;
    statePreviewTexture = {0};
    fontJp = {0};
    fontEn = {0};
    keyIconTexture = {0};
    keyIconReady = false;
    LoadRecent();
#ifndef __HAIKU__
    NFD_Init();
#endif
}

UIManager::~UIManager() {
    SaveRecent();
    Cleanup();
#ifndef __HAIKU__
    NFD_Quit();
#endif
}

void UIManager::Cleanup() {
    if (IsTextureValid(statePreviewTexture)) {
        UnloadTexture(statePreviewTexture);
        statePreviewTexture = {0};
    }
    if (keyIconReady) {
        UnloadRenderTexture(keyIconTexture);
        keyIconReady = false;
    }
}

void UIManager::DrawEnText(const char* text, int x, int y, Color color) const {
    if (IsFontValid(fontEn)) {
        DrawTextEx(fontEn, text, { (float)x, (float)y - 1 }, 16, 1, color);
    } else {
        DrawText(text, x, y, 10, color);
    }
}

static Color StyleColor(int control, int prop) {
    return GetColor((unsigned)GuiGetStyle(control, prop));
}

static Color StyleFade(int control, int prop, float alpha) {
    Color c = StyleColor(control, prop);
    c.a = (unsigned char)(alpha * 255);
    return c;
}

int UIManager::MeasureEnText(const char* text) const {
    if (IsFontValid(fontEn)) {
        return (int)MeasureTextEx(fontEn, text, 16, 1).x;
    }
    return MeasureText(text, 10);
}

void UIManager::Init() {
    GuiLoadStyleCyber();

    // "FD" DOS style theme overrides
    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, 0x000044d0); // Deep Navy Blue
    GuiSetStyle(DEFAULT, LINE_COLOR, 0x00ffffff);       // Bright Cyan Lines

    // Normal state
    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, 0x00afafff);
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, 0x000044ff);   // Navy base
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, 0xffffffff);   // White text

    // Focused (Hover) state - Magenta highlight like FD
    GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, 0x00ffffff);
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED, 0xcc00ccff);   // Magenta background
    GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED, 0xffffffff);

    // Pressed state
    GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, 0xffffffff);
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED, 0x00aaaaff);   // Cyan-ish
    GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED, 0xcccc00ff);   // Yellow text on cyan

    if (IsFontValid(fontEn)) {
        GuiSetFont(fontEn);
        GuiSetStyle(DEFAULT, TEXT_SIZE, 16);
        GuiSetStyle(DEFAULT, TEXT_SPACING, 1);
    }

    // 書き込み禁止マークの鍵を等倍 (16px) で焼いておく。
    // GuiDrawIcon の pixelSize は整数倍しか受け付けないため、
    // 小数倍で出したい場合はここから縮小して描く。
    keyIconTexture = LoadRenderTexture(16, 16);
    if (IsRenderTextureValid(keyIconTexture)) {
        BeginTextureMode(keyIconTexture);
        ClearBackground(BLANK);
        GuiDrawIcon(ICON_KEY, 0, 0, 1, WHITE);
        EndTextureMode();
        SetTextureFilter(keyIconTexture.texture, TEXTURE_FILTER_BILINEAR);
        keyIconReady = true;
    }

    int h = GetScreenHeight();
    if (h >= 1224) windowScale = 2;
    else if (h >= 824) windowScale = 1;
    else windowScale = 0;
}

void UIManager::DrawKeyIcon(float x, float y, float size, Color color) const {
    if (keyIconReady) {
        // RenderTexture は上下反転して格納されるので src の height を負にする
        Rectangle src = { 0, 0, (float)keyIconTexture.texture.width,
                                -(float)keyIconTexture.texture.height };
        DrawTexturePro(keyIconTexture.texture, src, { x, y, size, size }, { 0, 0 }, 0.0f, color);
    } else {
        GuiDrawIcon(ICON_KEY, (int)x, (int)y, 1, color);
    }
}

void UIManager::Update(bool& shouldExit, PC88* pc88, CoreRunner* coreRunner) {
    if (IsKeyPressed(KEY_F11)) ToggleMenu(coreRunner);
    if (IsMouseButtonPressed(MOUSE_RIGHT_BUTTON) && !showMenu && !MouseCapture::IsCaptured()) {
        if (GetMouseY() < GetScreenHeight() - 24) ToggleMenu(coreRunner);
    }
    if (showMenu && IsKeyPressed(KEY_ESCAPE)) {
        if (modalState != MODAL_NONE) DismissConfirm();
        else if (selectingBothDrives && selectingDiskForDrive == 1) { SetSelectorDrive(0); }
        else if (selectingDiskForDrive != -1) { SetSelectorDrive(-1); selectingBothDrives = false; }
        else if (showRecentDialog) showRecentDialog = false;
        else if (showStateDialog) showStateDialog = false;
        else if (showSettings) showSettings = false;
        else ToggleMenu(coreRunner);
    }
}

void UIManager::Draw(DiskManager* diskmgr, PC8801::Config& cfg, PC88* pc88, CoreRunner* coreRunner, bool& shouldExit) {
    DrawStatusBar(diskmgr);

    if (showMenu) {
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), StyleFade(DEFAULT, BACKGROUND_COLOR, 0.4f));
        if (modalState != MODAL_NONE) DrawConfirmDialog(shouldExit, pc88, coreRunner);
        else if (selectingDiskForDrive != -1) DrawDiskSelector(diskmgr);
        else if (showRecentDialog) DrawRecentDiskDialog(diskmgr);
        else if (showStateDialog) DrawStateDialog(diskmgr, coreRunner);
        else if (showSettings) DrawSettings(cfg, pc88, coreRunner);
        else DrawMainMenu(diskmgr, pc88, shouldExit, coreRunner);
    }

    // メニューやモーダルより手前に出す
    DrawOSDMessage();
}

void UIManager::ToggleMenu(CoreRunner* coreRunner) {
    showMenu = !showMenu;
    if (!showMenu) {
        showSettings = false;
        showStateDialog = false;
        if (resetPending && coreRunner) {
            coreRunner->RequestConfigApply(Config::Get(), true);
            resetPending = false;
        }
    }
}

void UIManager::DrawMainMenu(DiskManager* diskmgr, PC88* pc88, bool& shouldExit, CoreRunner* coreRunner) {
    float width = 280;
    float height = 380;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    if (GuiWindowBox({ x, y, width, height }, "M88M Main Menu")) ToggleMenu(coreRunner);

    float btnY = y + 45;
    float btnH = 26;

    const char* path1 = diskmgr->GetImagePath(0);
    const char* path2 = diskmgr->GetImagePath(1);
    std::string groupTitle = "Disk Drives";
    if (path1[0]) groupTitle = Paths::NormalizeNFC(StripExtension(GetFileNameOnly(path1)));
    else if (path2[0]) groupTitle = Paths::NormalizeNFC(StripExtension(GetFileNameOnly(path2)));

    bool groupJp = ContainsJapanese(groupTitle);
    if (groupJp && IsFontValid(fontJp)) {
        GuiSetFont(fontJp);
        GuiSetStyle(DEFAULT, TEXT_SIZE, 15);
    }
    GuiGroupBox({ x + 10, btnY - 5, width - 20, 125 }, groupTitle.c_str());
    if (groupJp) {
        if (IsFontValid(fontEn)) GuiSetFont(fontEn); else GuiSetFont(GetFontDefault());
        GuiSetStyle(DEFAULT, TEXT_SIZE, IsFontValid(fontEn) ? 16 : 10);
    }

    if (GuiButton({ x + 20, btnY + 10, width - 110, btnH }, "Drive 1&2...")) OpenBothDrives(diskmgr);
    if (GuiButton({ x + width - 85, btnY + 10, 30, btnH }, GuiIconText(ICON_CLOCK, NULL))) {
        recentDiskTargetDrive = -1;
        showRecentDialog = true;
    }
    if (GuiButton({ x + width - 50, btnY + 10, 30, btnH }, GuiIconText(ICON_FILE_DELETE, NULL))) {
        diskmgr->Unmount(0); diskmgr->Unmount(1);
    }
    btnY += 36;

    for (int i = 0; i < 2; i++) {
        int diskIdx = diskmgr->GetCurrentDisk(i);
        std::string label;
        if (diskIdx >= 0) {
            label = Paths::SJIStoUTF8(TrimDiskTitle(diskmgr->GetImageTitle(i, diskIdx)));
            if (label.empty()) label = std::string("Drive ") + std::to_string(i + 1) + ": (No Title)";
        } else {
            label = std::string("Drive ") + std::to_string(i + 1) + ": Empty";
        }

        bool isJp = ContainsJapanese(label);
        if (isJp && IsFontValid(fontJp)) {
            GuiSetFont(fontJp);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 15);
        }

        if (GuiButton({ x + 20, btnY + 10, width - 110, btnH }, label.c_str())) OpenNativeDialog(diskmgr, i);

        if (isJp) {
            if (IsFontValid(fontEn)) GuiSetFont(fontEn); else GuiSetFont(GetFontDefault());
            GuiSetStyle(DEFAULT, TEXT_SIZE, IsFontValid(fontEn) ? 16 : 10);
        }

        bool hasMultiple = diskmgr->GetNumDisks(i) > 1;
        if (GuiButton({ x + width - 85, btnY + 10, 30, btnH }, hasMultiple ? GuiIconText(ICON_FILE_COPY, NULL) : GuiIconText(ICON_FILE_OPEN, NULL))) {
            if (hasMultiple) { SetSelectorDrive(i); selectingBothDrives = false; }
            else OpenNativeDialog(diskmgr, i);
        }

        if (GuiButton({ x + width - 50, btnY + 10, 30, btnH }, GuiIconText(ICON_FILE_DELETE, NULL))) {
            diskmgr->Unmount(i);
        }
        btnY += 34;
    }

    btnY += 35;
    if (GuiButton({ x + 10, btnY, width - 20, btnH }, "Reset")) {
        if (Config::Get().flags & PC8801::Config::askbeforereset) {
            modalState = MODAL_CONFIRM_RESET;
        } else {
            if (coreRunner) coreRunner->RequestReset();
            else pc88->Reset();
            ToggleMenu(coreRunner);
        }
    }
    btnY += 54;
    if (GuiButton({ x + 10, btnY, width - 20, btnH }, "State Save / Load")) {
        showStateDialog = true;
        stateMessage.clear();
    }
    btnY += 44;
    if (GuiButton({ x + 10, btnY, width - 20, btnH }, "Settings")) showSettings = true;

    if (GuiButton({ x + 10, y + height - 40, width - 20, btnH }, "Quit")) {
        if (Config::Get().flags & PC8801::Config::askbeforereset) {
            modalState = MODAL_CONFIRM_QUIT;
        } else {
            shouldExit = true;
        }
    }
}

void UIManager::OpenBothDrives(DiskManager* diskmgr) {
    nfdchar_t *outPath = NULL;

    const nfdchar_t* defaultPath = NULL;
    if (Config::Get().flags & PC8801::Config::savedirectory) {
        if (!lastAccessedDir.empty()) defaultPath = lastAccessedDir.c_str();
    }

    nfdresult_t result = OpenDiskImageDialog(&outPath, defaultPath);
#ifdef __HAIKU__
    std::fprintf(stderr, "M88M: nfd result=%s default=%s path=%s\n",
        NfdResultName(result), defaultPath ? defaultPath : "(null)", outPath ? outPath : "(null)");
#endif
    if (result == NFD_OKAY && outPath) {
        MountDisk(diskmgr, outPath, 0, 1);
        FreeNfdPath(outPath);
    }
}

// セレクタに並ぶ各ディスクの write-protect 状態を取り直す。
// 判定はイメージのヘッダ読み込み (m3u なら実体を開く) を伴うため、
// 対象ドライブ・イメージ・枚数が変わったときだけ引き直す。
void UIManager::RefreshWriteProtectCache(DiskManager* diskmgr) {
    if (selectingDiskForDrive < 0) {
        wpCacheDrive = -1;
        wpCachePath.clear();
        diskWriteProtect.clear();
        return;
    }

    std::string path = diskmgr->GetImagePath(selectingDiskForDrive);
    int numDisks = (int)diskmgr->GetNumDisks(selectingDiskForDrive);
    if (wpCacheDrive == selectingDiskForDrive && wpCachePath == path &&
        (int)diskWriteProtect.size() == numDisks) {
        return;
    }

    diskWriteProtect.assign((size_t)numDisks, 0);
    for (int i = 0; i < numDisks; i++) {
        diskWriteProtect[i] = diskmgr->IsDiskWriteProtected(selectingDiskForDrive, i) ? 1 : 0;
    }
    wpCacheDrive = selectingDiskForDrive;
    wpCachePath = path;
}

// 挿入中のディスクの write-protect 状態。ステータスバーは毎フレーム描かれるので、
// 対象ディスク (パス + 枚番号) が変わったときだけ引き直す。
bool UIManager::IsCurrentDiskWriteProtected(DiskManager* diskmgr, int drive) {
    if (drive < 0 || drive >= 2) return false;

    int index = diskmgr->GetCurrentDisk(drive);
    if (index < 0) {
        statusWpIndex[drive] = -1;
        statusWpPath[drive].clear();
        statusWriteProtect[drive] = false;
        return false;
    }

    std::string path = diskmgr->GetImagePath(drive);
    if (statusWpIndex[drive] != index || statusWpPath[drive] != path) {
        statusWpIndex[drive] = index;
        statusWpPath[drive] = path;
        statusWriteProtect[drive] = diskmgr->IsDiskWriteProtected((uint)drive, (uint)index);
    }
    return statusWriteProtect[drive];
}

// セレクタの対象ドライブを切り替える唯一の入口。
// ドライブ間を移動するときだけスライドを開始し、リストのスクロール位置も戻す
// (Drive 1 の長いリストをスクロールしたまま Drive 2 が途中から開くのを防ぐ)。
void UIManager::SetSelectorDrive(int drive) {
    int prev = selectingDiskForDrive;
    selectingDiskForDrive = drive;
    diskScrollOffset = { 0, 0 };

    if (prev >= 0 && drive >= 0 && prev != drive) {
        selectorSlideDir = (drive > prev) ? 1 : -1;
        selectorSlideT = 0.0f;
    } else {
        selectorSlideT = 1.0f;
    }
}

void UIManager::DrawDiskSelector(DiskManager* diskmgr) {
    const float kSlideDuration = 0.18f;
    if (selectorSlideT < 1.0f) {
        selectorSlideT += GetFrameTime() / kSlideDuration;
        if (selectorSlideT > 1.0f) selectorSlideT = 1.0f;
    }
    bool sliding = selectorSlideT < 1.0f;
    float width = 320;
    float height = 340;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    // 新しいドライブのパネルを画面外から中央へ寄せる (ease-out)。
    // 前のドライブのパネルは同時に描かない: write-protect キャッシュが
    // 対象ドライブ単位なので、1 フレームで両方触ると毎フレーム引き直しになる。
    if (sliding) {
        float e = 1.0f - (1.0f - selectorSlideT) * (1.0f - selectorSlideT);
        x += selectorSlideDir * (width + 40) * (1.0f - e);
        // 移動中のボタンを押せてしまわないように入力だけ止める
        // (GuiLock は描画状態を変えないので見た目はそのまま)
        GuiLock();
    }

    std::string title = "Select Disk for Drive " + std::to_string(selectingDiskForDrive + 1);
    if (selectingBothDrives) title += "  (" + std::to_string(selectingDiskForDrive + 1) + "/2)";
    if (GuiWindowBox({ x, y, width, height }, title.c_str())) SetSelectorDrive(-1);

    int numDisks = diskmgr->GetNumDisks(selectingDiskForDrive);
    RefreshWriteProtectCache(diskmgr);

    float btnY = y + 40;
    float btnH = 26;

    // Drive 2 では直前に Drive 1 で選んだディスクを 1 行で見せて、
    // 「今どちらを選んでいるか」が数字以外でも分かるようにする
    float listTop = btnY;
    if (selectingBothDrives && selectingDiskForDrive == 1) {
        int d1 = diskmgr->GetCurrentDisk(0);
        // raygui はテキスト先頭の "#id#" しかアイコンとして解釈しないので、
        // チェックマークは必ず行頭に置く
        std::string done = std::string(GuiIconText(ICON_OK_TICK, NULL)) + " Drive 1: ";
        if (d1 >= 0) {
            std::string t = Paths::NormalizeNFC(Paths::SJIStoUTF8(TrimDiskTitle(diskmgr->GetImageTitle(0, d1))));
            done += t.empty() ? "(No Title)" : t;
        } else {
            done += "Empty";
        }

        bool doneJp = ContainsJapanese(done);
        if (doneJp && IsFontValid(fontJp)) {
            GuiSetFont(fontJp);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 14);
        }
        GuiLabel({ x + 12, btnY - 2, width - 24, 20 }, done.c_str());
        if (doneJp) {
            if (IsFontValid(fontEn)) GuiSetFont(fontEn); else GuiSetFont(GetFontDefault());
            GuiSetStyle(DEFAULT, TEXT_SIZE, IsFontValid(fontEn) ? 16 : 10);
        }
        listTop += 22;
    }

    Rectangle view = { x + 10, listTop, width - 20, height - 90 - (listTop - btnY) };
    Rectangle content = { 0, 0, width - 40, (float)numDisks * (btnH + 4) };

    GuiScrollPanel(view, NULL, { 0, 0, content.width, content.height }, &diskScrollOffset, &view);

    // 選択はループ内で処理しない。selectingDiskForDrive を書き換えると
    // 残りの項目が別ドライブのタイトルで描かれてしまうため、
    // 描画を終えてから確定させる。
    int chosen = -1;

    BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
    for (int i = 0; i < numDisks; i++) {
        float itemY = view.y + i * (btnH + 4) + diskScrollOffset.y;
        if (itemY + btnH < view.y || itemY > view.y + view.height) continue;

        std::string dLabel = Paths::NormalizeNFC(
            Paths::SJIStoUTF8(TrimDiskTitle(diskmgr->GetImageTitle(selectingDiskForDrive, i))));
        if (dLabel.empty()) dLabel = "(No Title)";

        bool isJp = ContainsJapanese(dLabel);
        if (isJp && IsFontValid(fontJp)) {
            GuiSetFont(fontJp);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 15);
        }

        std::string label = std::to_string(i + 1) + ": " + dLabel;
        if (GuiButton({ view.x, itemY, content.width, btnH }, label.c_str())) chosen = i;

        // 書き込み禁止 (D88 ヘッダの write-protect) なら右端に鍵を出す
        if (i < (int)diskWriteProtect.size() && diskWriteProtect[i]) {
            DrawKeyIcon(view.x + content.width - kKeyIconSize - 6,
                        itemY + (btnH - kKeyIconSize) / 2.0f,
                        kKeyIconSize, StyleColor(BUTTON, TEXT_COLOR_NORMAL));
        }

        if (isJp && IsFontValid(fontEn)) {
            GuiSetFont(fontEn);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 16);
        }
    }
    EndScissorMode();

    if (chosen >= 0) {
        std::string currentPath = diskmgr->GetImagePath(selectingDiskForDrive);
        if (!currentPath.empty()) {
            diskmgr->Mount(selectingDiskForDrive, currentPath.c_str(), false, chosen, false);
        }
        if (selectingBothDrives && selectingDiskForDrive == 0) {
            SetSelectorDrive(1);
        } else {
            SetSelectorDrive(-1);
            selectingBothDrives = false;
        }
    }

    // 「戻ると Drive 1 に帰る」ことをラベルで示す
    bool backToDrive1 = selectingBothDrives && selectingDiskForDrive == 1;
    const char* backLabel = backToDrive1 ? GuiIconText(ICON_ARROW_LEFT, "Drive 1") : "Back";
    if (GuiButton({ x + width - 120, y + height - 40, 100, 28 }, backLabel)) {
        if (backToDrive1) {
            SetSelectorDrive(0);
        } else {
            SetSelectorDrive(-1);
            selectingBothDrives = false;
        }
    }

    if (sliding) GuiUnlock();
}

static std::string GetPathHash(const std::string& path) {
    unsigned long long hash = 5381;
    for (char c : path) {
        hash = ((hash << 5) + hash) + (unsigned char)c;
    }
    char buf[32];
    snprintf(buf, sizeof(buf), "%016llx", hash);
    return std::string(buf);
}

static std::string SanitizeStateName(const std::string& in) {
    std::string out;
    for (unsigned char c : in) {
        if (std::isalnum(c) || c == '-' || c == '_') out.push_back((char)c);
        else if (c >= 0x80) out.push_back((char)c);
    }
    if (out.empty()) out = "snapshot";
    if (out.size() > 64) out.resize(64);
    return out;
}

std::string UIManager::GetStatePath(DiskManager* diskmgr, int slot) const {
    std::string dir = Paths::GetConfigDir() + "/states";
    Paths::EnsureDirectory(dir);

    const char* diskPath = diskmgr->GetImagePath(0);
    std::string title = "snapshot";

    if (diskPath && diskPath[0]) {
        std::string hash = GetPathHash(diskPath);
        dir += "/" + hash;
        Paths::EnsureDirectory(dir);
        title = GetFileNameOnly(diskPath);
    }

    return dir + "/" + SanitizeStateName(title) + "_" + std::to_string(slot) + ".s88";
}

std::string UIManager::GetStateScreenshotPath(DiskManager* diskmgr, int slot) const {
    std::string path = GetStatePath(diskmgr, slot);
    size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    return path + ".png";
}

bool UIManager::StateSlotExists(DiskManager* diskmgr, int slot) const {
    std::string path = GetStatePath(diskmgr, slot);
    return Paths::FileExists(path);
}

void UIManager::LoadStatePreview(const std::string& path) {
    if (statePreviewPath == path) return;
    if (IsTextureValid(statePreviewTexture)) {
        UnloadTexture(statePreviewTexture);
        statePreviewTexture = {0};
    }
    statePreviewPath = path;
    if (Paths::FileExists(path)) {
        FileIO fio;
        if (fio.Open(path.c_str(), FileIO::readonly)) {
            fio.Seek(0, FileIO::end);
            int32 size = fio.Tellp();
            fio.Seek(0, FileIO::begin);
            std::vector<unsigned char> data(size);
            if (fio.Read(data.data(), size) == size) {
                Image img = LoadImageFromMemory(".png", data.data(), size);
                if (IsImageValid(img)) {
                    statePreviewTexture = LoadTextureFromImage(img);
                    UnloadImage(img);
                    if (IsTextureValid(statePreviewTexture)) {
                        SetTextureFilter(statePreviewTexture, TEXTURE_FILTER_POINT);
                    }
                }
            }
        }
    }
}

static std::string GetCurrentDiskDisplayName(DiskManager* diskmgr) {
    int diskIdx = diskmgr->GetCurrentDisk(0);
    if (diskIdx >= 0) {
        return Paths::NormalizeNFC(Paths::SJIStoUTF8(diskmgr->GetImageTitle(0, diskIdx)));
    }
    const char* path = diskmgr->GetImagePath(0);
    if (path[0]) {
        return Paths::NormalizeNFC(StripExtension(GetFileNameOnly(path)));
    }
    return "snapshot";
}

void UIManager::DrawStateDialog(DiskManager* diskmgr, CoreRunner* coreRunner) {
    float width = 500;
    float height = 360;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    if (GuiWindowBox({ x, y, width, height }, "State Save / Load")) {
        showStateDialog = false;
        return;
    }

    float slotY = y + 45;
    float slotW = 42;
    for (int i = 0; i < 10; i++) {
        bool exists = StateSlotExists(diskmgr, i);
        const char* label = TextFormat("%d%s", i, exists ? "*" : "");
        Rectangle r = { x + 20 + i * (slotW + 4), slotY, slotW, 30 };
        if (GuiButton(r, label)) {
            currentStateSlot = i;
            stateMessage.clear();
        }
        if (currentStateSlot == i) {
            DrawRectangleLinesEx({ r.x - 2, r.y - 2, r.width + 4, r.height + 4 }, 2, StyleColor(BUTTON, BORDER_COLOR_FOCUSED));
        }
    }

    std::string path = GetStatePath(diskmgr, currentStateSlot);
    std::string screenshotPath = GetStateScreenshotPath(diskmgr, currentStateSlot);
    StateSlotInfo info = ReadStateSlotInfo(path);
    bool exists = info.exists;
    std::string diskName = GetCurrentDiskDisplayName(diskmgr);
    std::string fileLabel = "Slot " + std::to_string(currentStateSlot) + ": " + (exists ? info.modified : "Empty");
    GuiLabel({ x + 20, y + 85, width - 40, 22 }, fileLabel.c_str());

    LoadStatePreview(screenshotPath);
    float previewWidth = 220;
    Rectangle preview = { x + ((width - previewWidth) / 2), y + 112, previewWidth, previewWidth * 0.625f };
    DrawRectangleRec(preview, StyleColor(DEFAULT, BACKGROUND_COLOR));
    DrawRectangleLinesEx(preview, 1, StyleColor(DEFAULT, LINE_COLOR));
    if (IsTextureValid(statePreviewTexture)) {
        DrawTexturePro(
            statePreviewTexture,
            { 0, 0, (float)statePreviewTexture.width, (float)statePreviewTexture.height },
            preview,
            { 0, 0 },
            0,
            WHITE
        );
    } else {
        GuiLabel({ preview.x + 58, preview.y + 58, 120, 20 }, "No Screenshot");
    }

    if (GuiButton({ x + 30, y + height - 122 + 26, 195, 28 }, "Save State")) {
        if (coreRunner) {
            coreRunner->SaveState(path, screenshotPath, &stateMessage);
            statePreviewPath.clear();
            LoadStatePreview(screenshotPath);
        }
    }

    GuiState statePush = (GuiState)GuiGetState();
    if (!exists) GuiSetState(STATE_DISABLED);
    if (GuiButton({ x + 275, y + height - 122 + 26, 195, 28 }, exists ? "Load State" : "No State")) {
        if (coreRunner && exists) coreRunner->LoadState(path, &stateMessage);
        else stateMessage = "No saved state in this slot";
    }
    GuiSetState(statePush);

    if (!stateMessage.empty()) {
        GuiLabel({ x + 30, y + height - 72, width - 60, 24 }, stateMessage.c_str());
    }

    if (GuiButton({ x + width - 120, y + height - 42, 100, 28 }, "Back")) {
        showStateDialog = false;
    }
}

void UIManager::DrawSettings(PC8801::Config& cfg, PC88* pc88, CoreRunner* coreRunner) {
    if (!bufferEdit) bufferVal = (int)cfg.soundbuffer;
    if (!mouseSensEdit) mouseSensVal = (int)cfg.mousesensibility;

    bool isDropdownOpen = basicModeEdit || cpuModeEdit || port44Edit || portA8Edit || samplingEdit || windowScaleEdit || keyboardEdit;
    bool isValueBoxActive = speedEdit || eramEdit || bufferEdit || masterVolEdit || volFmEdit || volSsgEdit || volAdpcmEdit || volRhythmEdit || mouseSensEdit;
    for (int i = 0; i < 6; i++) if (volRhythmDetailEdit[i]) isValueBoxActive = true;
    bool anyEdit = isDropdownOpen || isValueBoxActive;

    float width = 540;
    float height = 400;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    Rectangle ddRect = { 0 };
    const char* ddText = nullptr;
    int* ddIndexPtr = nullptr;
    bool* ddEditPtr = nullptr;

    if (GuiWindowBox({ x, y, width, height }, "Settings")) {
        ToggleMenu(coreRunner);
        return;
    }

    int prevTab = activeTab;
    const int tabItemsWidth = (int)((width - 40 - 5*4)/6);
    const int previousTabItemsWidth = GuiGetStyle(TABBAR, TAB_ITEMS_WIDTH);
    GuiSetStyle(TABBAR, TAB_ITEMS_WIDTH, tabItemsWidth);
    GuiTabBar({ x + 20, y + 35, width - 40, 26 }, "System;Audio;Video;Mixer;Input;About", &settingsTabScroll, &activeTab);
    GuiSetStyle(TABBAR, TAB_ITEMS_WIDTH, previousTabItemsWidth);

    if (activeTab != prevTab) {
        basicModeEdit = cpuModeEdit = port44Edit = portA8Edit = samplingEdit = windowScaleEdit = keyboardEdit = false;
        speedEdit = eramEdit = bufferEdit = masterVolEdit = volFmEdit = volSsgEdit = volAdpcmEdit = volRhythmEdit = false;
        mouseSensEdit = false;
        for (int i = 0; i < 6; i++) volRhythmDetailEdit[i] = false;
        anyEdit = false;
        return; // Prevent click-through to new tab items in the same frame
    }

    if (anyEdit) {
        GuiLock();
        DrawRectangleRec({ x + 2, y + 65, width - 4, height - 67 }, Fade(BLACK, 0.3f));
    }

    float pY = y + 75;
    float rowH = 32;
    bool changed = false;
    bool wasUnl = false;

    if (activeTab == 0) { // System
        float labelW = 150;

        Rectangle scrollBounds = { x + 10, y + 70, width - 20, height - 120 };
        Rectangle content = { 0, 0, width - 40, 400 };
        Rectangle view;
        if (!anyEdit && CheckCollisionPointRec(GetMousePosition(), scrollBounds)) systemScroll.y += GetMouseWheelMove() * 20;
        GuiScrollPanel(scrollBounds, NULL, content, &systemScroll, &view);
        if (systemScroll.y > 0) systemScroll.y = 0;
        if (systemScroll.y < (view.height - content.height)) systemScroll.y = view.height - content.height;

        BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
            float sX = view.x + systemScroll.x;
            float sY = view.y + systemScroll.y;
            float curY = sY + 20;

            // 1. Device Group (6 items)
            GuiGroupBox({ sX + 5, curY - 5, width - 65, rowH * 6 + 25 }, "Device");
            curY += 10;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "CPU Clock:");
            int clockMode = (cfg.clock < 60) ? 0 : 1;
            int newClock = clockMode;
            GuiToggleGroup({ sX + 170, curY, 150, 24 }, "4MHz;8MHz", &newClock);
            if (newClock != clockMode) {
                if (newClock == 0) { cfg.clock = 40; cfg.dipsw |= (1 << 5); cfg.mainsubratio = 1; }
                else { cfg.clock = 80; cfg.dipsw &= ~(1 << 5); cfg.mainsubratio = 2; }
                changed = true; resetPending = true;
            }
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "BASIC Mode:");
            static int modeIndex;
            if (!basicModeEdit) {
                if (cfg.basicmode == PC8801::Config::N88V1) modeIndex = 0;
                else if (cfg.basicmode == PC8801::Config::N88V2) modeIndex = 1;
                else if (cfg.basicmode == PC8801::Config::N80) modeIndex = 2;
                else if (cfg.basicmode == PC8801::Config::N80V2) modeIndex = 3;
            }
            Rectangle basicRect = { sX + 170, curY, 200, 24 };
            if (basicModeEdit) { ddRect = basicRect; ddText = "N88 V1;N88 V2;N80 V1;N80 V2"; ddIndexPtr = &modeIndex; ddEditPtr = &basicModeEdit; }
            else if (GuiDropdownBox(basicRect, "N88 V1;N88 V2;N80 V1;N80 V2", &modeIndex, false)) basicModeEdit = true;
            curY += rowH + 4;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "CPU Mode:");
            static int cpumode;
            if (!cpuModeEdit) cpumode = cfg.cpumode;
            Rectangle cpuRect = { sX + 170, curY, 200, 24 };
            if (cpuModeEdit) { ddRect = cpuRect; ddText = "Main 1 : Sub 1;Main 2 : Sub 1;Auto"; ddIndexPtr = &cpumode; ddEditPtr = &cpuModeEdit; }
            else if (GuiDropdownBox(cpuRect, "Main 1 : Sub 1;Main 2 : Sub 1;Auto", &cpumode, false)) cpuModeEdit = true;
            curY += rowH + 4;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "CPU Wait:");
            int waitVal = (cfg.flags & PC8801::Config::enablewait) ? 1 : 0;
            if (GuiToggleSlider({ sX + 170, curY, 60, 20 }, "OFF;ON", &waitVal)) {
                if (waitVal) cfg.flags |= PC8801::Config::enablewait; else cfg.flags &= ~PC8801::Config::enablewait; changed = true;
            }
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "FDD Wait:");
            int fddwaitVal = (cfg.flag2 & PC8801::Config::fddnowait) ? 0 : 1;
            if (GuiToggleSlider({ sX + 170, curY, 60, 20 }, "OFF;ON", &fddwaitVal)) {
                if (fddwaitVal) cfg.flag2 &= ~PC8801::Config::fddnowait; else cfg.flag2 |= PC8801::Config::fddnowait; changed = true;
            }
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "ERAM:");
            float eramValF = (float)cfg.erambanks;
            if (eramEdit) GuiSetState(STATE_DISABLED);
            if (GuiSlider({ sX + 170, curY, 140, 16 }, NULL, NULL, &eramValF, 0, 128)) {
                cfg.erambanks = (int)eramValF; changed = true; resetPending = true;
            }
            GuiSetState(STATE_NORMAL);
            wasUnl = false; if (eramEdit) { GuiUnlock(); wasUnl = true; }
            if (GuiValueBox({ sX + 320, curY, 50, 16 }, NULL, &cfg.erambanks, 0, 128, eramEdit)) {
                eramEdit = !eramEdit; if (!eramEdit) { changed = true; resetPending = true; }
            }
            if (wasUnl) GuiLock();
            GuiLabel({ sX + 375, curY, 60, 20 }, "x 32KB");
            curY += rowH;

            // 2. Host Group (4 items)
            curY += 25;
            GuiGroupBox({ sX + 5, curY - 5, width - 65, rowH * 4 + 15 }, "Host");
            curY += 10;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "Emulation Speed:");
            float speedValF = (float)cfg.speed;
            if (speedEdit) GuiSetState(STATE_DISABLED);
            if (GuiSlider({ sX + 170, curY, 140, 16 }, NULL, NULL, &speedValF, 20, 200)) {
                cfg.speed = (int)speedValF; changed = true;
            }
            GuiSetState(STATE_NORMAL);
            wasUnl = false; if (speedEdit) { GuiUnlock(); wasUnl = true; }
            if (GuiValueBox({ sX + 320, curY, 50, 16 }, NULL, &cfg.speed, 20, 200, speedEdit)) {
                speedEdit = !speedEdit; if (!speedEdit) changed = true;
            }
            if (wasUnl) GuiLock();
            GuiLabel({ sX + 375, curY, 40, 20 }, "%");
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "Ask Before Reset:");
            int askVal = (cfg.flags & PC8801::Config::askbeforereset) ? 1 : 0;
            if (GuiToggleSlider({ sX + 170, curY, 60, 20 }, "OFF;ON", &askVal)) {
                if (askVal) cfg.flags |= PC8801::Config::askbeforereset; else cfg.flags &= ~PC8801::Config::askbeforereset; changed = true;
            }
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "Save Last Dir:");
            int saveDirVal = (cfg.flags & PC8801::Config::savedirectory) ? 1 : 0;
            if (GuiToggleSlider({ sX + 170, curY, 60, 20 }, "OFF;ON", &saveDirVal)) {
                if (saveDirVal) cfg.flags |= PC8801::Config::savedirectory; else cfg.flags &= ~PC8801::Config::savedirectory; changed = true;
            }
            curY += rowH;

            GuiLabel({ sX + 20, curY, labelW, 20 }, "Reset on D&D:");
            int rodVal = (cfg.flag2 & PC8801::Config::resetondrop) ? 1 : 0;
            if (GuiToggleSlider({ sX + 170, curY, 60, 20 }, "OFF;ON", &rodVal)) {
                if (rodVal) cfg.flag2 |= PC8801::Config::resetondrop; else cfg.flag2 &= ~PC8801::Config::resetondrop; changed = true;
            }
            curY += rowH;
        EndScissorMode();

        content.height = curY - sY + 10;
    }
    else if (activeTab == 1) { // Audio
        GuiLabel({ x + 20, pY, 120, 20 }, "Port 44h:");
        Rectangle p44Rect = { x + 150, pY, 120, 24 };
        static int p44;
        if (!port44Edit) p44 = (cfg.flag2 & PC8801::Config::disableopn44) ? 0 : ((cfg.flags & PC8801::Config::enableopna) ? 2 : 1);
        if (port44Edit) { ddRect = p44Rect; ddText = "None;OPN;OPNA"; ddIndexPtr = &p44; ddEditPtr = &port44Edit; }
        else if (GuiDropdownBox(p44Rect, "None;OPN;OPNA", &p44, false)) port44Edit = true;

        pY += rowH + 4;
        GuiLabel({ x + 20, pY, 120, 20 }, "Port A8h:");
        Rectangle pa8Rect = { x + 150, pY, 120, 24 };
        static int pa8;
        if (!portA8Edit) pa8 = (cfg.flags & PC8801::Config::opnaona8) ? 2 : ((cfg.flags & PC8801::Config::opnona8) ? 1 : 0);
        if (portA8Edit) { ddRect = pa8Rect; ddText = "None;OPN;OPNA"; ddIndexPtr = &pa8; ddEditPtr = &portA8Edit; }
        else if (GuiDropdownBox(pa8Rect, "None;OPN;OPNA", &pa8, false)) portA8Edit = true;

        pY += rowH + 4;
        GuiLabel({ x + 20, pY, 120, 20 }, "Sampling:");
        Rectangle sIdxRect = { x + 150, pY, 120, 24 };
        static int sIdx;
        if (!samplingEdit) { if (cfg.sound == 44100) sIdx = 0; else if (cfg.sound == 48000) sIdx = 1; else if (cfg.sound == 55467) sIdx = 2; else if (cfg.sound == 96000) sIdx = 3; }
        if (samplingEdit) { ddRect = sIdxRect; ddText = "44k;48k;55k;96k"; ddIndexPtr = &sIdx; ddEditPtr = &samplingEdit; }
        else if (GuiDropdownBox(sIdxRect, "44k;48k;55k;96k", &sIdx, false)) samplingEdit = true;

        pY += rowH + 4;
        GuiLabel({ x + 20, pY, 120, 20 }, "Buffer (ms):");
        float bufValF = (float)cfg.soundbuffer;
        if (bufferEdit) GuiSetState(STATE_DISABLED);
        if (GuiSlider({ x + 150, pY, 180, 16 }, NULL, NULL, &bufValF, 20, 500)) {
            cfg.soundbuffer = (uint)bufValF; changed = true; resetPending = true;
        }
        GuiSetState(STATE_NORMAL);
        bool wasUnl = false; if (bufferEdit) { GuiUnlock(); wasUnl = true; }
        if (GuiValueBox({ x + 340, pY, 50, 16 }, NULL, &bufferVal, 20, 500, bufferEdit)) {
            bufferEdit = !bufferEdit; if (!bufferEdit) { cfg.soundbuffer = (uint)bufferVal; changed = true; resetPending = true; }
        }
        if (wasUnl) GuiLock();
        GuiLabel({ x + 395, pY, 60, 20 }, "ms");

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "LPF:");
        int lpfVal = (cfg.flag2 & PC8801::Config::lpfenable) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &lpfVal)) {
            if (lpfVal) cfg.flag2 |= PC8801::Config::lpfenable; else cfg.flag2 &= ~PC8801::Config::lpfenable; changed = true;
        }

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "Precise Mix:");
        int precVal = (cfg.flags & PC8801::Config::precisemixing) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &precVal)) {
            if (precVal) cfg.flags |= PC8801::Config::precisemixing; else cfg.flags &= ~PC8801::Config::precisemixing; changed = true;
        }
    }
    else if (activeTab == 2) { // Video
        GuiLabel({ x + 20, pY, 120, 20 }, "Window Scale:");
        Rectangle scaleRect = { x + 150, pY, 200, 24 };
        if (isFullscreen) {
            GuiLabel({ scaleRect.x, scaleRect.y + 3, scaleRect.width, scaleRect.height }, "Automatic (integer scale)");
        } else if (windowScaleEdit) { ddRect = scaleRect; ddText = "1x (640x400);2x (1280x800);3x (1920x1200)"; ddIndexPtr = &windowScale; ddEditPtr = &windowScaleEdit; }
        else if (GuiDropdownBox(scaleRect, "1x (640x400);2x (1280x800);3x (1920x1200)", &windowScale, false)) windowScaleEdit = true;

        pY += rowH + 4;
        GuiLabel({ x + 20, pY, 120, 20 }, "Fullscreen:");
        int fsVal = isFullscreen ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &fsVal)) {
            windowScaleEdit = false;
            isFullscreen = (fsVal == 1); ToggleFullscreen();
        }

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "FullLine:");
        int flVal = (cfg.flags & PC8801::Config::fullline) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &flVal)) {
            if (flVal) cfg.flags |= PC8801::Config::fullline; else cfg.flags &= ~PC8801::Config::fullline; changed = true;
        }

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "15KHz Mode:");
        int fv15Val = (cfg.flags & PC8801::Config::fv15k) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &fv15Val)) {
            if (fv15Val) cfg.flags |= PC8801::Config::fv15k; else cfg.flags &= ~PC8801::Config::fv15k; changed = true;
        }

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "Digital Pal:");
        int digiVal = (cfg.flags & PC8801::Config::digitalpalette) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &digiVal)) {
            if (digiVal) cfg.flags |= PC8801::Config::digitalpalette; else cfg.flags &= ~PC8801::Config::digitalpalette; changed = true;
        }

        pY += rowH;
        GuiLabel({ x + 20, pY, 120, 20 }, "PCG-8100:");
        int pcgVal = (cfg.flags & PC8801::Config::enablepcg) ? 1 : 0;
        if (GuiToggleSlider({ x + 150, pY, 60, 20 }, "OFF;ON", &pcgVal)) {
            if (pcgVal) cfg.flags |= PC8801::Config::enablepcg; else cfg.flags &= ~PC8801::Config::enablepcg; changed = true; resetPending = true;
        }
    }
    else if (activeTab == 3) { // Mixer
        Rectangle scrollBounds = { x + 10, y + 70, width - 20, height - 120 };
        Rectangle content = { 0, 0, width - 40, 520 };
        Rectangle view;
        if (!anyEdit && CheckCollisionPointRec(GetMousePosition(), scrollBounds)) mixerScroll.y += GetMouseWheelMove() * 20;
        GuiScrollPanel(scrollBounds, NULL, content, &mixerScroll, &view);
        if (mixerScroll.y > 0) mixerScroll.y = 0;
        if (mixerScroll.y < (view.height - content.height)) mixerScroll.y = view.height - content.height;

        BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
            float sX = view.x + mixerScroll.x;
            float sY = view.y + mixerScroll.y;
            float curY = sY + 10;
            GuiLabel({ sX + 10, curY, 80, 20 }, "MASTER");
            float mValF = (float)cfg.mastervol;
            if (masterVolEdit) GuiSetState(STATE_DISABLED);
            if (GuiSlider({ sX + 90, curY, 240, 16 }, NULL, NULL, &mValF, 0, 128)) { cfg.mastervol = (int)mValF; changed = true; }
            GuiSetState(STATE_NORMAL);
            bool wasUnl = false; if (masterVolEdit) { GuiUnlock(); wasUnl = true; }
            if (GuiValueBox({ sX + 340, curY, 50, 16 }, NULL, &cfg.mastervol, 0, 128, masterVolEdit)) {
                masterVolEdit = !masterVolEdit; if (!masterVolEdit) changed = true;
            }
            if (wasUnl) GuiLock();
            curY += 55;
            float group1H = 170;
            GuiGroupBox({ sX + 5, curY - 5, width - 65, group1H }, "Sound Sources (FM / SSG / ADPCM / Rhythm)");
            float box1Y = curY;
            const char* names[] = { "FM", "SSG", "ADPCM", "Rhythm" };
            int* vPtrs[] = { &cfg.volfm, &cfg.volssg, &cfg.voladpcm, &cfg.volrhythm };
            bool* ePtrs[] = { &volFmEdit, &volSsgEdit, &volAdpcmEdit, &volRhythmEdit };
            for (int i = 0; i < 4; i++) {
                GuiLabel({ sX + 20, box1Y + 10, 80, 20 }, names[i]);
                float valF = (float)*vPtrs[i];
                if (*ePtrs[i]) GuiSetState(STATE_DISABLED);
                if (GuiSlider({ sX + 90, box1Y + 10, 240, 16 }, NULL, NULL, &valF, -100, 40)) { *vPtrs[i] = (int)valF; changed = true; }
                GuiSetState(STATE_NORMAL);
                wasUnl = false; if (*ePtrs[i]) { GuiUnlock(); wasUnl = true; }
                if (GuiValueBox({ sX + 340, box1Y + 10, 50, 16 }, NULL, vPtrs[i], -100, 40, *ePtrs[i])) {
                    *ePtrs[i] = !*ePtrs[i]; if (!*ePtrs[i]) changed = true;
                }
                if (wasUnl) GuiLock();
                GuiLabel({ sX + 395, box1Y + 10, 40, 20 }, "dB");
                box1Y += 28;
            }
            if (GuiButton({ sX + 20, box1Y + 15, 140, 22 }, "Default Sources")) { cfg.volfm = 0; cfg.volssg = 0; cfg.voladpcm = 0; cfg.volrhythm = 0; changed = true; }
            curY += group1H + 40;
            float group2H = 230;
            GuiGroupBox({ sX + 5, curY - 5, width - 65, group2H }, "Rhythm Details (BD / SD / TOP / HH / TOM / RIM)");
            float box2Y = curY;
            int* rPtrs[] = { &cfg.volbd, &cfg.volsd, &cfg.voltop, &cfg.volhh, &cfg.voltom, &cfg.volrim };
            const char* rNames[] = { "BD", "SD", "TOP", "HH", "TOM", "RIM" };
            for (int i = 0; i < 6; i++) {
                GuiLabel({ sX + 20, box2Y + 10, 40, 20 }, rNames[i]);
                float valF = (float)*rPtrs[i];
                if (volRhythmDetailEdit[i]) GuiSetState(STATE_DISABLED);
                if (GuiSlider({ sX + 65, box2Y + 10, 265, 16 }, NULL, NULL, &valF, -100, 40)) { *rPtrs[i] = (int)valF; changed = true; }
                GuiSetState(STATE_NORMAL);
                wasUnl = false; if (volRhythmDetailEdit[i]) { GuiUnlock(); wasUnl = true; }
                if (GuiValueBox({ sX + 340, box2Y + 10, 50, 16 }, NULL, rPtrs[i], -100, 40, volRhythmDetailEdit[i])) {
                    volRhythmDetailEdit[i] = !volRhythmDetailEdit[i]; if (!volRhythmDetailEdit[i]) changed = true;
                }
                if (wasUnl) GuiLock();
                GuiLabel({ sX + 395, box2Y + 10, 40, 20 }, "dB");
                box2Y += 28;
            }
            if (GuiButton({ sX + 20, box2Y + 15, 140, 22 }, "Default Rhythm")) { cfg.volbd = 0; cfg.volsd = 0; cfg.voltop = 0; cfg.volhh = 0; cfg.voltom = 0; cfg.volrim = 0; changed = true; }
        EndScissorMode();
    }
    else if (activeTab == 4) { // Input
        float labelW = 170;

        Rectangle scrollBounds = { x + 10, y + 70, width - 20, height - 120 };
        Rectangle content = { 0, 0, width - 40, 380 };
        Rectangle view;
        if (!anyEdit && CheckCollisionPointRec(GetMousePosition(), scrollBounds)) inputScroll.y += GetMouseWheelMove() * 20;
        GuiScrollPanel(scrollBounds, NULL, content, &inputScroll, &view);
        if (inputScroll.y > 0) inputScroll.y = 0;
        if (inputScroll.y < (view.height - content.height)) inputScroll.y = view.height - content.height;

        BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
            float sX = view.x + inputScroll.x;
            float sY = view.y + inputScroll.y;
            float curY = sY + 20;

            // 1. Keyboard Settings
            GuiGroupBox({ sX + 5, curY - 5, width - 65, rowH * 3 + 15 }, "Keyboard Settings");
            curY += 10;

            GuiLabel({ sX + 15, curY, labelW, 20 }, "Keyboard:");
            Rectangle kRect = { sX + 190, curY, 200, 24 };
            static int kIdx;
            if (!keyboardEdit) kIdx = (cfg.keytype == PC8801::Config::AT101) ? 1 : 0;
            if (keyboardEdit) { ddRect = kRect; ddText = "AT-106 JP;AT-101 US (US)"; ddIndexPtr = &kIdx; ddEditPtr = &keyboardEdit; }
            else if (GuiDropdownBox(kRect, "AT-106 JP;AT-101 US (US)", &kIdx, false)) keyboardEdit = true;
            curY += rowH + 4;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Cursor to Numpad:");
            int numpadVal = (cfg.flags & PC8801::Config::usearrowfor10) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &numpadVal)) {
                if (numpadVal) cfg.flags |= PC8801::Config::usearrowfor10; else cfg.flags &= ~PC8801::Config::usearrowfor10; changed = true;
            }

            curY += rowH;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Num row to Numpad:");
            int numrowVal = (cfg.flag2 & PC8801::Config::usenumrowfor10) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &numrowVal)) {
                if (numrowVal) cfg.flag2 |= PC8801::Config::usenumrowfor10; else cfg.flag2 &= ~PC8801::Config::usenumrowfor10; changed = true;
            }

            // 2. Joypad Settings
            curY += rowH + 25;
            GuiGroupBox({ sX + 5, curY - 5, width - 65, rowH * 2 + 15 }, "Joypad Settings");
            curY += 10;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Enable Joypad:");
            int padVal = (cfg.flags & PC8801::Config::enablepad) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &padVal)) {
                if (padVal) {
                    cfg.flags |= PC8801::Config::enablepad;
                    cfg.flags &= ~PC8801::Config::enablemouse; // Mutually exclusive in original M88
                } else cfg.flags &= ~PC8801::Config::enablepad;
                changed = true;
            }

            curY += rowH;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Swap Buttons:");
            if (!(cfg.flags & PC8801::Config::enablepad)) GuiSetState(STATE_DISABLED);
            int swapVal = (cfg.flags & PC8801::Config::swappadbuttons) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &swapVal)) {
                if (swapVal) cfg.flags |= PC8801::Config::swappadbuttons; else cfg.flags &= ~PC8801::Config::swappadbuttons; changed = true;
            }
            GuiSetState(STATE_NORMAL);

            // 3. Mouse Settings
            curY += rowH + 25;
            GuiGroupBox({ sX + 5, curY - 5, width - 65, rowH * 3 + 15 }, "Mouse Settings");
            curY += 10;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Enable Mouse:");
            int mouseVal = (cfg.flags & PC8801::Config::enablemouse) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &mouseVal)) {
                if (mouseVal) {
                    cfg.flags |= PC8801::Config::enablemouse;
                    cfg.flags &= ~PC8801::Config::enablepad; // Mutually exclusive
                } else cfg.flags &= ~PC8801::Config::enablemouse;
                changed = true;
            }

            curY += rowH;
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Mouse Joy Mode:");
            if (!(cfg.flags & PC8801::Config::enablemouse)) GuiSetState(STATE_DISABLED);
            int mJoyVal = (cfg.flags & PC8801::Config::mousejoymode) ? 1 : 0;
            if (GuiToggleSlider({ sX + 190, curY, 60, 20 }, "OFF;ON", &mJoyVal)) {
                if (mJoyVal) cfg.flags |= PC8801::Config::mousejoymode; else cfg.flags &= ~PC8801::Config::mousejoymode; changed = true;
            }

            curY += rowH;
            bool mouseEnabled = (cfg.flags & PC8801::Config::enablemouse) != 0;
            bool mJoyEnabled = (cfg.flags & PC8801::Config::mousejoymode) != 0;
            bool sensActive = mouseEnabled && mJoyEnabled;

            if (!sensActive) GuiSetState(STATE_DISABLED);
            GuiLabel({ sX + 15, curY, labelW, 20 }, "Sensitivity:");
            float mSensF = (float)cfg.mousesensibility;
            if (mouseSensEdit) GuiSetState(STATE_DISABLED);
            if (GuiSlider({ sX + 190, curY, 130, 16 }, NULL, NULL, &mSensF, 1, 10)) { cfg.mousesensibility = (uint)mSensF; changed = true; }
            if (sensActive) GuiSetState(STATE_NORMAL); else GuiSetState(STATE_DISABLED);
            bool wasUnl = false; if (mouseSensEdit) { GuiUnlock(); wasUnl = true; }
            if (GuiValueBox({ sX + 330, curY, 50, 16 }, NULL, &mouseSensVal, 1, 10, mouseSensEdit)) {
                mouseSensEdit = !mouseSensEdit;
                if (!mouseSensEdit) { cfg.mousesensibility = (uint)mouseSensVal; changed = true; }
            }
            if (wasUnl) GuiLock();
            GuiSetState(STATE_NORMAL);
        EndScissorMode();

        content.height = curY - sY + 15;
    }
    else if (activeTab == 5) { // About
        GuiLabel({ x + 20, pY, 500, 20 }, "M88M - PC-8801 Emulator for Modern Platforms");
        pY += 25;
        GuiLabel({ x + 20, pY, 500, 20 }, "Version: " M88M_VERSION_STR);
        pY += 35;

        auto DrawLink = [&](float lx, float ly, const char* text, const char* url) {
            float tw = MeasureTextEx(GuiGetFont(), text, (float)GuiGetStyle(DEFAULT, TEXT_SIZE), (float)GuiGetStyle(DEFAULT, TEXT_SPACING)).x;
            Rectangle rect = { lx, ly, 480, 20 };
            Rectangle clickRect = { lx, ly, tw + 5, 20 };
            Vector2 mouse = GetMousePosition();
            bool hover = CheckCollisionPointRec(mouse, clickRect);
            if (hover) {
                SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
                if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) OpenURL(url);
                GuiSetState(STATE_FOCUSED);
            }
            GuiLabel(rect, text);
            if (hover) {
                DrawRectangle(rect.x, rect.y + 16, tw, 1, GetColor(GuiGetStyle(LABEL, TEXT_COLOR_FOCUSED)));
                GuiSetState(STATE_NORMAL);
            }
        };

        DrawLink(x + 20, pY, "Original M88: Copyright (C) cisc 1998-2003", "http://retropc.net/cisc/m88/");
        pY += 25;
        DrawLink(x + 20, pY, "OPNA Emulation: fmgen by cisc", "http://retropc.net/cisc/m88/");
        pY += 35;

        GuiLabel({ x + 20, pY, 500, 20 }, "Powered by:");
        pY += 20;
        DrawLink(x + 40, pY, "Raylib", "https://www.raylib.com/"); pY += 20;
        DrawLink(x + 40, pY, "Raygui", "https://github.com/raysan5/raygui"); pY += 20;
        DrawLink(x + 40, pY, "Chicago-Kare Font", "https://github.com/KingDuane/Chicago-Kare"); pY += 20;
        DrawLink(x + 40, pY, "Noto Sans JP Font", "https://fonts.google.com/specimen/Noto+Sans+JP"); pY += 35;

        GuiLabel({ x + 20, pY, 500, 20 }, "Contributor: Gemini / Claude Code");
    }

    if (changed) { coreRunner->RequestConfigApply(cfg, false); Config::Save(cfg); }

    if (anyEdit) GuiUnlock();

    GuiSetState(STATE_NORMAL);
    if (!anyEdit) {
        if (GuiButton({ x + width - 120, y + height - 40, 100, 28 }, "Back")) {
            ToggleMenu(coreRunner);
            return;
        }
    } else {
        GuiSetState(STATE_DISABLED);
        GuiButton({ x + width - 120, y + height - 40, 100, 28 }, "Back");
        GuiSetState(STATE_NORMAL);
    }

    // 6. Deferred Dropdown Drawing
    if (isDropdownOpen && ddEditPtr) {
        DrawRectangleRec({ x, y + 30, width, height - 30 }, Fade(BLACK, 0.4f));

        int itemCount = 1;
        for (const char* c = ddText; *c; c++) if (*c == ';') itemCount++;
        Rectangle expBounds = ddRect;
        expBounds.height += itemCount * ddRect.height;

        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && !CheckCollisionPointRec(GetMousePosition(), expBounds)) {
            *ddEditPtr = false;
        }

        if (GuiDropdownBox(ddRect, ddText, ddIndexPtr, true)) {
            *ddEditPtr = false;
            if (ddEditPtr == &basicModeEdit) {
                if (*ddIndexPtr == 0) cfg.basicmode = PC8801::Config::N88V1;
                else if (*ddIndexPtr == 1) cfg.basicmode = PC8801::Config::N88V2;
                else if (*ddIndexPtr == 2) cfg.basicmode = PC8801::Config::N80;
                else if (*ddIndexPtr == 3) cfg.basicmode = PC8801::Config::N80V2;
                changed = true; resetPending = true;
            } else if (ddEditPtr == &cpuModeEdit) { cfg.cpumode = *ddIndexPtr; changed = true; }
            else if (ddEditPtr == &port44Edit) {
                if (*ddIndexPtr == 0) { cfg.flag2 |= PC8801::Config::disableopn44; cfg.flags &= ~PC8801::Config::enableopna; }
                else if (*ddIndexPtr == 1) { cfg.flag2 &= ~PC8801::Config::disableopn44; cfg.flags &= ~PC8801::Config::enableopna; }
                else { cfg.flag2 &= ~PC8801::Config::disableopn44; cfg.flags |= PC8801::Config::enableopna; }
                changed = true; resetPending = true;
            } else if (ddEditPtr == &portA8Edit) {
                cfg.flags &= ~(PC8801::Config::opnona8 | PC8801::Config::opnaona8);
                if (*ddIndexPtr == 1) cfg.flags |= PC8801::Config::opnona8;
                else if (*ddIndexPtr == 2) cfg.flags |= PC8801::Config::opnaona8;
                changed = true; resetPending = true;
            } else if (ddEditPtr == &samplingEdit) {
                if (*ddIndexPtr == 0) cfg.sound = 44100; else if (*ddIndexPtr == 1) cfg.sound = 48000; else if (*ddIndexPtr == 2) cfg.sound = 55467; else if (*ddIndexPtr == 3) cfg.sound = 96000;
                changed = true; resetPending = true;
            } else if (ddEditPtr == &windowScaleEdit) {
                int scale = (*ddIndexPtr) + 1;
                SetWindowSize(640 * scale, (400 * scale) + 24);
            } else if (ddEditPtr == &keyboardEdit) { cfg.keytype = (*ddIndexPtr == 1) ? PC8801::Config::AT101 : PC8801::Config::AT106; changed = true; resetPending = true; }

            if (changed) { coreRunner->RequestConfigApply(cfg, false); Config::Save(cfg); }
        }
    }
}

void UIManager::DrawStatusBar(DiskManager* diskmgr) {
    float sW = (float)GetScreenWidth();
    float sH = (float)GetScreenHeight();
    GuiStatusBar({ 0, sH - 24, sW, 24 }, "");

    float centerY = sH - 13.0f;
    float textY = sH - 20.0f; // Adjusted for 16px font centering (24 - 16 = 8, so 4px padding)

    int d1 = diskmgr->GetCurrentDisk(1);
    const char* t1_raw = (d1 >= 0) ? diskmgr->GetImageTitle(1, d1) : nullptr;
    std::string t1 = t1_raw ? Paths::NormalizeNFC(Paths::SJIStoUTF8(TrimDiskTitle(t1_raw))) : "Empty";
    if (t1.empty()) t1 = "(No Title)";

    Color ledOn = StyleColor(STATUSBAR, BORDER_COLOR_FOCUSED);
    Color ledOff = StyleFade(STATUSBAR, BORDER_COLOR_FOCUSED, 0.25f);
    Color statusText = StyleColor(STATUSBAR, TEXT_COLOR_NORMAL);

    // タイトルを描き、書き込み禁止ならその右に鍵を出す。
    // slotEndX はこのドライブの表示枠の右端 (隣の要素の手前)。
    // 枠は 16 文字のタイトルでほぼ埋まるので、はみ出しはクリップで抑え、
    // 鍵の分の幅を先に確保してから描く。
    auto drawTitle = [&](const std::string& text, float titleX, float slotEndX, bool writeProtected) {
        float textLimit = writeProtected ? (slotEndX - kKeyIconSize - 4) : slotEndX;

        float textW;
        BeginScissorMode((int)titleX, (int)(sH - 24), (int)(textLimit - titleX), 24);
        if (ContainsJapanese(text) && IsFontValid(fontJp)) {
            DrawTextEx(fontJp, text.c_str(), { titleX, sH - 21 }, 16, 1, statusText);
            textW = MeasureTextEx(fontJp, text.c_str(), 16, 1).x;
        } else {
            DrawEnText(text.c_str(), (int)titleX, (int)textY, statusText);
            textW = (float)MeasureEnText(text.c_str());
        }
        EndScissorMode();

        if (!writeProtected) return;

        // 通常はタイトルの直後。収まらない場合は確保した右端に固定する
        float iconX = titleX + textW + 4;
        if (iconX > textLimit) iconX = textLimit;
        float iconY = sH - 24.0f + (24.0f - kKeyIconSize) / 2.0f;
        DrawKeyIcon(iconX, iconY, kKeyIconSize, statusText);
    };

    Color l1 = (statusdisplay.GetFDState(1) & 1) ? ledOn : ledOff;
    DrawCircle(15, (int)centerY, 4, l1);

    DrawEnText("FDD2:", 25, (int)textY, statusText);
    // 右隣は FDD1 の LED (x=215, r=4) なのでその左端の手前まで
    drawTitle(t1, 75, 209, IsCurrentDiskWriteProtected(diskmgr, 1));

    int d0 = diskmgr->GetCurrentDisk(0);
    const char* t0_raw = (d0 >= 0) ? diskmgr->GetImageTitle(0, d0) : nullptr;
    std::string t0 = t0_raw ? Paths::NormalizeNFC(Paths::SJIStoUTF8(TrimDiskTitle(t0_raw))) : "Empty";
    if (t0.empty()) t0 = "(No Title)";

    Color l0 = (statusdisplay.GetFDState(0) & 1) ? ledOn : ledOff;
    DrawCircle(215, (int)centerY, 4, l0);

    DrawEnText("FDD1:", 225, (int)textY, statusText);
    // 右隣は BASIC モード表示 (sW - 200) なのでその手前まで
    // キャプチャ中だけタイトル枠を詰めて ICON_CURSOR_CLASSIC を出す
    const bool mouseCaptured = MouseCapture::IsCaptured();
    const float mouseSlotW = 24.0f;
    drawTitle(t0, 275, std::max(275.0f, sW - 200 - 4 - (mouseCaptured ? mouseSlotW : 0.0f)),
              IsCurrentDiskWriteProtected(diskmgr, 0));
    if (mouseCaptured && sW - 200 - mouseSlotW >= 275.0f) {
        GuiDrawIcon(ICON_CURSOR_CLASSIC, (int)(sW - 200 - mouseSlotW + 4), (int)(sH - 24.0f + 4), 1, ledOn);
    }

    const auto& cfg = Config::Get();
    std::string modeStr = "Unknown";
    switch (cfg.basicmode) {
        case PC8801::Config::N88V1:  modeStr = "N88 V1"; break;
        case PC8801::Config::N88V2:  modeStr = "N88 V2"; break;
        case PC8801::Config::N80:    modeStr = "N80 V1"; break;
        case PC8801::Config::N80V2:  modeStr = "N80 V2"; break;
        case PC8801::Config::N88V2CD: modeStr = "N88 V2CD"; break;
        default: break;
    }

    std::string infoStr = TextFormat("[%s] %dMHz", modeStr.c_str(), cfg.clock / 10);
    DrawEnText(infoStr.c_str(), (int)sW - 200, (int)textY, statusText);

    DrawEnText(TextFormat("%d FPS", GetFPS()), (int)sW - 80, (int)textY, statusText);
}

// コア側 (statusdisplay) が投げた一時メッセージをステータスバーの上に表示する。
// これが無いとマウント失敗などのエラーがユーザーに一切伝わらない。
void UIManager::DrawOSDMessage() {
    char msg[128];
    int remaining = 0;
    if (!statusdisplay.GetCurrentMessage(msg, sizeof(msg), &remaining)) return;
    if (!msg[0]) return;

    const float sW = (float)GetScreenWidth();
    const float sH = (float)GetScreenHeight();

    bool isJp = ContainsJapanese(msg);
    bool useJpFont = isJp && IsFontValid(fontJp);
    Font font = useJpFont ? fontJp : fontEn;
    float fontSize = useJpFont ? 15.0f : 16.0f;
    float textW = IsFontValid(font) ? MeasureTextEx(font, msg, fontSize, 1).x
                                    : (float)MeasureText(msg, 10);

    const float padX = 8.0f;
    const float boxH = 22.0f;
    float boxW = textW + padX * 2;
    if (boxW > sW - 20.0f) boxW = sW - 20.0f;

    const float x = 10.0f;
    const float y = sH - 24.0f - boxH - 4.0f;

    // 消える直前だけフェードアウトさせる (remaining < 0 は期限なし)
    float alpha = (remaining >= 0 && remaining < 300) ? (float)remaining / 300.0f : 1.0f;

    Color bg = StyleColor(DEFAULT, BACKGROUND_COLOR);
    bg.a = (unsigned char)(220 * alpha);
    Color border = StyleFade(DEFAULT, LINE_COLOR, alpha);
    Color text = StyleFade(DEFAULT, TEXT_COLOR_NORMAL, alpha);

    DrawRectangleRec({ x, y, boxW, boxH }, bg);
    DrawRectangleLinesEx({ x, y, boxW, boxH }, 1, border);

    BeginScissorMode((int)(x + padX), (int)y, (int)(boxW - padX * 2), (int)boxH);
    if (IsFontValid(font)) {
        DrawTextEx(font, msg, { x + padX, y + (boxH - fontSize) / 2 }, fontSize, 1, text);
    } else {
        DrawText(msg, (int)(x + padX), (int)(y + 6), 10, text);
    }
    EndScissorMode();
}

bool UIManager::MountDisk(DiskManager* diskmgr, const char* path, int img1, int img2, bool openSelectorIfNeeded) {
    std::string mountPath = NormalizeSelectedPath(path);
    if (mountPath.empty()) return false;

    const char* diskPath = mountPath.c_str();
#ifdef __HAIKU__
    std::fprintf(stderr, "M88M: mounting disk: %s\n", diskPath);
#endif
    bool success = false;
    int availableImages = 0;
    int origImg1 = img1;
    int origImg2 = img2;

    // Peek at the image *before* touching either drive. DiskManager::Mount
    // ejects the target drive as its very first step, so without this an
    // unsupported file (a stray drag & drop, a stale recent entry) would
    // throw away whatever the user had inserted. The probe is quiet so its
    // failure doesn't post a message for a mount we never attempted.
    // It also tells us how many disks the image holds, so a multi-disk image
    // (e.g. a .m3u playlist) doesn't get a disk inserted ahead of the user's
    // choice in the selector.
    //
    // Drag & drop never shows the selector (openSelectorIfNeeded is false),
    // so it keeps mounting the requested indices immediately, unaffected.
    int peekedImages = 0;
    bool needsSelector = false;
    {
        DiskImageHolder probe;
        if (!probe.Open(diskPath, true, false, /*quiet*/ true)) {
#ifdef __HAIKU__
            std::fprintf(stderr, "M88M: disk mount failed (probe): %s\n", diskPath);
#endif
            statusdisplay.Show(100, 3000, "Disk mount failed: %.96s", GetFileNameOnly(diskPath));
            return false;
        }
        peekedImages = (int)probe.GetNumDisks();
        needsSelector = openSelectorIfNeeded &&
            peekedImages > ((origImg1 >= 0 && origImg2 >= 0) ? 2 : 1);

        // Open() はヘッダしか見ないので、実際に挿入する枚のメディア種別まで
        // ここで確認する。これが無いと「1 枚目は読めるが 2 枚目が未対応」の
        // イメージで Drive 1 だけ差し替わり Drive 2 が排出されたまま残る。
        // 衝突回避で index が -1 に落ちる枚は「既に他ドライブで読めている」
        // ものなので、まとめて検証しても誤判定にはならない。
        if (!needsSelector) {
            const int wanted[2] = { origImg1, origImg2 };
            for (int w = 0; w < 2; w++) {
                if (wanted[w] < 0 || wanted[w] >= peekedImages) continue;
                if (probe.IsSupportedDisk(wanted[w])) continue;
#ifdef __HAIKU__
                std::fprintf(stderr, "M88M: unsupported disk %d in %s\n", wanted[w], diskPath);
#endif
                statusdisplay.Show(100, 3000, "Unsupported disk image: %.96s", GetFileNameOnly(diskPath));
                return false;
            }
        }
    }

    // Update last accessed directory
    lastAccessedDir = GetDirFromPath(diskPath);

    // 要求したドライブが実際にマウントできたか (成功判定用)
    bool mountedAll = true;

    // Mount Drive 1
    if (img1 >= 0) {
        // If mounting only to Drive 1, check for collision with Drive 2 if it's the same file
        if (img2 < 0 && mountPath == diskmgr->GetImagePath(1) && diskmgr->GetCurrentDisk(1) == img1) {
            if (diskmgr->GetNumDisks(1) > 1) img1 = -1; // Force selector if multi-image
        }
        int mountIndex = needsSelector ? -1 : img1;
        if (diskmgr->Mount(0, diskPath, false, mountIndex, false)) {
            success = true;
            availableImages = (int)diskmgr->GetNumDisks(0);
        } else {
            mountedAll = false;
        }
    }

    // Mount Drive 2
    if (img2 >= 0) {
        if (img1 < 0) {
            // Mounting ONLY to Drive 2, check for collision with Drive 1 if it's the same file
            if (mountPath == diskmgr->GetImagePath(0) && diskmgr->GetCurrentDisk(0) == img2) {
                if (diskmgr->GetNumDisks(0) > 1) img2 = -1; // Force selector if multi-image
            }
            int mountIndex = needsSelector ? -1 : img2;
            if (diskmgr->Mount(1, diskPath, false, mountIndex, false)) {
                success = true;
                availableImages = (int)diskmgr->GetNumDisks(1);
            } else {
                mountedAll = false;
            }
        } else if (needsSelector) {
            // Both drives specified but a selector will be shown: attach
            // Drive 2 to the same image without inserting a disk, so the
            // selector can enumerate it once the user moves on from Drive 1.
            if (!diskmgr->Mount(1, diskPath, false, -1, false)) mountedAll = false;
        } else {
            // Both drives specified (Drive 1&2 auto-mount behavior)
            //availableImages should be set from Drive 1 mount above
            if (img2 < availableImages) {
                if (diskmgr->Mount(1, diskPath, false, img2, false)) {
                    success = true;
                } else {
                    mountedAll = false;
                }
            } else {
                // No second image available, explicitly eject Drive 2
                diskmgr->Unmount(1);
            }
        }
    }

    if (success) {
#ifdef __HAIKU__
        std::fprintf(stderr, "M88M: disk mounted: %s\n", diskPath);
#endif
        // 要求したドライブが全部マウントできたときだけ履歴に残す
        if (mountedAll) AddRecent(mountPath);
        // If mounting to only one drive, show selector if multiple images exist
        if (!openSelectorIfNeeded) {
            SetSelectorDrive(-1);
            selectingBothDrives = false;
        } else if (origImg1 >= 0 && origImg2 < 0) {
            SetSelectorDrive(availableImages > 1 ? 0 : -1);
            selectingBothDrives = false;
        } else if (origImg1 < 0 && origImg2 >= 0) {
            SetSelectorDrive(availableImages > 1 ? 1 : -1);
            selectingBothDrives = false;
        } else {
            if (availableImages > 2) {
                SetSelectorDrive(0);
                selectingBothDrives = true;
            } else {
                SetSelectorDrive(-1);
                selectingBothDrives = false;
            }
        }
    } else {
#ifdef __HAIKU__
        std::fprintf(stderr, "M88M: disk mount failed: %s\n", diskPath);
#endif
        statusdisplay.Show(100, 3000, "Disk mount failed: %.96s", GetFileNameOnly(diskPath));
    }

    return success && mountedAll;
}

void UIManager::OpenNativeDialog(DiskManager* diskmgr, int drive) {
    nfdchar_t *outPath = NULL;

    const nfdchar_t* defaultPath = NULL;
    if (Config::Get().flags & PC8801::Config::savedirectory) {
        if (!lastAccessedDir.empty()) defaultPath = lastAccessedDir.c_str();
    }

    nfdresult_t result = OpenDiskImageDialog(&outPath, defaultPath);
#ifdef __HAIKU__
    std::fprintf(stderr, "M88M: nfd result=%s drive=%d default=%s path=%s\n",
        NfdResultName(result), drive, defaultPath ? defaultPath : "(null)", outPath ? outPath : "(null)");
#endif
    if (result == NFD_OKAY && outPath) {
        MountDisk(diskmgr, outPath, (drive == 0) ? 0 : -1, (drive == 1) ? 0 : -1);
        FreeNfdPath(outPath);
    }
}

void UIManager::AddRecent(const std::string& path) {
    if (path.empty()) return;
    for (auto it = recentDisks.begin(); it != recentDisks.end(); ++it) {
        if (*it == path) {
            recentDisks.erase(it);
            break;
        }
    }
    recentDisks.insert(recentDisks.begin(), path);
    if (recentDisks.size() > 20) recentDisks.resize(20);
    SaveRecent();
}

void UIManager::LoadRecent() {
    recentDisks.clear();
    std::string path = Paths::GetConfigDir() + "/recent.txt";
    FileIO fio;
    if (fio.Open(path.c_str(), FileIO::readonly)) {
        // FileIO には GetSize が無いので末尾までシークして求める
        fio.Seek(0, FileIO::end);
        int32 size = fio.Tellp();
        fio.Seek(0, FileIO::begin);
        if (size <= 0) return;

        std::string content;
        content.resize((size_t)size);
        fio.Read(&content[0], size);

        std::string line;
        for (char c : content) {
            if (c == '\r' || c == '\n') {
                if (!line.empty()) {
                    recentDisks.push_back(line);
                    line.clear();
                }
            } else {
                line.push_back(c);
            }
        }
        if (!line.empty()) recentDisks.push_back(line);
    }
}

void UIManager::SaveRecent() {
    std::string path = Paths::GetConfigDir() + "/recent.txt";
    FileIO fio;
    if (fio.CreateNew(path.c_str())) {
        for (const auto& s : recentDisks) {
            std::string line = s + "\n";
            fio.Write(line.c_str(), (int32)line.length());
        }
    }
}

void UIManager::DrawRecentDiskDialog(DiskManager* diskmgr) {
    float width = 400;
    float height = 340;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    std::string title = "Recent Disks";
    if (recentDiskTargetDrive >= 0) title += " (Drive " + std::to_string(recentDiskTargetDrive + 1) + ")";
    if (GuiWindowBox({ x, y, width, height }, title.c_str())) showRecentDialog = false;

    float btnY = y + 40;
    float btnH = 26;

    Rectangle view = { x + 10, btnY, width - 20, height - 90 };
    Rectangle content = { 0, 0, width - 40, (float)recentDisks.size() * (btnH + 4) };

    GuiScrollPanel(view, NULL, { 0, 0, content.width, content.height }, &recentScrollOffset, &view);

    BeginScissorMode((int)view.x, (int)view.y, (int)view.width, (int)view.height);
    for (size_t i = 0; i < recentDisks.size(); i++) {
        float itemY = view.y + i * (btnH + 4) + recentScrollOffset.y;
        if (itemY + btnH < view.y || itemY > view.y + view.height) continue;

        std::string fileName = Paths::NormalizeNFC(StripExtension(GetFileNameOnly(recentDisks[i].c_str())));
        bool isJp = ContainsJapanese(fileName);
        if (isJp && IsFontValid(fontJp)) {
            GuiSetFont(fontJp);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 15);
        }

        if (GuiButton({ view.x, itemY, content.width, btnH }, fileName.c_str())) {
            std::string path = recentDisks[i]; // Make a copy, don't use a reference
            if (recentDiskTargetDrive == 0) MountDisk(diskmgr, path.c_str(), 0, -1);
            else if (recentDiskTargetDrive == 1) MountDisk(diskmgr, path.c_str(), -1, 0);
            else MountDisk(diskmgr, path.c_str(), 0, 1);
            showRecentDialog = false;
            break; // Exit loop after modifying vector
        }

        if (isJp && IsFontValid(fontEn)) {
            GuiSetFont(fontEn);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 16);
        }
    }
    EndScissorMode();

    if (GuiButton({ x + width - 120, y + height - 40, 100, 28 }, "Back")) showRecentDialog = false;
    if (!recentDisks.empty()) {
        if (GuiButton({ x + 10, y + height - 40, 100, 28 }, "Clear")) modalState = MODAL_CONFIRM_CLEAR_RECENT;
    }
}

void UIManager::DrawConfirmDialog(bool& shouldExit, PC88* pc88, CoreRunner* coreRunner) {
    float width = 300;
    float height = 150;
    float x = (float)GetScreenWidth() / 2 - width / 2;
    float y = (float)GetScreenHeight() / 2 - height / 2;

    const char* title = (modalState == MODAL_CONFIRM_RESET) ? "Confirm Reset"
        : (modalState == MODAL_CONFIRM_CLEAR_RECENT) ? "Confirm Clear" : "Confirm Quit";
    const char* msg = (modalState == MODAL_CONFIRM_RESET) ? "Are you sure you want to reset?"
        : (modalState == MODAL_CONFIRM_CLEAR_RECENT) ? "Clear the recent disks list?" : "Are you sure you want to quit?";

    int buttonActive = -1;
    if (GuiMessageBox({ x, y, width, height }, title, msg, "Yes;No", &buttonActive) != RESULT_PRESSED) return;

    if (buttonActive == 1) {
        if (modalState == MODAL_CONFIRM_RESET) {
            if (coreRunner) coreRunner->RequestReset();
            else pc88->Reset();
            ToggleMenu(coreRunner);
            modalState = MODAL_NONE;
        } else if (modalState == MODAL_CONFIRM_QUIT) {
            shouldExit = true;
            modalState = MODAL_NONE;
        } else if (modalState == MODAL_CONFIRM_CLEAR_RECENT) {
            recentDisks.clear();
            recentScrollOffset = { 0, 0 };
            SaveRecent();
            modalState = MODAL_NONE;
        }
    }
    else {
        DismissConfirm();
    }
}

// 確認ダイアログを閉じる。⌘Q 等でメニューが閉じた状態から開かれた
// Quit 確認の場合は、メニューも一緒に畳んで設定画面が残らないようにする。
void UIManager::DismissConfirm() {
    bool closeMenu = (modalState == MODAL_CONFIRM_QUIT) && quitOpenedMenu;
    modalState = MODAL_NONE;
    quitOpenedMenu = false;
    if (closeMenu) showMenu = false;
}
