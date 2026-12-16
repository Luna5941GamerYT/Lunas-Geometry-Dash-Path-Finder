#pragma once

#include <Geode/Geode.hpp>
#include <array>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace pathfinder {

enum class HitboxCategory {
    Hazard,
    Solid,
    Interactable,
    SpawnAntiCheat,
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

struct PredictionDot {
    float x = 0.f;
    float y = 0.f;
    bool shouldJumpHere = false;
    float probability = 0.5f;
};

struct DecisionResult {
    bool shouldHold = false;
    float holdConfidence = 0.5f; // 0.0 (release) -> 1.0 (hold)
    int nearestHazards = 0;
    int nearestSolids = 0;
    int nearestInteractables = 0;
    int nearestOther = 0;
    bool badHitboxDetected = false;
    std::vector<PredictionDot> dots;
    std::vector<NearbyObjectInfo> hitboxes;
};

struct ExperienceSample {
    std::array<float, 8> features{};
    int action = 0; // 0 = release, 1 = hold
    float reward = 0.f;
    float x = 0.f;
    float y = 0.f;
};

struct DeathSpotMemory {
    float x = 0.f;
    float y = 0.f;
    int deaths = 0;
    int lastAction = 0;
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
        float stepReward,
        float x,
        float y
    );

    void recordDeathSpot(float x, float y, int actionAtDeath);
    float deathPenaltyAt(float x, float y, int candidateAction) const;
    void clearDeathSpots();

    void applyOutcomeReward(float terminalReward, size_t recentSteps = 75);
    void discardRecentSteps(size_t recentSteps = 90);
    void trainBatch(size_t epochs = 8, float learningRate = 0.025f);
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
    std::vector<DeathSpotMemory> m_deathSpots;
    static constexpr size_t kMaxBuffer = 8192;
    static constexpr size_t kMaxDeathSpots = 128;
};

class Engine {
public:
    static Engine& get();

    HitboxCategory classifyObject(GameObject* obj, cocos2d::CCPoint spawnPos) const;
    PlayerSnapshot capturePlayer(PlayerObject* player) const;
    std::vector<NearbyObjectInfo> scanNearbyObjects(
        PlayLayer* playLayer,
        PlayerSnapshot const& player,
        cocos2d::CCPoint spawnPos,
        float lookAheadX = 440.f,
        float rangeY = 260.f
    ) const;

    DecisionResult evaluateStep(
        PlayLayer* playLayer,
        PlayerObject* player,
        bool applyAiControl
    );

    DecisionResult const& lastDecision() const { return m_lastDecision; }
    bool isAiControlling() const;
    bool isApplyingAiInput() const { return m_applyingAiInput; }

    void onFrameTick(PlayLayer* playLayer, PlayerObject* player);
    void onPlayerInputChanged(PlayLayer* playLayer, PlayerObject* player, bool holding);
    void onPlayerDeath(PlayLayer* playLayer, PlayerObject* player);
    void onAttemptReset(PlayLayer* playLayer, PlayerObject* player, bool died);
    void onLevelComplete(PlayLayer* playLayer, PlayerObject* player);

    OnDeviceAI& ai() { return m_ai; }

private:
    void applyJumpInput(PlayerObject* player, bool hold);
    void updateTriggerHitboxes(PlayerSnapshot const& snap, std::vector<NearbyObjectInfo> const& nearby);

    OnDeviceAI m_ai;
    DecisionResult m_lastDecision;
    cocos2d::CCPoint m_spawnPos{0.f, 0.f};
    bool m_hasSpawnPos = false;
    bool m_badHitboxInAttempt = false;
    bool m_deathLearnedThisAttempt = false;
    bool m_applyingAiInput = false;
    bool m_initialized = false;
    bool m_lastHoldState = false;
    std::array<float, 8> m_lastFeatures{};
    int m_lastAction = 0;
    float m_lastX = 0.f;
    float m_lastY = 0.f;

    std::vector<std::pair<std::array<float, 8>, int>> m_activeTriggerSamples;
};

} // namespace pathfinder
