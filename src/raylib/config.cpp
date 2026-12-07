#include "config.h"
#include "paths.h"
#include "common/file.h"
#include <cstring>
#include <sys/stat.h>

namespace Config {

static PC8801::Config g_config;

static std::string GetConfigFilePath() {
    std::string dir = Paths::GetConfigDir();
    Paths::EnsureDirectory(dir);
    return dir + "/config.bin";
}

// 設定画面で選べる範囲から明らかに外れた値が無いか
static bool IsValid(const PC8801::Config& cfg) {
    return cfg.clock >= 1 && cfg.clock <= 1000 &&
           cfg.speed >= 1 && cfg.speed <= 1000 &&
           cfg.sound >= 8000 && cfg.sound <= 192000 &&
           cfg.soundbuffer >= 1 && cfg.soundbuffer <= 1000;
}

void Load(PC8801::Config& cfg) {
    memset(&cfg, 0, sizeof(cfg));

    // Set defaults first
    cfg.basicmode = PC8801::Config::N88V2;
    cfg.clock = 40; // 4MHz
    cfg.mainsubratio = 1; // 4MHz mode uses ratio 1
    cfg.speed = 100; // matches PC88::Proceed eff = clock * speed / 100
    cfg.cpumode = PC8801::Config::msauto;
    cfg.dipsw = 1829; // Includes bit 5 = 1 (4MHz)
    cfg.flags = PC8801::Config::enableopna |
                PC8801::Config::subcpucontrol |
                PC8801::Config::enablewait |
                PC8801::Config::precisemixing |
                PC8801::Config::mixsoundalways;
    cfg.flag2 = PC8801::Config::resetondrop;
    cfg.volfm = 0; cfg.volssg = 0; cfg.voladpcm = 0; cfg.volrhythm = 0;
    cfg.volbd = 0; cfg.volsd = 0; cfg.voltop = 0;
    cfg.volhh = 0; cfg.voltom = 0; cfg.volrim = 0;
    cfg.mastervol = 64; // 50%
    cfg.soundbuffer = 20; // 20ms (low latency, tuned for modern PCs; raise it if audio drops out)
    cfg.sound = 48000; // 48kHz
    cfg.mousesensibility = 10;
    cfg.keytype = PC8801::Config::AT106;

    // Try to load from file
    std::string path = GetConfigFilePath();
    FileIO file;
    if (file.Open(path.c_str(), FileIO::open | FileIO::readonly)) {
        const PC8801::Config defaults = cfg;
        const int32 readBytes = file.Read(&cfg, sizeof(cfg));
        file.Close();
        // 全体が 0 で保存された config.bin が実在した（サンプルレート 0 で無音、
        // CPU クロック 0 など）。部分的に壊れた値を直しても他の項目も壊れているので、
        // 不正なら丸ごと既定値に戻して保存し直す
        if (readBytes != (int32)sizeof(cfg) || !IsValid(cfg)) {
            fprintf(stderr, "[Config] %s is invalid; resetting to defaults\n", path.c_str());
            cfg = defaults;
            Save(cfg);
            return;
        }
        // Recalculate mainsubratio in case it was saved inconsistently
        cfg.mainsubratio = (cfg.clock >= 60) ? 2 : 1;
        // 以前の設定画面はドロップダウンの番号 (US=1) をそのまま保存しており、
        // US を選ぶと PC98 になっていた。raylib 版に PC98 配列は無いので US に読み替える
        if (cfg.keytype == PC8801::Config::PC98) cfg.keytype = PC8801::Config::AT101;
    } else {
        // Save defaults if file doesn't exist
        Save(cfg);
    }
}

void Save(const PC8801::Config& cfg) {
    std::string path = GetConfigFilePath();
    FileIO file;
    if (file.CreateNew(path.c_str())) {
        file.Write(&cfg, sizeof(cfg));
        file.Close();
        fprintf(stderr, "[Config] Saved to %s\n", path.c_str());
    } else {
        fprintf(stderr, "[Config] Failed to create save file: %s\n", path.c_str());
    }
}

PC8801::Config& Get() {
    static bool initialized = false;
    if (!initialized) { Load(g_config); initialized = true; }
    return g_config;
}

}
