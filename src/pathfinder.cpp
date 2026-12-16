#include "pathfinder.hpp"
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

namespace pathfinder {

namespace {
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
    auto decision = m_ai.decide(features, snap.x, snap.y, applyAiControl && player && !snap.isDead);
    res.holdConfidence = decision.confidence;
    res.shouldHold = decision.hold;

    // Preview dots: ask the same model what it would do if the player were further ahead on
    // the *real* upcoming terrain (same player state, objects re-measured from each dot).
    constexpr int kDotCount = 10;
    constexpr float kDotSpacingX = 36.f;
    res.dots.reserve(kDotCount);

    std::vector<NearbyObjectInfo> shifted = nearby;
    for (int i = 1; i <= kDotCount; ++i) {
        float dx = kDotSpacingX * static_cast<float>(i);
        float dotX = snap.x + dx;
        float dotY = snap.y;

        for (size_t k = 0; k < nearby.size(); ++k) {
            shifted[k].relX = nearby[k].relX - dx;
        }
        auto dotFeatures = m_ai.extractFeatures(snap, shifted);

        PredictionDot dot;
        dot.x = dotX;
        dot.y = dotY;
        dot.probability = m_ai.confidenceAt(dotFeatures, dotX, dotY);
        dot.shouldJumpHere = dot.probability >= 0.55f;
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

void Engine::onLevelLoaded(std::string const& levelName) {
    // Death spots are positions in one specific level, and the spawn point belongs to the
    // level too; neither may leak into the next level the player opens.
    if (levelName != m_levelKey) {
        m_levelKey = levelName;
        m_ai.clearDeathSpots();
    }
    m_activeTriggerSamples.clear();
    m_spawnPos = CCPointZero;
    m_hasSpawnPos = false;
    m_deathLearnedThisAttempt = false;
    m_badHitboxInAttempt = false;
    m_lastHoldState = false;
    m_ai.beginAttempt();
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

    // When a human is playing, the label is what they are *actually* doing. (It used to be the
    // AI's own prediction, so "learn from player" mostly learned to agree with itself.)
    if (!selfPlay) {
        m_lastAction = m_lastHoldState ? 1 : 0;
    }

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
    m_ai.beginAttempt();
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
