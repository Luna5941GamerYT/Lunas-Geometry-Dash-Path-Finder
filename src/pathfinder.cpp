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
        if (player->m_isShip) return static_cast<int>(GamemodeId::Ship);
        if (player->m_isBall) return static_cast<int>(GamemodeId::Ball);
        if (player->m_isBird) return static_cast<int>(GamemodeId::UFO);
        if (player->m_isDart) return static_cast<int>(GamemodeId::Wave);
        if (player->m_isRobot) return static_cast<int>(GamemodeId::Robot);
        if (player->m_isSpider) return static_cast<int>(GamemodeId::Spider);
        if (player->m_isSwing) return static_cast<int>(GamemodeId::Swing);
        return static_cast<int>(GamemodeId::Cube);
    }

    bool rectsOverlap(cocos2d::CCRect const& a, cocos2d::CCRect const& b) {
        return a.getMinX() <= b.getMaxX() && a.getMaxX() >= b.getMinX() &&
               a.getMinY() <= b.getMaxY() && a.getMaxY() >= b.getMinY();
    }

    OrbKind classifyOrbByObjectID(int id) {
        switch (id) {
            // Yellow / Pink / Red jump orbs
            case 36:   // Yellow orb
            case 141:  // Pink orb
            case 1333: // Red orb
                return OrbKind::Jump;

            // Blue / Green gravity orbs
            case 84:   // Blue orb
            case 1332: // Green orb
                return OrbKind::GravityFlip;

            // Black orb (drop / slam)
            case 1334:
                return OrbKind::BlackDrop;

            // Dash orbs (standard & gravity)
            case 1704:
            case 1751:
                return OrbKind::Dash;

            default:
                return OrbKind::None;
        }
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

HitboxCategory Engine::classifyObject(GameObject* obj, CCPoint spawnPos, OrbKind& outOrb) const {
    outOrb = OrbKind::None;
    if (!obj) return HitboxCategory::Other;

    if (m_hasSpawnPos && std::hypot(obj->getPositionX() - spawnPos.x, obj->getPositionY() - spawnPos.y) < 36.f) {
        if (obj->m_objectType == GameObjectType::Hazard || obj->m_objectType == GameObjectType::AnimatedHazard) {
            return HitboxCategory::SpawnAntiCheat;
        }
    }

    OrbKind orbById = classifyOrbByObjectID(obj->m_objectID);
    if (orbById != OrbKind::None) {
        outOrb = orbById;
        return HitboxCategory::Interactable;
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
            outOrb = OrbKind::Generic;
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

        OrbKind orb = OrbKind::None;
        auto cat = classifyObject(obj, spawnPos, orb);

        auto rect = obj->getObjectRect();
        NearbyObjectInfo info;
        info.x = objX;
        info.y = objY;
        info.relX = dx;
        info.relY = dy;
        info.width = rect.size.width;
        info.height = rect.size.height;
        info.category = cat;
        info.orbKind = orb;
        result.push_back(info);
    }
    return result;
}

float Engine::computeModeHeuristic(
    PlayerSnapshot const& snap,
    std::vector<NearbyObjectInfo> const& nearby,
    std::array<float, 8> const& features,
    OrbKind& outOrbKind,
    bool& outOrbPulseRequested,
    bool& outForceRelease
) const {
    outOrbKind = OrbKind::None;
    outOrbPulseRequested = false;
    outForceRelease = false;

    float clearanceBias = features[1];
    float hazardProximity = features[2];
    float velYNorm = features[0];
    float gravSign = snap.isUpsideDown ? -1.f : 1.f;

    // Prioritize nearest orb in trigger window
    NearbyObjectInfo const* targetOrb = nullptr;
    float bestDist = 9999.f;
    for (auto const& obj : nearby) {
        if (obj.category != HitboxCategory::Interactable || obj.orbKind == OrbKind::None) continue;
        if (obj.relX >= -14.f && obj.relX <= 62.f && std::abs(obj.relY) <= 56.f) {
            float d = std::hypot(obj.relX, obj.relY);
            if (d < bestDist) {
                bestDist = d;
                targetOrb = &obj;
            }
        }
    }

    if (targetOrb) {
        outOrbKind = targetOrb->orbKind;
        switch (targetOrb->orbKind) {
            case OrbKind::BlackDrop:
                outForceRelease = true;
                return 0.0f;

            case OrbKind::Dash:
                return 0.96f;

            case OrbKind::GravityFlip:
                if (clearanceBias * gravSign > 0.1f && m_orbPulseCooldown == 0) {
                    outOrbPulseRequested = true;
                    return 0.92f;
                }
                return 0.15f;

            case OrbKind::Jump:
            case OrbKind::Generic:
                if (m_orbPulseCooldown == 0) {
                    outOrbPulseRequested = true;
                    return 0.92f;
                }
                break;

            default:
                break;
        }
    }

    float h = 0.25f;
    switch (static_cast<GamemodeId>(snap.gamemodeId)) {
        case GamemodeId::Cube:
            h = (snap.isGrounded && hazardProximity > 0.24f) ? 0.88f : 0.15f;
            break;

        case GamemodeId::Ship:
        case GamemodeId::Swing: {
            float target = clearanceBias * gravSign * 0.9f - velYNorm * 0.35f;
            h = std::clamp(0.5f + target * 0.45f, 0.05f, 0.95f);
            break;
        }

        case GamemodeId::Wave: {
            float target = clearanceBias * gravSign * 1.15f - velYNorm * 0.45f;
            if (std::abs(clearanceBias) < 0.12f) {
                target = -velYNorm * 0.4f;
            }
            h = std::clamp(0.5f + target * 0.5f, 0.0f, 1.0f);
            break;
        }

        case GamemodeId::Ball:
        case GamemodeId::Spider:
            h = (snap.isGrounded && hazardProximity > 0.22f) ? 0.85f : 0.2f;
            break;

        case GamemodeId::UFO:
            h = (clearanceBias * gravSign > 0.2f && velYNorm * gravSign < 0.35f) ? 0.85f : 0.15f;
            break;

        case GamemodeId::Robot:
            if (snap.isGrounded && hazardProximity > 0.24f) {
                h = 0.88f;
            } else if (!snap.isGrounded && hazardProximity > 0.45f && velYNorm * gravSign > 0.f) {
                h = 0.72f;
            } else {
                h = 0.15f;
            }
            break;

        default:
            break;
    }

    return h;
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

    if (m_orbPulseCooldown > 0) --m_orbPulseCooldown;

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

    OrbKind activeOrb = OrbKind::None;
    bool orbPulseRequested = false;
    bool forceRelease = false;
    float heuristicHold = computeModeHeuristic(
        snap, nearby, features, activeOrb, orbPulseRequested, forceRelease
    );
    res.activeOrbKind = activeOrb;

    float aiWeight = std::clamp(static_cast<float>(m_ai.totalUpdates()) / 2500.f, 0.f, 0.45f);
    float blended = (1.f - aiWeight) * heuristicHold + aiWeight * prob;

    float holdPenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 1, snap.gamemodeId);
    float releasePenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 0, snap.gamemodeId);
    blended = std::clamp(blended - holdPenalty + releasePenalty, 0.f, 1.f);

    res.holdConfidence = forceRelease ? 0.f : blended;
    res.shouldHold = forceRelease ? false : (res.holdConfidence >= 0.5f);

    // Dots placed horizontally ahead of the player (no falling curve)
    constexpr int kDotCount = 10;
    constexpr float kDotSpacingX = 36.f;
    res.dots.reserve(kDotCount);

    for (int i = 1; i <= kDotCount; ++i) {
        float dotX = snap.x + kDotSpacingX * static_cast<float>(i);
        float dotY = snap.y;

        std::array<float, 8> f = features;
        f[2] = std::clamp(features[2] + (static_cast<float>(i) / kDotCount) * 0.4f, 0.f, 1.f);

        OrbKind dummyOrb = OrbKind::None;
        bool dummyPulse = false;
        bool dummyRelease = false;
        float dotHeuristic = computeModeHeuristic(snap, nearby, f, dummyOrb, dummyPulse, dummyRelease);
        float dotProb = (1.f - aiWeight) * dotHeuristic + aiWeight * m_ai.predictHoldProbability(f);
        dotProb = std::clamp(
            dotProb - m_ai.deathPenaltyAt(dotX, dotY, 1, snap.gamemodeId) + m_ai.deathPenaltyAt(dotX, dotY, 0, snap.gamemodeId),
            0.f,
            1.f
        );

        PredictionDot dot;
        dot.x = dotX;
        dot.y = dotY;
        dot.probability = dotProb;
        dot.shouldJumpHere = !dummyRelease && (dotProb >= 0.55f);
        res.dots.push_back(dot);
    }

    if (applyAiControl && player && !snap.isDead) {
        if (forceRelease) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            m_forceReleaseTicks = 0;
        } else if (m_forceReleaseTicks > 0) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            --m_forceReleaseTicks;
        } else if (orbPulseRequested && m_lastHoldState) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            m_forceReleaseTicks = 1;
            m_orbPulseCooldown = 14;
        } else if (res.shouldHold != m_lastHoldState) {
            applyJumpInput(player, res.shouldHold);
            m_lastHoldState = res.shouldHold;
            if (orbPulseRequested) {
                m_orbPulseCooldown = 14;
            }
        }
    }

    m_lastFeatures = features;
    m_lastAction = res.shouldHold ? 1 : 0;
    m_lastX = snap.x;
    m_lastY = snap.y;
    m_lastDecision = res;
    return res;
}

} // namespace pathfinder
