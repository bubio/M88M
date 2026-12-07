// Config::Load が壊れた config.bin を既定値に戻すことを確かめる。
// HOME 等を引数のディレクトリに向けて実行するので、実際の設定には触れない。
#include "raylib/config.h"
#include "raylib/paths.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

std::string configPath() { return Paths::GetConfigDir() + "/config.bin"; }

void writeFile(const std::vector<char>& bytes) {
    std::ofstream f(configPath(), std::ios::binary | std::ios::trunc);
    f.write(bytes.data(), (std::streamsize)bytes.size());
}

PC8801::Config load() {
    PC8801::Config cfg;
    Config::Load(cfg);
    return cfg;
}

PC8801::Config defaults() {
    std::filesystem::remove(configPath());
    return load();  // ファイルが無ければ既定値で作られる
}

void requireDefaults(const PC8801::Config& cfg, const PC8801::Config& def, const char* what) {
    require(std::memcmp(&cfg, &def, sizeof(cfg)) == 0, what);
    PC8801::Config reread = load();
    require(std::memcmp(&reread, &def, sizeof(def)) == 0, "reset config was not saved back");
}
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "usage: config_load_test NEW_DIRECTORY");
        std::filesystem::path dir = argv[1];
        require(std::filesystem::create_directory(dir), "fresh directory required");
        setenv("HOME", dir.c_str(), 1);
        setenv("XDG_CONFIG_HOME", (dir / "xdg").c_str(), 1);
        std::filesystem::create_directories(Paths::GetConfigDir());

        const PC8801::Config def = defaults();
        require(def.sound == 48000 && def.clock == 40, "unexpected defaults");

        writeFile(std::vector<char>(sizeof(PC8801::Config), 0));
        requireDefaults(load(), def, "all-zero config.bin was not reset");
        puts("PASS all-zero config resets to defaults");

        writeFile(std::vector<char>(16, 1));
        requireDefaults(load(), def, "short config.bin was not reset");
        puts("PASS short config resets to defaults");

        PC8801::Config edge = def;
        edge.clock = 80; edge.speed = 200; edge.sound = 96000; edge.soundbuffer = 500;
        std::vector<char> bytes(sizeof(edge));
        std::memcpy(bytes.data(), &edge, sizeof(edge));
        writeFile(bytes);
        PC8801::Config got = load();
        require(got.clock == 80 && got.speed == 200 && got.sound == 96000 && got.soundbuffer == 500,
                "valid config was not kept");
        puts("PASS valid config is kept");
        return 0;
    } catch (const std::exception& e) {
        fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
