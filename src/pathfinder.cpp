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
}

Engine& Engine::get() {
    static Engine instance;
    if (!instance.m_initialized) {
        instance.m_ai.loadFromDisk();
        instance.m_initialized = true;
    }
    return instance;
}

HitboxCategory Engine::classifyObject(GameObject* obj) const {
    if (!obj) return HitboxCategory::Other;

    switch (obj->m_objectType) {
        case GameObjectType::Hazard:
        case GameObjectType::AnimatedHazard:
            return HitboxCategory::Hazard;

        case GameObjectType::Solid:
        case GameObjectType::Slope:
        case GameObjectType::HazardSlope:
            return HitboxCategory::Solid;

        case GameObjectType::YellowJumpPad:
        case GameObjectType::PinkJumpPad:
        case GameObjectType::RedJumpPad:
        case GameObjectType::GravityPad:
        case GameObjectType::YellowJumpOrb:
        case GameObjectType::PinkJumpOrb:
        case GameObjectType::RedJumpOrb:
        case GameObjectType::GreenOrb:
        case GameObjectType::BlueOrb:
        case GameObjectType::BlackOrb:
        case GameObjectType::TeleportPortal:
        case GameObjectType::GravityPortal:
        case GameObjectType::MirrorPortal:
        case GameObjectType::DualPortal:
        case GameObjectType::PlayerSpeed:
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
    snap.velX = player->m_playerSpeed * 311.58f;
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
    float lookAheadX,
    float rangeY
) const {
    std::vector<NearbyObjectInfo> result;
    if (!playLayer || !playLayer->m_objects) return result;

    result.reserve(64);
    CCObject* item = nullptr;
    CCARRAY_FOREACH(playLayer->m_objects, item) {
        auto obj = typeinfo_cast<GameObject*>(item);
        if (!obj) continue;

        float dx = obj->getPositionX() - player.x;
        if (dx < -60.f || dx > lookAheadX) continue;

        float dy = obj->getPositionY() - player.y;
        if (std::abs(dy) > rangeY) continue;

        auto rect = obj->getObjectRect();
        NearbyObjectInfo info;
        info.relX = dx;
        info.relY = dy;
        info.width = rect.size.width;
        info.height = rect.size.height;
        info.category = classifyObject(obj);
        result.push_back(info);
    }
    return result;
}

std::array<float, 8> OnDeviceAI::extractFeatures(
    PlayerSnapshot const& player,
    std::vector<NearbyObjectInfo> const& nearby
) const {
    float minHazardDist = 420.f;
    float hazardRelY = 0.f;
    float minSolidDist = 420.f;
    float minInteractableDist = 420.f;

    for (auto const& obj : nearby) {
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
        1.f - std::clamp(minHazardDist / 420.f, 0.f, 1.f),
        1.f - std::clamp(minSolidDist / 420.f, 0.f, 1.f),
        1.f - std::clamp(minInteractableDist / 420.f, 0.f, 1.f),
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
    float stepReward
) {
    ExperienceSample sample;
    sample.features = features;
    sample.action = action ? 1 : 0;
    sample.reward = fromPlayer ? (stepReward + 0.15f) : stepReward;

    if (m_buffer.size() >= kMaxBuffer) {
        m_buffer.erase(m_buffer.begin());
    }
    m_buffer.push_back(sample);
}

void OnDeviceAI::applyOutcomeReward(float terminalReward, size_t recentSteps) {
    if (m_buffer.empty()) return;
    size_t start = m_buffer.size() > recentSteps ? m_buffer.size() - recentSteps : 0;
    for (size_t i = start; i < m_buffer.size(); ++i) {
        float weight = static_cast<float>(i - start + 1) / static_cast<float>(m_buffer.size() - start);
        m_buffer[i].reward += terminalReward * weight;
    }
    trainBatch(4, 0.015f);
    saveToDisk();
}

void OnDeviceAI::trainBatch(size_t epochs, float learningRate) {
    if (m_buffer.empty()) return;

    for (size_t e = 0; e < epochs; ++e) {
        for (auto const& sample : m_buffer) {
            float pred = predictHoldProbability(sample.features);
            float target = static_cast<float>(sample.action);
            float scale = std::clamp(1.f + sample.reward, 0.1f, 3.0f);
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
    saveToDisk();
}

std::filesystem::path OnDeviceAI::modelFilePath() const {
    return Mod::get()->getSaveDir() / "pathfinder_ai_model.bin";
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

DecisionResult Engine::evaluateStep(
    PlayLayer* playLayer,
    PlayerObject* player,
    bool useAiPolicy
) {
    DecisionResult res;
    auto snap = capturePlayer(player);
    auto nearby = scanNearbyObjects(playLayer, snap);

    for (auto const& obj : nearby) {
        switch (obj.category) {
            case HitboxCategory::Hazard: ++res.nearestHazards; break;
            case HitboxCategory::Solid: ++res.nearestSolids; break;
            case HitboxCategory::Interactable: ++res.nearestInteractables; break;
            case HitboxCategory::Other: ++res.nearestOther; break;
        }
    }

    auto features = m_ai.extractFeatures(snap, nearby);
    float prob = m_ai.predictHoldProbability(features);

    float heuristicHold = 0.5f;
    if (snap.isGrounded && features[2] > 0.35f) {
        heuristicHold = 0.8f;
    } else if (snap.gamemodeId == 4) {
        heuristicHold = (features[1] > 0.f) ? 0.75f : 0.25f;
    }

    float blended = (m_ai.totalUpdates() < 64)
        ? (0.5f * prob + 0.5f * heuristicHold)
        : prob;

    res.holdConfidence = std::clamp(blended, 0.f, 1.f);
    res.shouldHold = res.holdConfidence >= 0.5f;

    if (useAiPolicy && player && !snap.isDead) {
        if (res.shouldHold != m_lastHoldState) {
            player->pushButton(PlayerButton::Jump);
            if (!res.shouldHold) {
                player->releaseButton(PlayerButton::Jump);
            }
            m_lastHoldState = res.shouldHold;
        }
    }

    m_lastFeatures = features;
    m_lastAction = res.shouldHold ? 1 : 0;
    return res;
}

void Engine::onFrameTick(PlayLayer* playLayer, PlayerObject* player) {
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (!playLayer || !player) return;

    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");

    evaluateStep(playLayer, player, selfPlay);

    if (selfPlay) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, false, 0.02f);
    } else if (learnFromPlayer) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, true, 0.01f);
    }
}

void Engine::onPlayerInputChanged(PlayLayer* playLayer, PlayerObject* player, bool holding) {
    m_lastHoldState = holding;
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (!Mod::get()->getSettingValue<bool>("ai-learn-player")) return;
    if (!playLayer || !player) return;

    auto snap = capturePlayer(player);
    snap.isHolding = holding;
    auto nearby = scanNearbyObjects(playLayer, snap);
    auto features = m_ai.extractFeatures(snap, nearby);
    m_ai.recordStep(features, holding ? 1 : 0, true, 0.25f);
}

void Engine::onAttemptReset(PlayLayer*, PlayerObject*, bool died) {
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");
    if (!selfPlay && !learnFromPlayer) return;

    m_ai.applyOutcomeReward(died ? -1.5f : 0.75f);
}

} // namespace pathfinder
