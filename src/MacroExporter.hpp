#pragma once

#include <Geode/DefaultInclude.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace pathfinder::macro {

enum class ExportFormat {
    JSON,
    GDR2,
    GDR
};

struct MacroInput {
    uint64_t frame = 0;
    uint8_t button = 1; // 1 = Jump, 2 = Left, 3 = Right
    bool player2 = false;
    bool down = true;
};

struct LevelMeta {
    uint32_t id = 0;
    std::string name;
};

struct BotMeta {
    std::string name = "Path Finder";
    int version = 1;
};

struct MacroData {
    std::string author;
    std::string description;
    uint64_t durationFrames = 0;
    int gameVersion = 22091;
    double framerate = 240.0;
    int seed = 0;
    int coins = 0;
    bool ldm = false;
    bool platformer = false;
    LevelMeta level;
    BotMeta bot;
    std::vector<uint64_t> deaths;
    std::vector<MacroInput> inputs;
};

// Normalizes raw macro data (sorts by frame, deduplicates deaths, fills defaults)
MacroData extractNormalizedMacro(const MacroData& raw);

// Serializers
std::string serializeJSON(const MacroData& macro);
std::vector<uint8_t> serializeGDR2(const MacroData& macro);
std::vector<uint8_t> serializeGDRLegacy(const MacroData& macro);

// Disk export helper
geode::Result<std::filesystem::path> exportMacroFile(
    const MacroData& rawMacro,
    ExportFormat format,
    const std::filesystem::path& outputDir
);

} // namespace pathfinder::macro
