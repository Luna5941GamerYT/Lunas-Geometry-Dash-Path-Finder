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

    int detectGamemodeId(PlayerObject* player) {
        if (!player) return 0;
        if (player->m_isShip) return 1;
        if (player->m_isBall) return 2;
        if (player->m_isBird) return 3;
        if (player->m_isDart) return 4;
        if (player->m_isRobot) return 5;
        if (player->m_isSpider) return 6;
        if (player->m_isSwing) return 7;
        return 0;
    }

    bool rectsOverlap(cocos2d::CCRect const& a, cocos2d::CCRect const& b) {
        return a.getMinX() <= b.getMaxX() && a.getMaxX() >= b.getMinX() &&
               a.getMinY() <= b.getMaxY() && a.getMaxY() >= b.getMinY();
    }
}

Engine& Engine::get() {
    static Engine instance;
    if (!instance.m_initialized) {
        instance.m_ai.loadFromDisk();
        instance.m_initialized = true;
    }
    return instance;
}

bool Engine::isAiControlling() const {
    return Mod::get()->getSettingValue<bool>("enabled") &&
           Mod::get()->getSettingValue<bool>("ai-self-play");
}

HitboxCategory Engine::classifyObject(GameObject* obj, CCPoint spawnPos) const {
    if (!obj) return HitboxCategory::Other;

    // Ignore RobTop's spawn anti-cheat hitbox marker near the player spawn point
    if (m_hasSpawnPos && std::hypot(obj->getPositionX() - spawnPos.x, obj->getPositionY() - spawnPos.y) < 36.f) {
        if (obj->m_objectType == GameObjectType::Hazard || obj->m_objectType == GameObjectType::AnimatedHazard) {
            return HitboxCategory::SpawnAntiCheat;
        }
    }

    switch (obj->m_objectType) {
        case GameObjectType::Hazard:
        case GameObjectType::AnimatedHazard:
            return HitboxCategory::Hazard;

        case GameObjectType::Solid:
        case GameObjectType::Slope:
            return HitboxCategory::Solid;

        case GameObjectType::YellowJumpPad:
        case GameObjectType::PinkJumpPad:
        case GameObjectType::RedJumpPad:
        case GameObjectType::GravityPad:
        case GameObjectType::TeleportPortal:
        case GameObjectType::DualPortal:
        case GameObjectType::CubePortal:
        case GameObjectType::ShipPortal:
        case GameObjectType::BallPortal:
        case GameObjectType::UfoPortal:
        case GameObjectType::WavePortal:
        case GameObjectType::RobotPortal:
        case GameObjectType::SpiderPortal:
        case GameObjectType::SwingPortal:
            return HitboxCategory::Interactable;

        default:
            return HitboxCategory::Other;
    }
}

PlayerSnapshot Engine::capturePlayer(PlayerObject* player) const {
    PlayerSnapshot snap;
    if (!player) return snap;

    auto pos = player->getPosition();
    snap.x = pos.x;
    snap.y = pos.y;
    snap.velY = static_cast<float>(player->m_yVelocity);
    snap.velX = std::max(200.f, player->m_playerSpeed * 311.58f);
    snap.isGrounded = player->m_isOnGround;
    snap.isUpsideDown = player->m_isUpsideDown;
    snap.isDead = player->m_isDead;
    snap.gamemodeId = detectGamemodeId(player);
    snap.isHolding = m_lastHoldState;
    return snap;
}

std::vector<NearbyObjectInfo> Engine::scanNearbyObjects(
    PlayLayer* playLayer,
    PlayerSnapshot const& player,
    CCPoint spawnPos,
    float lookAheadX,
    float rangeY
) const {
    std::vector<NearbyObjectInfo> result;
    if (!playLayer || !playLayer->m_objects) return result;

    result.reserve(64);
    for (auto obj : CCArrayExt<GameObject*>(playLayer->m_objects)) {
        if (!obj) continue;

        float objX = obj->getPositionX();
        float objY = obj->getPositionY();
        float dx = objX - player.x;
        if (dx < -80.f || dx > lookAheadX) continue;

        float dy = objY - player.y;
        if (std::abs(dy) > rangeY) continue;

        auto rect = obj->getObjectRect();
        NearbyObjectInfo info;
        info.x = objX;
        info.y = objY;
        info.relX = dx;
        info.relY = dy;
        info.width = rect.size.width;
        info.height = rect.size.height;
        info.category = classifyObject(obj, spawnPos);
        result.push_back(info);
    }
    return result;
}

std::array<float, 8> OnDeviceAI::extractFeatures(
    PlayerSnapshot const& player,
    std::vector<NearbyObjectInfo> const& nearby
) const {
    float minHazardDist = 440.f;
    float hazardRelY = 0.f;
    float minSolidDist = 440.f;
    float minInteractableDist = 440.f;

    for (auto const& obj : nearby) {
        if (obj.category == HitboxCategory::SpawnAntiCheat) continue;
        if (obj.relX < -15.f) continue;

        float dist = std::hypot(obj.relX, obj.relY);
        if (obj.category == HitboxCategory::Hazard && dist < minHazardDist) {
            minHazardDist = dist;
            hazardRelY = obj.relY;
        } else if (obj.category == HitboxCategory::Solid && dist < minSolidDist) {
            minSolidDist = dist;
        } else if (obj.category == HitboxCategory::Interactable && dist < minInteractableDist) {
            minInteractableDist = dist;
        }
    }

    return {
        std::clamp(player.velY / 18.f, -1.5f, 1.5f),
        std::clamp(hazardRelY / 150.f, -1.5f, 1.5f),
        1.f - std::clamp(minHazardDist / 440.f, 0.f, 1.f),
        1.f - std::clamp(minSolidDist / 440.f, 0.f, 1.f),
        1.f - std::clamp(minInteractableDist / 440.f, 0.f, 1.f),
        player.isGrounded ? 1.f : 0.f,
        player.isUpsideDown ? 1.f : 0.f,
        std::clamp(static_cast<float>(player.gamemodeId) / 7.f, 0.f, 1.f)
    };
}

float OnDeviceAI::predictHoldProbability(std::array<float, 8> const& features) const {
    float z = m_bias;
    for (size_t i = 0; i < features.size(); ++i) {
        z += m_weights[i] * features[i];
    }
    return sigmoid(z);
}

void OnDeviceAI::recordStep(
    std::array<float, 8> const& features,
    int action,
    bool fromPlayer,
    float stepReward,
    float x,
    float y
) {
    ExperienceSample sample;
    sample.features = features;
    sample.action = action ? 1 : 0;
    sample.reward = fromPlayer ? (stepReward + 0.15f) : stepReward;
    sample.x = x;
    sample.y = y;

    if (m_buffer.size() >= kMaxBuffer) {
        m_buffer.erase(m_buffer.begin());
    }
    m_buffer.push_back(sample);
}

void OnDeviceAI::recordDeathSpot(float x, float y, int actionAtDeath) {
    for (auto& spot : m_deathSpots) {
        if (std::hypot(spot.x - x, spot.y - y) < 55.f) {
            ++spot.deaths;
            spot.x = (spot.x + x) * 0.5f;
            spot.y = (spot.y + y) * 0.5f;
            spot.lastAction = actionAtDeath;
            return;
        }
    }

    if (m_deathSpots.size() >= kMaxDeathSpots) {
        m_deathSpots.erase(m_deathSpots.begin());
    }
    m_deathSpots.push_back(DeathSpotMemory{x, y, 1, actionAtDeath});
}

float OnDeviceAI::deathPenaltyAt(float x, float y, int candidateAction) const {
    float penalty = 0.f;
    for (auto const& spot : m_deathSpots) {
        float dist = std::hypot(spot.x - x, spot.y - y);
        if (dist < 65.f && spot.lastAction == candidateAction) {
            float proximity = 1.f - (dist / 65.f);
            penalty += std::min(0.65f, 0.22f * static_cast<float>(spot.deaths)) * proximity;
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

void OnDeviceAI::applyOutcomeReward(float terminalReward, size_t recentSteps) {
    if (m_buffer.empty()) return;
    size_t start = m_buffer.size() > recentSteps ? m_buffer.size() - recentSteps : 0;
    for (size_t i = start; i < m_buffer.size(); ++i) {
        float weight = static_cast<float>(i - start + 1) / static_cast<float>(m_buffer.size() - start);
        float spotPenalty = (terminalReward < 0.f)
            ? deathPenaltyAt(m_buffer[i].x, m_buffer[i].y, m_buffer[i].action)
            : 0.f;
        m_buffer[i].reward += (terminalReward - spotPenalty) * weight;
    }
    trainBatch(8, 0.025f);
    saveToDisk();
}

void OnDeviceAI::trainBatch(size_t epochs, float learningRate) {
    if (m_buffer.empty()) return;

    for (size_t e = 0; e < epochs; ++e) {
        for (auto const& sample : m_buffer) {
            float pred = predictHoldProbability(sample.features);
            float target = (sample.reward < -0.5f)
                ? (sample.action ? 0.f : 1.f)
                : static_cast<float>(sample.action);
            float scale = std::clamp(0.4f + std::abs(sample.reward), 0.2f, 3.0f);
            float error = (pred - target) * scale;

            for (size_t i = 0; i < m_weights.size(); ++i) {
                m_weights[i] -= learningRate * error * sample.features[i];
                m_weights[i] = std::clamp(m_weights[i], -5.f, 5.f);
            }
            m_bias -= learningRate * error;
            m_bias = std::clamp(m_bias, -5.f, 5.f);
            ++m_updates;
        }
    }
}

void OnDeviceAI::resetModel() {
    m_weights.fill(0.f);
    m_bias = 0.f;
    m_updates = 0;
    m_buffer.clear();
    m_deathSpots.clear();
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

    uint32_t magic = 0x50464149;
    uint32_t version = 1;
    out.write(reinterpret_cast<char const*>(&magic), sizeof(magic));
    out.write(reinterpret_cast<char const*>(&version), sizeof(version));
    out.write(reinterpret_cast<char const*>(m_weights.data()), sizeof(float) * m_weights.size());
    out.write(reinterpret_cast<char const*>(&m_bias), sizeof(m_bias));
    out.write(reinterpret_cast<char const*>(&m_updates), sizeof(m_updates));
}

void OnDeviceAI::loadFromDisk() {
    auto path = modelFilePath();
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return;

    uint32_t magic = 0;
    uint32_t version = 0;
    in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    in.read(reinterpret_cast<char*>(&version), sizeof(version));
    if (magic != 0x50464149 || version != 1) return;

    in.read(reinterpret_cast<char*>(m_weights.data()), sizeof(float) * m_weights.size());
    in.read(reinterpret_cast<char*>(&m_bias), sizeof(m_bias));
    in.read(reinterpret_cast<char*>(&m_updates), sizeof(m_updates));
}

bool OnDeviceAI::exportToFile() const {
    auto path = exportFilePath();
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "PFAI_EXPORT_V1\n";
    out << "updates " << m_updates << "\n";
    out << "bias " << m_bias << "\n";
    out << "weights";
    for (float w : m_weights) {
        out << " " << w;
    }
    out << "\n";
    return out.good();
}

bool OnDeviceAI::importFromFile() {
    auto path = exportFilePath();
    std::ifstream in(path, std::ios::in);
    if (!in.is_open()) return false;

    std::string header;
    if (!std::getline(in, header) || header != "PFAI_EXPORT_V1") return false;

    std::string tag;
    size_t updates = 0;
    float bias = 0.f;
    std::array<float, 8> weights{};

    if (!(in >> tag >> updates) || tag != "updates") return false;
    if (!(in >> tag >> bias) || tag != "bias") return false;
    if (!(in >> tag) || tag != "weights") return false;
    for (size_t i = 0; i < weights.size(); ++i) {
        if (!(in >> weights[i])) return false;
    }

    m_updates = updates;
    m_bias = bias;
    m_weights = weights;
    saveToDisk();
    return true;
}

void Engine::applyJumpInput(PlayerObject* player, bool hold) {
    if (!player) return;
    m_applyingAiInput = true;
    if (hold) {
        player->pushButton(PlayerButton::Jump);
    } else {
        player->releaseButton(PlayerButton::Jump);
    }
    m_applyingAiInput = false;
}

void Engine::updateTriggerHitboxes(PlayerSnapshot const& snap, std::vector<NearbyObjectInfo> const& nearby) {
    if (snap.isDead) {
        m_activeTriggerSamples.clear();
        return;
    }

    CCRect playerBox{snap.x - 10.f, snap.y - 10.f, 20.f, 20.f};
    bool insideAnyTrigger = false;

    for (auto const& obj : nearby) {
        if (obj.category != HitboxCategory::Interactable) continue;
        float w = std::max(14.f, obj.width);
        float h = std::max(14.f, obj.height);
        CCRect trigBox{obj.x - w * 0.5f, obj.y - h * 0.5f, w, h};
        if (rectsOverlap(playerBox, trigBox)) {
            insideAnyTrigger = true;
            break;
        }
    }

    if (insideAnyTrigger) {
        m_activeTriggerSamples.emplace_back(m_lastFeatures, m_lastAction);
    } else if (!m_activeTriggerSamples.empty()) {
        for (auto const& [f, act] : m_activeTriggerSamples) {
            m_ai.recordStep(f, act, !isAiControlling(), 0.45f, snap.x, snap.y);
        }
        m_activeTriggerSamples.clear();
    }
}

DecisionResult Engine::evaluateStep(
    PlayLayer* playLayer,
    PlayerObject* player,
    bool applyAiControl
) {
    DecisionResult res;
    if (!m_hasSpawnPos && player) {
        m_spawnPos = player->getPosition();
        m_hasSpawnPos = true;
    }

    auto snap = capturePlayer(player);
    auto nearby = scanNearbyObjects(playLayer, snap, m_spawnPos);
    res.hitboxes = nearby;

    CCRect playerBox{snap.x - 10.f, snap.y - 10.f, 20.f, 20.f};
    if (player) {
        playerBox = player->getObjectRect();
    }

    for (auto const& obj : nearby) {
        switch (obj.category) {
            case HitboxCategory::Hazard:
                ++res.nearestHazards;
                if (obj.width > 1.f && obj.height > 1.f) {
                    CCRect objBox{obj.x - obj.width * 0.5f, obj.y - obj.height * 0.5f, obj.width, obj.height};
                    if (rectsOverlap(playerBox, objBox)) {
                        res.badHitboxDetected = true;
                    }
                }
                break;
            case HitboxCategory::Solid:
                ++res.nearestSolids;
                break;
            case HitboxCategory::Interactable:
                ++res.nearestInteractables;
                break;
            case HitboxCategory::SpawnAntiCheat:
            case HitboxCategory::Other:
                ++res.nearestOther;
                break;
        }
    }

    updateTriggerHitboxes(snap, nearby);

    auto features = m_ai.extractFeatures(snap, nearby);
    float prob = m_ai.predictHoldProbability(features);

    float heuristicHold = 0.2f;
    if (snap.isGrounded && features[2] > 0.25f) {
        heuristicHold = 0.85f;
    } else if (snap.gamemodeId == 1 /* Ship */ || snap.gamemodeId == 4 /* Wave */) {
        heuristicHold = (features[1] > 0.f) ? 0.78f : 0.22f;
    } else if (features[4] > 0.45f && !snap.isGrounded) {
        heuristicHold = 0.72f;
    }

    float blended = (m_ai.totalUpdates() < 120)
        ? (0.35f * prob + 0.65f * heuristicHold)
        : prob;

    float holdPenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 1);
    float releasePenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 0);
    blended = std::clamp(blended - holdPenalty + releasePenalty, 0.f, 1.f);

    res.holdConfidence = blended;
    res.shouldHold = res.holdConfidence >= 0.52f;

    // Place dots horizontally in front of the player (no falling curve)
    constexpr int kDotCount = 10;
    constexpr float kDotSpacingX = 36.f;
    res.dots.reserve(kDotCount);

    for (int i = 1; i <= kDotCount; ++i) {
        float dotX = snap.x + kDotSpacingX * static_cast<float>(i);
        float dotY = snap.y;

        std::array<float, 8> f = features;
        f[2] = std::clamp(features[2] + (static_cast<float>(i) / kDotCount) * 0.45f, 0.f, 1.f);

        float p = (m_ai.totalUpdates() < 120)
            ? (0.35f * m_ai.predictHoldProbability(f) + 0.65f * heuristicHold)
            : m_ai.predictHoldProbability(f);

        p = std::clamp(p - m_ai.deathPenaltyAt(dotX, dotY, 1) + m_ai.deathPenaltyAt(dotX, dotY, 0), 0.f, 1.f);

        PredictionDot dot;
        dot.x = dotX;
        dot.y = dotY;
        dot.probability = p;
        dot.shouldJumpHere = p >= 0.55f;
        res.dots.push_back(dot);
    }

    if (applyAiControl && player && !snap.isDead) {
        if (res.shouldHold != m_lastHoldState) {
            applyJumpInput(player, res.shouldHold);
            m_lastHoldState = res.shouldHold;
        }
    }

    m_lastFeatures = features;
    m_lastAction = res.shouldHold ? 1 : 0;
    m_lastX = snap.x;
    m_lastY = snap.y;
    m_lastDecision = res;
    return res;
}

void Engine::onFrameTick(PlayLayer* playLayer, PlayerObject* player) {
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (!playLayer || !player) return;

    // Reset per-attempt learning guard when player spawns near start
    auto pos = player->getPosition();
    if (m_hasSpawnPos && std::hypot(pos.x - m_spawnPos.x, pos.y - m_spawnPos.y) < 12.f) {
        m_deathLearnedThisAttempt = false;
        m_badHitboxInAttempt = false;
    }

    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");

    evaluateStep(playLayer, player, selfPlay);

    if (selfPlay) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, false, 0.03f, m_lastX, m_lastY);
    } else if (learnFromPlayer) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, true, 0.02f, m_lastX, m_lastY);
    }
}

void Engine::onPlayerInputChanged(PlayLayer* playLayer, PlayerObject* player, bool holding) {
    if (isAiControlling() && !m_applyingAiInput) {
        return;
    }

    m_lastHoldState = holding;
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (!Mod::get()->getSettingValue<bool>("ai-learn-player")) return;
    if (!playLayer || !player) return;

    auto snap = capturePlayer(player);
    snap.isHolding = holding;
    auto nearby = scanNearbyObjects(playLayer, snap, m_spawnPos);
    auto features = m_ai.extractFeatures(snap, nearby);
    m_ai.recordStep(features, holding ? 1 : 0, true, 0.3f, snap.x, snap.y);
}

void Engine::onPlayerDeath(PlayLayer*, PlayerObject* player) {
    m_activeTriggerSamples.clear();
    if (m_lastHoldState && player) {
        applyJumpInput(player, false);
        m_lastHoldState = false;
    }

    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");
    if (!selfPlay && !learnFromPlayer) return;

    if (m_deathLearnedThisAttempt) return;
    m_deathLearnedThisAttempt = true;

    float deathX = player ? player->getPositionX() : m_lastX;
    float deathY = player ? player->getPositionY() : m_lastY;
    m_ai.recordDeathSpot(deathX, deathY, m_lastAction);
    m_ai.applyOutcomeReward(-2.0f, 80);
}

void Engine::onAttemptReset(PlayLayer* playLayer, PlayerObject* player, bool died) {
    m_activeTriggerSamples.clear();

    if (m_lastHoldState && player) {
        applyJumpInput(player, false);
        m_lastHoldState = false;
    }

    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");
    if (!selfPlay && !learnFromPlayer) return;

    if (died) {
        onPlayerDeath(playLayer, player);
    } else if (!m_deathLearnedThisAttempt && !m_badHitboxInAttempt) {
        m_ai.applyOutcomeReward(1.0f, 65);
    }

    m_deathLearnedThisAttempt = false;
    m_badHitboxInAttempt = false;
}

void Engine::onLevelComplete(PlayLayer*, PlayerObject*) {
    m_activeTriggerSamples.clear();
    m_spawnPos = CCPointZero;
    m_hasSpawnPos = false;
    m_deathLearnedThisAttempt = false;
    m_badHitboxInAttempt = false;
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    m_ai.applyOutcomeReward(1.5f, 90);
}

} // namespace pathfinder
