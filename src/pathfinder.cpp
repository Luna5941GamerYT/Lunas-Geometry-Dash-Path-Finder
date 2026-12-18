#include "pathfinder.hpp"
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

namespace pathfinder {

namespace {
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
            case 36:   // Yellow orb
            case 141:  // Pink orb
            case 1333: // Red orb
                return OrbKind::Jump;

            case 84:   // Blue orb
            case 1332: // Green orb
                return OrbKind::GravityFlip;

            case 1334: // Black orb
                return OrbKind::BlackDrop;

            case 1704: // Dash orb
            case 1751: // Gravity dash orb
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

    if (m_hasSpawnPos && std::hypot(obj->getPositionX() - spawnPos.x, obj->getPositionY() - spawnPos.y) < 42.f) {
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
        float w = std::max(16.f, obj.width);
        float h = std::max(16.f, obj.height);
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
            m_ai.recordStep(f, act, !isAiControlling(), 0.45f, snap.x, snap.y, snap.gamemodeId);
        }
        m_activeTriggerSamples.clear();
    }
}

float Engine::computeModeHeuristic(
    PlayerSnapshot const& snap,
    std::vector<NearbyObjectInfo> const& nearby,
    Features const& features,
    OrbKind& outOrbKind,
    bool& outOrbPulseRequested,
    bool& outForceRelease,
    bool& outCeilingVeto
) const {
    outOrbKind = OrbKind::None;
    outOrbPulseRequested = false;
    outForceRelease = false;
    outCeilingVeto = false;

    float clearanceBias = features[1];
    float hazardProximity = features[2];
    float velYNorm = features[0];
    float gravSign = snap.isUpsideDown ? -1.f : 1.f;
    bool isBall = snap.gamemodeId == static_cast<int>(GamemodeId::Ball);

    // Ceiling-hazard veto: prevent jumping/holding straight into overhead spikes or tutorial traps.
    float minCeilingGap = 9999.f;
    float maxFloorGap = 9999.f;
    bool hazardDirectlyAhead = false;

    for (auto const& obj : nearby) {
        if (obj.category == HitboxCategory::SpawnAntiCheat) continue;

        if (obj.category == HitboxCategory::Hazard &&
            obj.relX >= 0.f && obj.relX <= 58.f && std::abs(obj.relY) <= 26.f) {
            hazardDirectlyAhead = true;
        }

        if (obj.category != HitboxCategory::Hazard && obj.category != HitboxCategory::Solid) continue;
        if (obj.relX < -10.f || obj.relX > 150.f) continue;

        float halfH = std::max(8.f, obj.height * 0.5f);
        float signedY = obj.relY * gravSign;
        if (signedY > 0.f) {
            minCeilingGap = std::min(minCeilingGap, signedY - halfH);
        } else {
            maxFloorGap = std::min(maxFloorGap, -signedY - halfH);
        }
    }

    NearbyObjectInfo const* targetOrb = nullptr;
    float bestDist = 9999.f;
    for (auto const& obj : nearby) {
        if (obj.category != HitboxCategory::Interactable || obj.orbKind == OrbKind::None) continue;
        if (obj.relX >= -14.f && obj.relX <= 64.f && std::abs(obj.relY) <= 64.f) {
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
                if (hazardDirectlyAhead || (minCeilingGap < 44.f && !isBall)) {
                    outCeilingVeto = true;
                    outForceRelease = true;
                    return 0.0f;
                }
                if ((isBall || clearanceBias * gravSign > -0.15f) && m_orbPulseCooldown <= 6) {
                    outOrbPulseRequested = true;
                    return 0.92f;
                }
                return 0.15f;

            case OrbKind::Jump:
            case OrbKind::Generic:
                if (hazardDirectlyAhead || minCeilingGap < 44.f) {
                    outCeilingVeto = true;
                    outForceRelease = true;
                    return 0.0f;
                }
                if (m_orbPulseCooldown <= 6) {
                    outOrbPulseRequested = true;
                    return 0.92f;
                }
                break;

            default:
                break;
        }
    }

    if (hazardDirectlyAhead || minCeilingGap < 42.f) {
        outCeilingVeto = true;
        outForceRelease = true;
        return 0.0f;
    }

    float h = 0.25f;
    switch (static_cast<GamemodeId>(snap.gamemodeId)) {
        case GamemodeId::Cube:
            h = (snap.isGrounded && hazardProximity > 0.24f && minCeilingGap > 52.f) ? 0.88f : 0.15f;
            break;

        case GamemodeId::Ship:
        case GamemodeId::Swing: {
            float gapDiff = (minCeilingGap - maxFloorGap) / 110.f;
            float target = std::clamp(gapDiff * 0.95f + clearanceBias * 0.3f - velYNorm * 0.35f, -1.f, 1.f);
            h = std::clamp(0.5f + target * 0.45f, 0.05f, 0.95f);
            break;
        }

        case GamemodeId::Wave: {
            float gapDiff = (minCeilingGap - maxFloorGap) / 95.f;
            float target = std::clamp(gapDiff * 1.15f - velYNorm * 0.42f, -1.f, 1.f);
            if (std::abs(gapDiff) < 0.12f) {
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
            h = (clearanceBias * gravSign > 0.2f && velYNorm * gravSign < 0.35f && minCeilingGap > 48.f)
                ? 0.85f
                : 0.15f;
            break;

        case GamemodeId::Robot:
            if (snap.isGrounded && hazardProximity > 0.24f && minCeilingGap > 52.f) {
                h = 0.88f;
            } else if (!snap.isGrounded && hazardProximity > 0.45f && velYNorm * gravSign > 0.f && minCeilingGap > 52.f) {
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
        m_attemptStartX = m_spawnPos.x;
        m_bestAttemptX = m_spawnPos.x;
        m_hasSpawnPos = true;
    }

    if (m_orbPulseCooldown > 0) --m_orbPulseCooldown;

    auto snap = capturePlayer(player);
    if (snap.x > m_bestAttemptX) {
        m_bestAttemptX = snap.x;
    }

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
                        m_badHitboxInAttempt = true;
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
    bool ceilingVeto = false;
    float heuristicHold = computeModeHeuristic(
        snap, nearby, features, activeOrb, orbPulseRequested, forceRelease, ceilingVeto
    );
    res.activeOrbKind = activeOrb;
    res.spotQuarantined = m_ai.isSpotQuarantined(snap.x, snap.y, snap.gamemodeId);

    // Keep AI blending at 0 while stabilizing heuristic steering; never add releasePenalty onto hold.
    float aiWeight = 0.f;
    float blended = (1.f - aiWeight) * heuristicHold + aiWeight * prob;

    float holdPenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 1, snap.gamemodeId);
    float releasePenalty = m_ai.deathPenaltyAt(snap.x, snap.y, 0, snap.gamemodeId);
    if (holdPenalty > 0.f) {
        blended = std::min(blended, std::max(0.f, 0.45f - holdPenalty));
    } else if (releasePenalty > 0.f && !forceRelease && !ceilingVeto) {
        blended = std::clamp(blended + std::min(0.08f, releasePenalty), 0.f, 1.f);
    }

    res.holdConfidence = forceRelease ? 0.f : blended;
    res.shouldHold = forceRelease ? false : (res.holdConfidence >= 0.5f);

    constexpr int kDotCount = 10;
    constexpr float kDotSpacingX = 36.f;
    res.dots.reserve(kDotCount);

    for (int i = 1; i <= kDotCount; ++i) {
        float dotX = snap.x + kDotSpacingX * static_cast<float>(i);
        float dotY = snap.y;

        Features f = features;
        f[2] = std::clamp(features[2] + (static_cast<float>(i) / kDotCount) * 0.4f, 0.f, 1.f);

        OrbKind dummyOrb = OrbKind::None;
        bool dummyPulse = false;
        bool dummyRelease = false;
        bool dummyVeto = false;
        float dotHeuristic = computeModeHeuristic(
            snap, nearby, f, dummyOrb, dummyPulse, dummyRelease, dummyVeto
        );
        float dotProb = (1.f - aiWeight) * dotHeuristic + aiWeight * m_ai.predictHoldProbability(f);
        if (m_ai.deathPenaltyAt(dotX, dotY, 1, snap.gamemodeId) > 0.f) {
            dotProb = std::min(dotProb, 0.4f);
        }

        PredictionDot dot;
        dot.x = dotX;
        dot.y = dotY;
        dot.probability = dotProb;
        dot.shouldJumpHere = !dummyRelease && !dummyVeto && (dotProb >= 0.55f);
        res.dots.push_back(dot);
    }

    if (applyAiControl && player && !snap.isDead) {
        bool isBall = snap.gamemodeId == static_cast<int>(GamemodeId::Ball);
        int cooldownAfterPulse = isBall ? 8 : 14;

        if (forceRelease) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            m_forceReleaseTicks = ceilingVeto ? 3 : 0;
        } else if (m_forceReleaseTicks > 0) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            --m_forceReleaseTicks;
        } else if (orbPulseRequested && m_lastHoldState) {
            applyJumpInput(player, false);
            m_lastHoldState = false;
            m_forceReleaseTicks = 1;
            m_orbPulseCooldown = cooldownAfterPulse;
        } else if (res.shouldHold != m_lastHoldState) {
            applyJumpInput(player, res.shouldHold);
            m_lastHoldState = res.shouldHold;
            if (orbPulseRequested) {
                m_orbPulseCooldown = cooldownAfterPulse;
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

void Engine::onLevelLoaded(std::string const& levelName) {
    m_currentLevel = levelName;
    m_spawnPos = CCPointZero;
    m_attemptStartX = 0.f;
    m_bestAttemptX = 0.f;
    m_lastOrbKey = 0;
    m_hasSpawnPos = false;
    m_badHitboxInAttempt = false;
    m_deathLearnedThisAttempt = false;
    m_forceReleaseTicks = 0;
    m_orbPulseCooldown = 0;
    m_activeTriggerSamples.clear();
}

void Engine::onFrameTick(PlayLayer* playLayer, PlayerObject* player) {
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    if (!playLayer || !player) return;

    auto pos = player->getPosition();
    if (m_hasSpawnPos && std::hypot(pos.x - m_spawnPos.x, pos.y - m_spawnPos.y) < 12.f) {
        m_deathLearnedThisAttempt = false;
        m_badHitboxInAttempt = false;
        m_attemptStartX = pos.x;
        m_forceReleaseTicks = 0;
        m_orbPulseCooldown = 0;
    }

    bool selfPlay = Mod::get()->getSettingValue<bool>("ai-self-play");
    bool learnFromPlayer = Mod::get()->getSettingValue<bool>("ai-learn-player");

    evaluateStep(playLayer, player, selfPlay);

    int modeId = detectGamemodeId(player);
    if (selfPlay) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, false, 0.03f, m_lastX, m_lastY, modeId);
    } else if (learnFromPlayer) {
        m_ai.recordStep(m_lastFeatures, m_lastAction, true, 0.02f, m_lastX, m_lastY, modeId);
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
    m_ai.recordStep(features, holding ? 1 : 0, true, 0.3f, snap.x, snap.y, snap.gamemodeId);
}

void Engine::onPlayerDeath(PlayLayer*, PlayerObject* player) {
    m_activeTriggerSamples.clear();
    m_forceReleaseTicks = 0;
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
    int modeId = detectGamemodeId(player);

    m_ai.recordDeathSpot(deathX, deathY, m_lastAction, modeId);

    float traveled = deathX - m_attemptStartX;
    bool quarantined = m_ai.isSpotQuarantined(deathX, deathY, modeId);
    if (traveled > 180.f && !quarantined) {
        m_ai.applyOutcomeReward(-1.0f, 45, true);
    } else {
        m_ai.discardRecentSteps(45);
        m_ai.applyOutcomeReward(-0.2f, 20, false);
    }
}

void Engine::onAttemptReset(PlayLayer* playLayer, PlayerObject* player, bool died) {
    m_activeTriggerSamples.clear();
    m_forceReleaseTicks = 0;
    m_orbPulseCooldown = 0;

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
    } else if (!m_deathLearnedThisAttempt && !m_badHitboxInAttempt && (m_lastX - m_attemptStartX) > 220.f) {
        m_ai.applyOutcomeReward(1.0f, 65, true);
    }

    m_deathLearnedThisAttempt = false;
    m_badHitboxInAttempt = false;
    m_attemptStartX = player ? player->getPositionX() : 0.f;
}

void Engine::onLevelComplete(PlayLayer*, PlayerObject*) {
    m_activeTriggerSamples.clear();
    m_spawnPos = CCPointZero;
    m_attemptStartX = 0.f;
    m_bestAttemptX = 0.f;
    m_hasSpawnPos = false;
    m_deathLearnedThisAttempt = false;
    m_badHitboxInAttempt = false;
    m_forceReleaseTicks = 0;
    m_orbPulseCooldown = 0;
    if (!Mod::get()->getSettingValue<bool>("enabled")) return;
    m_ai.applyOutcomeReward(1.5f, 90, true);
}

} // namespace pathfinder
