#pragma once

#include <Geode/Geode.hpp>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace pathfinder {

enum class HitboxCategory {
    Hazard,
    Solid,
    Interactable,
    Other
};

struct PlayerSnapshot {
    float x = 0.f;
    float y = 0.f;
    float velX = 0.f;
    float velY = 0.f;
    bool isHolding = false;
    bool isGrounded = false;
    bool isUpsideDown = false;
    bool isDead = false;
    int gamemodeId = 0; // 0 = cube/default fallback
};

struct NearbyObjectInfo {
    float x = 0.f;
    float y = 0.f;
    float relX = 0.f;
    float relY = 0.f;
    float width = 0.f;
    float height = 0.f;
    HitboxCategory category = HitboxCategory::Other;
};

struct JumpMarker {
    float x = 0.f;
    float y = 0.f;
    float confidence = 0.5f;
};

struct DecisionResult {
    bool shouldHold = false;
    float holdConfidence = 0.5f; // 0.0 (release) -> 1.0 (hold)
    int nearestHazards = 0;
    int nearestSolids = 0;
    int nearestInteractables = 0;
    int nearestOther = 0;
    std::vector<cocos2d::CCPoint> pathPoints;
    std::vector<JumpMarker> jumpMarkers;
    std::vector<NearbyObjectInfo> hitboxes;
};

struct ExperienceSample {
    std::array<float, 8> features{};
    int action = 0; // 0 = release, 1 = hold
    float reward = 0.f;
};

class OnDeviceAI {
public:
    void loadFromDisk();
    void saveToDisk() const;
    bool exportToFile() const;
    bool importFromFile();

    std::array<float, 8> extractFeatures(
        PlayerSnapshot const& player,
        std::vector<NearbyObjectInfo> const& nearby
    ) const;

    float predictHoldProbability(std::array<float, 8> const& features) const;

    void recordStep(
        std::array<float, 8> const& features,
        int action,
        bool fromPlayer,
        float stepReward
    );

    void applyOutcomeReward(float terminalReward, size_t recentSteps = 45);
    void trainBatch(size_t epochs = 4, float learningRate = 0.015f);
    void resetModel();

    size_t sampleCount() const { return m_buffer.size(); }
    size_t totalUpdates() const { return m_updates; }
    std::filesystem::path modelFilePath() const;
    std::filesystem::path exportFilePath() const;

private:
    std::array<float, 8> m_weights{};
    float m_bias = 0.f;
    size_t m_updates = 0;
    std::vector<ExperienceSample> m_buffer;
    static constexpr size_t kMaxBuffer = 4096;
};

class Engine {
public:
    static Engine& get();

    HitboxCategory classifyObject(GameObject* obj) const;
    PlayerSnapshot capturePlayer(PlayerObject* player) const;
    std::vector<NearbyObjectInfo> scanNearbyObjects(
        PlayLayer* playLayer,
        PlayerSnapshot const& player,
        float lookAheadX = 420.f,
        float rangeY = 260.f
    ) const;

    DecisionResult evaluateStep(
        PlayLayer* playLayer,
        PlayerObject* player,
        bool useAiPolicy
    );

    DecisionResult const& lastDecision() const { return m_lastDecision; }

    void onFrameTick(PlayLayer* playLayer, PlayerObject* player);
    void onPlayerInputChanged(PlayLayer* playLayer, PlayerObject* player, bool holding);
    void onAttemptReset(PlayLayer* playLayer, PlayerObject* player, bool died);

    OnDeviceAI& ai() { return m_ai; }

private:
    OnDeviceAI m_ai;
    DecisionResult m_lastDecision;
    bool m_initialized = false;
    bool m_lastHoldState = false;
    std::array<float, 8> m_lastFeatures{};
    int m_lastAction = 0;
};

} // namespace pathfinder
