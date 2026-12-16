#pragma once

#include <Geode/Geode.hpp>
#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace pathfinder {

inline constexpr size_t kFeatureCount = 13;
inline constexpr size_t kHiddenUnits = 16;
inline constexpr size_t kParamCount = kHiddenUnits * kFeatureCount + kHiddenUnits + kHiddenUnits + 1;

using Features = std::array<float, kFeatureCount>;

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

// One remembered decision. `target` is a *soft* label in [0, 1] (probability that
// holding was the right call) that is filled in once the attempt's outcome is known.
struct ExperienceSample {
    Features features{};
    int action = 0; // 0 = release, 1 = hold
    float target = 0.f;
    float weight = 1.f;
    float x = 0.f;
    float y = 0.f;
    uint64_t tick = 0;
};

struct DeathSpotMemory {
    float x = 0.f;
    float y = 0.f;
    int deaths = 0;
    int lastAction = 0;
};

struct AiDecision {
    bool hold = false;
    float confidence = 0.5f;
    bool exploring = false;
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

    // Raw network output only (probability that holding is correct, prior excluded).
    float predictHoldProbability(Features const& features) const;
    // Physics-based prior ("jump when a spike is ~27-94u ahead" for cube-like modes).
    float heuristicHold(Features const& features) const;
    // Prior logit + learned correction + death-spot memory, without exploration.
    // Safe for previews (no side effects).
    float confidenceAt(Features const& features, float x, float y) const;
    // What to actually do this frame. May start a short, committed exploration burst
    // near spots where the AI keeps dying.
    AiDecision decide(Features const& features, float x, float y, bool allowExploration);

    void recordStep(
        Features const& features,
        int action,
        bool fromPlayer,
        float stepReward,
        float x,
        float y
    );

    void recordDeathSpot(float x, float y, int actionAtDeath);
    float deathPenaltyAt(float x, float y, int candidateAction) const;
    void clearDeathSpots();

    // Call when a new attempt starts (clears exploration/pending state).
    void beginAttempt();
    // Settles the finished attempt: assigns soft labels with time-decayed blame,
    // moves samples into replay memory and runs a small, bounded training burst.
    void applyOutcomeReward(float terminalReward, size_t recentSteps = 75);
    void discardRecentSteps(size_t recentSteps = 90);
    void trainReplay(size_t steps = 40, size_t batchSize = 32);
    void resetModel(bool usePrior = true);
    void setSeed(uint64_t seed) { m_rng = seed ? seed : 0x9E3779B97F4A7C15ull; }
    void setUsePrior(bool usePrior) { m_usePrior = usePrior; }

    size_t sampleCount() const { return m_pending.size() + m_critical.size() + m_routine.size(); }
    size_t totalUpdates() const { return m_updates; }
    size_t episodeCount() const { return m_episodes; }
    std::filesystem::path modelFilePath() const;
    std::filesystem::path exportFilePath() const;

private:
    void addDeathSpot(float x, float y, int action);
    uint32_t nextRandom();
    float randomUnit();

    void initNetwork();
    float priorLogit(Features const& f) const;
    float forward(Features const& f, std::array<float, kHiddenUnits>& hidden) const;
    void adamStep(std::vector<ExperienceSample const*> const& batch, float learningRate);
    float classBalance(int action) const;
    ExperienceSample const* drawSample();
    void settleSample(ExperienceSample const& s, bool critical);

    std::array<float, kParamCount> m_params{};
    std::array<float, kParamCount> m_adamM{};
    std::array<float, kParamCount> m_adamV{};
    uint64_t m_adamT = 0;

    uint64_t m_updates = 0;
    uint64_t m_episodes = 0;
    uint64_t m_tick = 0;
    uint64_t m_rng = 0x9E3779B97F4A7C15ull;
    bool m_usePrior = true;

    // Replay memory. `pending` = current attempt (outcome unknown yet),
    // `critical` = samples from the moments right before a death (replayed more often),
    // `routine` = everything else that was settled.
    std::deque<ExperienceSample> m_pending;
    std::deque<ExperienceSample> m_critical;
    std::deque<ExperienceSample> m_routine;
    std::vector<ExperienceSample> m_fresh;
    std::vector<DeathSpotMemory> m_deathSpots;

    int m_prevAction = 0;
    int m_lastSpotDeaths = 1;
    uint32_t m_idleCounter = 0;
    float m_holdFrac = 0.5f;
    int m_exploreFrames = 0;
    bool m_exploreHold = false;

    static constexpr size_t kMaxPending = 2048;
    static constexpr size_t kMaxCritical = 2048;
    static constexpr size_t kMaxRoutine = 6144;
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

    OnDeviceAI m_ai;
    DecisionResult m_lastDecision;
    cocos2d::CCPoint m_spawnPos{0.f, 0.f};
    std::string m_levelKey;
    bool m_hasSpawnPos = false;
    bool m_badHitboxInAttempt = false;
    bool m_deathLearnedThisAttempt = false;
    bool m_applyingAiInput = false;
    bool m_initialized = false;
    bool m_lastHoldState = false;
    Features m_lastFeatures{};
    int m_lastAction = 0;
    float m_lastX = 0.f;
    float m_lastY = 0.f;

    std::vector<std::pair<Features, int>> m_activeTriggerSamples;
};

} // namespace pathfinder
