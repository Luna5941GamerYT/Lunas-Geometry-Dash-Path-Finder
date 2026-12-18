#include "MacroExporter.hpp"

#include <Geode/utils/file.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>

using namespace geode::prelude;

namespace pathfinder::macro {

namespace {

void writeVarUint(std::vector<uint8_t>& out, uint64_t value) {
    while (value >= 0x80ULL) {
        out.push_back(static_cast<uint8_t>((value & 0x7FULL) | 0x80ULL));
        value >>= 7;
    }
    out.push_back(static_cast<uint8_t>(value & 0x7FULL));
}

void writeVarInt(std::vector<uint8_t>& out, int64_t value) {
    uint64_t zigzag = (static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value >> 63);
    writeVarUint(out, zigzag);
}

void writeStringField(std::vector<uint8_t>& out, const std::string& s) {
    writeVarUint(out, s.size());
    out.insert(out.end(), s.begin(), s.end());
}

std::string sanitizeFilename(const std::string& name) {
    std::string safe = name.empty() ? "macro" : name;
    for (char& c : safe) {
        if (c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    return safe;
}

std::string pathViewToString(asp::fs::PathView dir) {
    std::string s(dir);
    return s;
}

std::string joinPath(asp::fs::PathView dir, const std::string& filename) {
    std::filesystem::path p(pathViewToString(dir));
    p /= filename;
    return p.string();
}

} // namespace

MacroData extractNormalizedMacro(const MacroData& raw) {
    MacroData m = raw;

    std::stable_sort(m.inputs.begin(), m.inputs.end(), [](const MacroInput& a, const MacroInput& b) {
        if (a.frame != b.frame) return a.frame < b.frame;
        if (a.player2 != b.player2) return a.player2 < b.player2;
        return a.button < b.button;
    });

    std::sort(m.deaths.begin(), m.deaths.end());
    m.deaths.erase(std::unique(m.deaths.begin(), m.deaths.end()), m.deaths.end());

    if (m.durationFrames == 0 && !m.inputs.empty()) {
        m.durationFrames = m.inputs.back().frame;
    }
    if (m.framerate <= 0.0) {
        m.framerate = 240.0;
    }
    if (m.bot.name.empty()) {
        m.bot.name = "Path Finder";
    }
    return m;
}

std::string serializeJSON(const MacroData& rawMacro) {
    MacroData m = extractNormalizedMacro(rawMacro);

    matjson::Value root = matjson::Value::object();
    root["author"] = m.author;
    root["description"] = m.description;
    root["duration"] = static_cast<double>(m.durationFrames);
    root["gameVersion"] = m.gameVersion;
    root["framerate"] = m.framerate;
    root["seed"] = m.seed;
    root["coins"] = m.coins;
    root["ldm"] = m.ldm;
    root["platformer"] = m.platformer;

    matjson::Value botObj = matjson::Value::object();
    botObj["name"] = m.bot.name;
    botObj["version"] = m.bot.version;
    root["bot"] = botObj;

    matjson::Value levelObj = matjson::Value::object();
    levelObj["id"] = static_cast<double>(m.level.id);
    levelObj["name"] = m.level.name;
    root["level"] = levelObj;

    std::vector<matjson::Value> deathArr;
    deathArr.reserve(m.deaths.size());
    for (uint64_t d : m.deaths) {
        deathArr.push_back(matjson::Value(static_cast<double>(d)));
    }
    root["deaths"] = deathArr;

    std::vector<matjson::Value> inputArr;
    inputArr.reserve(m.inputs.size());
    for (const auto& in : m.inputs) {
        matjson::Value item = matjson::Value::object();
        item["frame"] = static_cast<double>(in.frame);
        item["button"] = static_cast<int>(in.button);
        item["player2"] = in.player2;
        item["down"] = in.down;
        inputArr.push_back(item);
    }
    root["inputs"] = inputArr;

    return root.dump(2);
}

std::vector<uint8_t> serializeGDR2(const MacroData& rawMacro) {
    MacroData m = extractNormalizedMacro(rawMacro);
    std::vector<uint8_t> out;
    out.reserve(256 + m.inputs.size() * 4);

    out.push_back('G');
    out.push_back('D');
    out.push_back('R');
    writeVarUint(out, 2);
    writeStringField(out, "gdr.Input");

    writeStringField(out, m.author);
    writeStringField(out, m.description);
    writeVarUint(out, m.durationFrames);
    writeVarInt(out, m.gameVersion);
    writeVarUint(out, static_cast<uint64_t>(std::llround(m.framerate)));
    writeVarInt(out, m.seed);
    writeVarInt(out, m.coins);
    out.push_back(m.ldm ? 1 : 0);
    out.push_back(m.platformer ? 1 : 0);
    writeStringField(out, m.bot.name);
    writeVarInt(out, m.bot.version);
    writeVarUint(out, m.level.id);
    writeStringField(out, m.level.name);
    writeVarUint(out, 0);

    writeVarUint(out, m.deaths.size());
    uint64_t prevDeath = 0;
    for (uint64_t d : m.deaths) {
        writeVarUint(out, d >= prevDeath ? (d - prevDeath) : 0);
        prevDeath = d;
    }

    writeVarUint(out, m.inputs.size());
    uint64_t prevFrame = 0;
    for (const auto& in : m.inputs) {
        uint64_t delta = in.frame >= prevFrame ? (in.frame - prevFrame) : 0;
        prevFrame = in.frame;

        uint64_t packed = (delta << 4)
            | (static_cast<uint64_t>(in.player2 ? 1 : 0) << 3)
            | (static_cast<uint64_t>(in.button & 0x3) << 1)
            | (in.down ? 1ULL : 0ULL);

        writeVarUint(out, packed);
        writeVarUint(out, 0);
    }

    return out;
}

std::vector<uint8_t> serializeGDRLegacy(const MacroData& rawMacro) {
    MacroData m = extractNormalizedMacro(rawMacro);
    std::vector<uint8_t> out;
    out.reserve(128 + m.inputs.size() * 8);

    out.push_back('G');
    out.push_back('D');
    out.push_back('R');
    writeVarUint(out, 1);
    writeStringField(out, m.level.name);
    writeStringField(out, m.author);
    writeVarUint(out, static_cast<uint64_t>(std::llround(m.framerate)));
    writeVarUint(out, m.inputs.size());

    uint64_t prevFrame = 0;
    for (const auto& in : m.inputs) {
        uint64_t delta = in.frame >= prevFrame ? (in.frame - prevFrame) : 0;
        prevFrame = in.frame;
        writeVarUint(out, delta);
        out.push_back(static_cast<uint8_t>(in.button));
        out.push_back(in.player2 ? 1 : 0);
        out.push_back(in.down ? 1 : 0);
    }

    return out;
}

Result<std::string> exportMacroFile(
    const MacroData& rawMacro,
    ExportFormat format,
    asp::fs::PathView outputDir
) {
    MacroData m = extractNormalizedMacro(rawMacro);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(pathViewToString(outputDir)), ec);

    std::string baseName = sanitizeFilename(m.level.name);

    if (format == ExportFormat::JSON) {
        std::string filename = baseName + ".gdr.json";
        std::string target = joinPath(outputDir, filename);
        auto data = serializeJSON(m);
        if (auto res = file::writeString(target, data); !res) {
            return Err("Failed to write .gdr.json macro");
        }
        return Ok(filename);
    }

    if (format == ExportFormat::GDR2) {
        std::string filename = baseName + ".gdr2";
        std::string target = joinPath(outputDir, filename);
        auto bytes = serializeGDR2(m);
        if (auto res = file::writeBinary(target, bytes); !res) {
            return Err("Failed to write .gdr2 macro");
        }
        return Ok(filename);
    }

    std::string filename = baseName + ".gdr";
    std::string target = joinPath(outputDir, filename);
    auto bytes = serializeGDRLegacy(m);
    if (auto res = file::writeBinary(target, bytes); !res) {
        return Err("Failed to write .gdr macro");
    }
    return Ok(filename);
}

} // namespace pathfinder::macro
