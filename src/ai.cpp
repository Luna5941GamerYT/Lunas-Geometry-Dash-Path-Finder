#include "pathfinder.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

using namespace geode::prelude;

namespace pathfinder {

namespace {
    float sigmoid(float x) {
        x = std::clamp(x, -12.f, 12.f);
        return 1.f / (1.f + std::exp(-x));
    }

    float tanhFast(float x) {
        x = std::clamp(x, -6.f, 6.f);
        return std::tanh(x);
    }

    constexpr uint32_t kAiMagic = 0x50464149;
    constexpr uint32_t kAiVersion = 3;
}

OnDeviceAI::OnDeviceAI() {
    initNetwork();
}

uint32_t OnDeviceAI::nextRandom() {
    m_rng ^= m_rng >> 12;
    m_rng ^= m_rng << 25;
    m_rng ^= m_rng >> 27;
    return static_cast<uint32_t>((m_rng * 0x2545F4914F6CDD1Dull) >> 32);
}

float OnDeviceAI::randomUnit() {
    return static_cast<float>(nextRandom()) / static_cast<float>(0xFFFFFFFFu);
}

void OnDeviceAI::initNetwork() {
    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;
    const float scale = 1.f / std::sqrt(static_cast<float>(F));

    m_params.fill(0.f);
    for (size_t i = 0; i < F * H; ++i) {
        m_params[i] = (randomUnit() * 2.f - 1.f) * scale;
    }

    size_t outWOffset = F * H + H;
    const float outScale = 1.f / std::sqrt(static_cast<float>(H));
    for (size_t h = 0; h < H; ++h) {
        m_params[outWOffset + h] = (randomUnit() * 2.f - 1.f) * outScale;
    }

    m_usePrior = true;
}

Features OnDeviceAI::extractFeatures(
    PlayerSnapshot const& player,
    std::vector<NearbyObjectInfo> const& nearby
) const {
    constexpr float kRange = 440.f;
    constexpr float kNearRange = 150.f;

    float minHazardDist = kRange;
    float hazardRelY = 0.f;
    float solidRelY = 0.f;
    float minSolidDist = kRange;
    float minInteractableDist = kRange;
    float aboveClearance = 220.f;
    float belowClearance = 220.f;

    NearbyObjectInfo const* nearestHazard = nullptr;

    for (auto const& obj : nearby) {
        if (obj.category == HitboxCategory::SpawnAntiCheat) continue;
        if (obj.relX < -15.f) continue;

        float dist = std::hypot(obj.relX, obj.relY);
        if (obj.category == HitboxCategory::Hazard && dist < minHazardDist) {
            minHazardDist = dist;
            hazardRelY = obj.relY;
            nearestHazard = &obj;
        } else if (obj.category == HitboxCategory::Solid && dist < minSolidDist) {
            minSolidDist = dist;
            solidRelY = obj.relY;
        } else if (obj.category == HitboxCategory::Interactable && dist < minInteractableDist) {
            minInteractableDist = dist;
        }

        if (obj.relX >= -10.f && obj.relX <= 220.f &&
            (obj.category == HitboxCategory::Hazard || obj.category == HitboxCategory::Solid)) {
            float halfH = std::max(8.f, obj.height * 0.5f);
            if (obj.relY > 0.f) {
                aboveClearance = std::min(aboveClearance, obj.relY - halfH);
            } else {
                belowClearance = std::min(belowClearance, -obj.relY - halfH);
            }
        }
    }

    bool isJumpStyle =
        player.gamemodeId == static_cast<int>(GamemodeId::Cube) ||
        player.gamemodeId == static_cast<int>(GamemodeId::Ball) ||
        player.gamemodeId == static_cast<int>(GamemodeId::UFO) ||
        player.gamemodeId == static_cast<int>(GamemodeId::Robot) ||
        player.gamemodeId == static_cast<int>(GamemodeId::Spider);

    float ahead = nearestHazard ? std::max(0.f, nearestHazard->relX) : kNearRange;
    float speed = std::max(200.f, player.velX);
    float secondsToHazard = ahead / speed;
    float clearanceBias = std::clamp((aboveClearance - belowClearance) / 140.f, -1.5f, 1.5f);

    return {
        std::clamp(player.velY / 18.f, -1.5f, 1.5f),
        clearanceBias,
        1.f - std::clamp(minHazardDist / kRange, 0.f, 1.f),
        1.f - std::clamp(minSolidDist / kRange, 0.f, 1.f),
        1.f - std::clamp(minInteractableDist / kRange, 0.f, 1.f),
        player.isGrounded ? 1.f : 0.f,
        player.isUpsideDown ? 1.f : 0.f,
        isJumpStyle ? 1.f : 0.f,
        nearestHazard ? (1.f - std::clamp(ahead / kNearRange, 0.f, 1.f)) : 0.f,
        nearestHazard ? std::clamp(1.f - secondsToHazard / 0.8f, 0.f, 1.f) : 0.f,
        std::clamp(solidRelY / 150.f, -1.5f, 1.5f),
        std::clamp(hazardRelY / 150.f, -1.5f, 1.5f)
    };
}

float OnDeviceAI::predictHoldProbability(Features const& features) const {
    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;
    constexpr size_t hBiasOffset = F * H;
    constexpr size_t outWOffset = hBiasOffset + H;
    constexpr size_t outBiasOffset = outWOffset + H;

    std::array<float, H> hidden{};
    for (size_t h = 0; h < H; ++h) {
        float sum = m_params[hBiasOffset + h];
        for (size_t f = 0; f < F; ++f) {
            sum += features[f] * m_params[f * H + h];
        }
        hidden[h] = tanhFast(sum);
    }

    float out = m_params[outBiasOffset];
    for (size_t h = 0; h < H; ++h) {
        out += hidden[h] * m_params[outWOffset + h];
    }

    return sigmoid(out);
}

void OnDeviceAI::recordStep(
    Features const& features,
    int action,
    bool fromPlayer,
    float stepReward,
    float x,
    float y,
    int gamemodeId
) {
    ExperienceSample sample;
    sample.features = features;
    sample.action = action ? 1 : 0;
    sample.reward = fromPlayer ? (stepReward + 0.25f) : stepReward;
    sample.x = x;
    sample.y = y;
    sample.gamemodeId = gamemodeId;
    sample.fromPlayer = fromPlayer;

    if (m_buffer.size() >= kMaxBuffer) {
        m_buffer.erase(m_buffer.begin());
    }
    m_buffer.push_back(sample);
}

void OnDeviceAI::recordDeathSpot(float x, float y, int actionAtDeath, int gamemodeId) {
    for (auto& spot : m_deathSpots) {
        if (spot.gamemodeId == gamemodeId && std::hypot(spot.x - x, spot.y - y) < 60.f) {
            ++spot.deaths;
            spot.x = (spot.x + x) * 0.5f;
            spot.y = (spot.y + y) * 0.5f;
            spot.lastAction = actionAtDeath;
            if (spot.deaths >= 4) {
                spot.quarantined = true;
            }
            return;
        }
    }

    if (m_deathSpots.size() >= kMaxDeathSpots) {
        m_deathSpots.erase(m_deathSpots.begin());
    }
    m_deathSpots.push_back(DeathSpotMemory{x, y, 1, actionAtDeath, gamemodeId, false});
}

bool OnDeviceAI::isSpotQuarantined(float x, float y, int gamemodeId) const {
    for (auto const& spot : m_deathSpots) {
        if (spot.gamemodeId == gamemodeId && spot.quarantined &&
            std::hypot(spot.x - x, spot.y - y) < 75.f) {
            return true;
        }
    }
    return false;
}

float OnDeviceAI::deathPenaltyAt(float x, float y, int candidateAction, int gamemodeId) const {
    float penalty = 0.f;
    for (auto const& spot : m_deathSpots) {
        // Quarantined spots disable oscillating penalties so the mode controller can stabilize.
        if (spot.gamemodeId != gamemodeId || spot.quarantined || spot.deaths < 2) continue;
        float dist = std::hypot(spot.x - x, spot.y - y);
        if (dist < 60.f && spot.lastAction == candidateAction) {
            float proximity = 1.f - (dist / 60.f);
            penalty += std::min(0.18f, 0.06f * static_cast<float>(spot.deaths - 1)) * proximity;
        }
    }
    return penalty;
}

void OnDeviceAI::clearDeathSpots() {
    m_deathSpots.clear();
}

void OnDeviceAI::discardRecentSteps(size_t recentSteps) {
    if (m_buffer.empty() || recentSteps == 0) return;
    size_t count = std::min(recentSteps, m_buffer.size());
    m_buffer.erase(m_buffer.end() - count, m_buffer.end());
}

void OnDeviceAI::applyOutcomeReward(float terminalReward, size_t recentSteps, bool allowTrain) {
    ++m_episodes;
    if (m_buffer.empty()) return;

    size_t start = m_buffer.size() > recentSteps ? m_buffer.size() - recentSteps : 0;
    size_t span = std::max<size_t>(1, m_buffer.size() - start);
    for (size_t i = start; i < m_buffer.size(); ++i) {
        float weight = static_cast<float>(i - start + 1) / static_cast<float>(span);
        float spotPenalty = (terminalReward < 0.f)
            ? deathPenaltyAt(m_buffer[i].x, m_buffer[i].y, m_buffer[i].action, m_buffer[i].gamemodeId)
            : 0.f;
        float delta = (terminalReward - spotPenalty) * weight;
        if (m_buffer[i].fromPlayer && terminalReward < 0.f) {
            delta *= 0.25f;
        }
        m_buffer[i].reward = std::clamp(m_buffer[i].reward + delta, -2.f, 2.f);
    }

    if (allowTrain) {
        trainBatch(4, 0.01f);
        saveToDisk();
    }
}

void OnDeviceAI::trainBatch(size_t epochs, float learningRate) {
    if (m_buffer.empty()) return;

    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;
    constexpr size_t hBiasOffset = F * H;
    constexpr size_t outWOffset = hBiasOffset + H;
    constexpr size_t outBiasOffset = outWOffset + H;

    std::array<float, H> hidden{};

    for (size_t e = 0; e < epochs; ++e) {
        for (auto const& sample : m_buffer) {
            if (!sample.fromPlayer && sample.reward < -0.6f) continue;

            for (size_t h = 0; h < H; ++h) {
                float sum = m_params[hBiasOffset + h];
                for (size_t f = 0; f < F; ++f) {
                    sum += sample.features[f] * m_params[f * H + h];
                }
                hidden[h] = tanhFast(sum);
            }

            float out = m_params[outBiasOffset];
            for (size_t h = 0; h < H; ++h) {
                out += hidden[h] * m_params[outWOffset + h];
            }

            float pred = sigmoid(out);
            float target = static_cast<float>(sample.action);
            float scale = std::clamp(0.25f + std::abs(sample.reward), 0.15f, 1.5f);
            float dOut = (pred - target) * scale;

            for (size_t h = 0; h < H; ++h) {
                float gradOutW = dOut * hidden[h];
                float dHidden = dOut * m_params[outWOffset + h] * (1.f - hidden[h] * hidden[h]);

                m_params[outWOffset + h] = std::clamp(
                    m_params[outWOffset + h] - learningRate * gradOutW, -3.f, 3.f
                );
                m_params[hBiasOffset + h] = std::clamp(
                    m_params[hBiasOffset + h] - learningRate * dHidden, -3.f, 3.f
                );

                for (size_t f = 0; f < F; ++f) {
                    size_t idx = f * H + h;
                    m_params[idx] = std::clamp(
                        m_params[idx] - learningRate * dHidden * sample.features[f], -3.f, 3.f
                    );
                }
            }

            m_params[outBiasOffset] = std::clamp(
                m_params[outBiasOffset] - learningRate * dOut, -3.f, 3.f
            );
            ++m_updates;
        }
    }
}

void OnDeviceAI::resetModel() {
    m_updates = 0;
    m_episodes = 0;
    m_buffer.clear();
    m_deathSpots.clear();
    initNetwork();
    saveToDisk();
}

std::filesystem::path OnDeviceAI::modelFilePath() const {
    auto saveDir = Mod::get()->getSaveDir();
    return std::filesystem::path(std::string(saveDir.string())) / "pathfinder_ai_model.bin";
}

std::filesystem::path OnDeviceAI::exportFilePath() const {
    auto saveDir = Mod::get()->getSaveDir();
    return std::filesystem::path(std::string(saveDir.string())) / "pathfinder_ai_export.txt";
}

void OnDeviceAI::saveToDisk() const {
    auto path = modelFilePath();
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;

    uint32_t paramCount = static_cast<uint32_t>(m_params.size());
    out.write(reinterpret_cast<char const*>(&kAiMagic), sizeof(kAiMagic));
    out.write(reinterpret_cast<char const*>(&kAiVersion), sizeof(kAiVersion));
    out.write(reinterpret_cast<char const*>(&paramCount), sizeof(paramCount));
    out.write(reinterpret_cast<char const*>(m_params.data()), sizeof(float) * m_params.size());
    out.write(reinterpret_cast<char const*>(&m_updates), sizeof(m_updates));
    out.write(reinterpret_cast<char const*>(&m_episodes), sizeof(m_episodes));
}

void OnDeviceAI::loadFromDisk() {
    auto path = modelFilePath();
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return;

    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t paramCount = 0;
    in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    in.read(reinterpret_cast<char*>(&version), sizeof(version));
    in.read(reinterpret_cast<char*>(&paramCount), sizeof(paramCount));
    if (magic != kAiMagic || version != kAiVersion || paramCount != m_params.size()) return;

    in.read(reinterpret_cast<char*>(m_params.data()), sizeof(float) * m_params.size());
    in.read(reinterpret_cast<char*>(&m_updates), sizeof(m_updates));
    in.read(reinterpret_cast<char*>(&m_episodes), sizeof(m_episodes));
}

bool OnDeviceAI::exportToFile() const {
    auto path = exportFilePath();
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "PFAI_EXPORT_V3\n";
    out << "episodes " << m_episodes << "\n";
    out << "updates " << m_updates << "\n";
    out << "params " << m_params.size();
    for (float p : m_params) {
        out << " " << p;
    }
    out << "\n";
    return out.good();
}

bool OnDeviceAI::importFromFile() {
    auto path = exportFilePath();
    std::ifstream in(path, std::ios::in);
    if (!in.is_open()) return false;

    std::string header;
    if (!std::getline(in, header) || header != "PFAI_EXPORT_V3") return false;

    std::string tag;
    size_t episodes = 0;
    size_t updates = 0;
    size_t count = 0;
    std::array<float, kParamCount> params{};

    if (!(in >> tag >> episodes) || tag != "episodes") return false;
    if (!(in >> tag >> updates) || tag != "updates") return false;
    if (!(in >> tag >> count) || tag != "params" || count != params.size()) return false;
    for (size_t i = 0; i < params.size(); ++i) {
        if (!(in >> params[i])) return false;
    }

    m_episodes = episodes;
    m_updates = updates;
    m_params = params;
    saveToDisk();
    return true;
}

} // namespace pathfinder
