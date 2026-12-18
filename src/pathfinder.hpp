#pragma once

#include <Geode/Geode.hpp>
#include <array>
#include <cstdint>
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

enum class OrbKind {
    None = 0,
    Jump,        // Yellow, Pink, Red
    GravityFlip, // Blue, Green
    BlackDrop,   // Black (drop/slam)
    Dash,        // Dash orb (normal / gravity)
    Generic
};

enum class GamemodeId {
    Cube = 0,
    Ship = 1,
    Ball = 2,
    UFO = 3,
    Wave = 4,
    Robot = 5,
    Spider = 6,
    Swing = 7
};

constexpr size_t kFeatureCount = 12;
constexpr size_t kHiddenUnits = 16;
using Features = std::array<float, kFeatureCount>;

struct PlayerSnapshot {
    float x = 0.f;
    float y = 0.f;
    float velX = 0.f;
    float velY = 0.f;
    bool isHolding = false;
    bool isGrounded = false;
    bool isUpsideDown = false;
    bool isDead = false;
    int gamemodeId = 0;
};

struct NearbyObjectInfo {
    float x = 0.f;
    float y = 0.f;
    float relX = 0.f;
    float relY = 0.f;
    float width = 0.f;
    float height = 0.f;
    HitboxCategory category = HitboxCategory::Other;
    OrbKind orbKind = OrbKind::None;
};

struct PredictionDot {
    float x = 0.f;
    float y = 0.f;
    bool shouldJumpHere = false;
    float probability = 0.5f;
};

struct DecisionResult {
    bool shouldHold = false;
    float holdConfidence = 0.5f;
    int nearestHazards = 0;
    int nearestSolids = 0;
    int nearestInteractables = 0;
    int nearestOther = 0;
    bool badHitboxDetected = false;
    bool spotQuarantined = false;
    OrbKind activeOrbKind = OrbKind::None;
    std::vector<PredictionDot> dots;
    std::vector<NearbyObjectInfo> hitboxes;
};

struct ExperienceSample {
    Features features{};
    int action = 0; // 0 = release, 1 = hold
    float reward = 0.f;
    float x = 0.f;
    float y = 0.f;
    int gamemodeId = 0;
    bool fromPlayer = false;
};

struct DeathSpotMemory {
    float x = 0.f;
    float y = 0.f;
    int deaths = 0;
    int lastAction = 0;
    int gamemodeId = 0;
    bool quarantined = false;
};

class OnDeviceAI {
public:
    OnDeviceAI();

    void loadFromDisk();
    void saveToDisk() const;
    bool exportToFile() const;
    bool importFromFile();

    Features extractFeatures(
        PlayerSnapshot const& player,
        std::vector<NearbyObjectInfo> const& nearby
    ) const;

    float predictHoldProbability(Features const& features) const;

    void recordStep(
        Features const& features,
        int action,
        bool fromPlayer,
        float stepReward,
        float x,
        float y,
        int gamemodeId = 0
    );

    void recordDeathSpot(float x, float y, int actionAtDeath, int gamemodeId);
    bool isSpotQuarantined(float x, float y, int gamemodeId) const;
    float deathPenaltyAt(float x, float y, int candidateAction, int gamemodeId) const;
    void clearDeathSpots();

    void applyOutcomeReward(float terminalReward, size_t recentSteps = 75, bool allowTrain = true);
    void discardRecentSteps(size_t recentSteps = 90);
    void trainBatch(size_t epochs = 4, float learningRate = 0.01f);
    void resetModel();

    size_t sampleCount() const { return m_buffer.size(); }
    size_t totalUpdates() const { return m_updates; }
    size_t episodeCount() const { return m_episodes; }
    std::filesystem::path modelFilePath() const;
    std::filesystem::path exportFilePath() const;

private:
    void initNetwork();
    uint32_t nextRandom();
    float randomUnit();

    static constexpr size_t kParamCount =
        (kFeatureCount * kHiddenUnits) + kHiddenUnits + kHiddenUnits + 1;

    std::array<float, kParamCount> m_params{};
    uint64_t m_rng = 0x9E3779B97F4A7C15ull;
    bool m_usePrior = true;
    size_t m_updates = 0;
    size_t m_episodes = 0;
    std::vector<ExperienceSample> m_buffer;
    std::vector<DeathSpotMemory> m_deathSpots;
    static constexpr size_t kMaxBuffer = 8192;
    static constexpr size_t kMaxDeathSpots = 128;
};

class Engine {
public:
    static Engine& get();

    HitboxCategory classifyObject(GameObject* obj, cocos2d::CCPoint spawnPos, OrbKind& outOrb) const;
    PlayerSnapshot capturePlayer(PlayerObject* player) const;
    std::vector<NearbyObjectInfo> scanNearbyObjects(
        PlayLayer* playLayer,
        PlayerSnapshot const& player,
        cocos2d::CCPoint spawnPos,
        float lookAheadX = 440.f,
        float rangeY = 280.f
    ) const;

    DecisionResult evaluateStep(
        PlayLayer* playLayer,
        PlayerObject* player,
        bool applyAiControl
    );

    DecisionResult const& lastDecision() const { return m_lastDecision; }
    bool isAiControlling() const;
    bool isApplyingAiInput() const { return m_applyingAiInput; }

    void onLevelLoaded(std::string const& levelName);
    void onFrameTick(PlayLayer* playLayer, PlayerObject* player);
    void onPlayerInputChanged(PlayLayer* playLayer, PlayerObject* player, bool holding);
    void onPlayerDeath(PlayLayer* playLayer, PlayerObject* player);
    void onAttemptReset(PlayLayer* playLayer, PlayerObject* player, bool died);
    void onLevelComplete(PlayLayer* playLayer, PlayerObject* player);

    OnDeviceAI& ai() { return m_ai; }

private:
    void applyJumpInput(PlayerObject* player, bool hold);
    void updateTriggerHitboxes(PlayerSnapshot const& snap, std::vector<NearbyObjectInfo> const& nearby);
    float computeModeHeuristic(
        PlayerSnapshot const& snap,
        std::vector<NearbyObjectInfo> const& nearby,
        Features const& features,
        OrbKind& outOrbKind,
        bool& outOrbPulseRequested,
        bool& outForceRelease,
        bool& outCeilingVeto
    ) const;

    OnDeviceAI m_ai;
    DecisionResult m_lastDecision;
    cocos2d::CCPoint m_spawnPos{0.f, 0.f};
    std::string m_currentLevel;
    float m_attemptStartX = 0.f;
    float m_bestAttemptX = 0.f;
    uintptr_t m_lastOrbKey = 0;
    bool m_hasSpawnPos = false;
    bool m_badHitboxInAttempt = false;
    bool m_deathLearnedThisAttempt = false;
    bool m_applyingAiInput = false;
    bool m_initialized = false;
    bool m_lastHoldState = false;
    int m_orbPulseCooldown = 0;
    int m_forceReleaseTicks = 0;
    Features m_lastFeatures{};
    int m_lastAction = 0;
    float m_lastX = 0.f;
    float m_lastY = 0.f;

    std::vector<std::pair<Features, int>> m_activeTriggerSamples;
};

} // namespace pathfinder
