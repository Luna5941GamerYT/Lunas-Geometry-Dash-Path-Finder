#include "pathfinder.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>

using namespace geode::prelude;

namespace pathfinder {

namespace {
    constexpr uint32_t kModelMagic = 0x50464149; // "PFAI"
    constexpr uint32_t kModelVersion = 2;
    constexpr float kRange = 440.f;        // must match Engine::scanNearbyObjects look-ahead
    constexpr float kNearRange = 150.f;    // resolution window for jump timing (feature 8)
    constexpr float kClusterRange = 120.f; // spikes closer together than this count as one cluster
    constexpr float kHoldThreshold = 0.52f;

    // Physics prior for cube-like modes. With GD's cube constants (jump 11.18 u/frame,
    // gravity 0.958 u/frame^2, 311.58 u/s) a jump launched when the nearest hazard is
    // roughly 27..94u ahead lands past it. It is only a *hint*: the network learns a
    // correction on top of it (residual learning) from real outcomes.
    constexpr float kPriorLaunchMin = 27.f;
    constexpr float kPriorLaunchMax = 94.f;
    constexpr float kPriorMargin = 4.f;

    constexpr float kLearningRate = 0.01f;
    constexpr float kPriorFadeAttempts = 60.f;

    float sigmoid(float x) {
        x = std::clamp(x, -12.f, 12.f);
        return 1.f / (1.f + std::exp(-x));
    }
}

OnDeviceAI::OnDeviceAI() {
    initNetwork();
}

uint32_t OnDeviceAI::nextRandom() {
    // xorshift64*: tiny, deterministic and good enough for sampling/exploration
    m_rng ^= m_rng >> 12;
    m_rng ^= m_rng << 25;
    m_rng ^= m_rng >> 27;
    return static_cast<uint32_t>((m_rng * 0x2545F4914F6CDD1Dull) >> 32);
}

float OnDeviceAI::randomUnit() {
    return static_cast<float>(nextRandom() >> 8) * (1.f / 16777216.f);
}

// ---------------------------------------------------------------------------
// Features
// ---------------------------------------------------------------------------

Features OnDeviceAI::extractFeatures(
    PlayerSnapshot const& player,
    std::vector<NearbyObjectInfo> const& nearby
) const {
    float minHazardDist = kRange;
    float hazardRelX = kRange;
    float hazardRelY = 0.f;
    NearbyObjectInfo const* nearestHazard = nullptr;
    float minSolidDist = kRange;
    float solidRelY = 0.f;
    float minInteractableDist = kRange;

    for (auto const& obj : nearby) {
        if (obj.category == HitboxCategory::SpawnAntiCheat) continue;
        if (obj.relX < -15.f) continue;

        float dist = std::hypot(obj.relX, obj.relY);
        if (obj.category == HitboxCategory::Hazard && dist < minHazardDist) {
            minHazardDist = dist;
            hazardRelX = obj.relX;
            hazardRelY = obj.relY;
            nearestHazard = &obj;
        } else if (obj.category == HitboxCategory::Solid && dist < minSolidDist) {
            minSolidDist = dist;
            solidRelY = obj.relY;
        } else if (obj.category == HitboxCategory::Interactable && dist < minInteractableDist) {
            minInteractableDist = dist;
        }
    }

    // How wide is the hazard cluster in front of us (double/triple spikes need a later,
    // shorter jump than a single spike)?
    float clusterSpan = 0.f;
    if (nearestHazard) {
        float farthest = nearestHazard->relX;
        for (auto const& obj : nearby) {
            if (obj.category != HitboxCategory::Hazard) continue;
            if (obj.relX < nearestHazard->relX || obj.relX > nearestHazard->relX + kClusterRange) continue;
            if (std::abs(obj.relY - hazardRelY) > 30.f) continue;
            farthest = std::max(farthest, obj.relX);
        }
        clusterSpan = farthest - nearestHazard->relX;
    }

    // Distance to the hazard along the direction of travel, and how many seconds away it is.
    // The time-based feature stays meaningful when the level speed changes.
    float ahead = nearestHazard ? std::max(hazardRelX, 0.f) : kRange;
    float secondsToHazard = ahead / std::max(player.velX, 1.f);

    int mode = player.gamemodeId;
    bool isJumpStyle = (mode == 0 || mode == 2 || mode == 5 || mode == 6); // cube, ball, robot, spider
    bool isHoldStyle = (mode == 1 || mode == 4);                           // ship, wave

    return {
        std::clamp(player.velY / 18.f, -1.5f, 1.5f),
        std::clamp(hazardRelY / 150.f, -1.5f, 1.5f),
        1.f - std::clamp(minHazardDist / kRange, 0.f, 1.f),
        1.f - std::clamp(minSolidDist / kRange, 0.f, 1.f),
        1.f - std::clamp(minInteractableDist / kRange, 0.f, 1.f),
        player.isGrounded ? 1.f : 0.f,
        player.isUpsideDown ? 1.f : 0.f,
        // Game mode as binary flags. (An ordinal id/7 makes "is a tap-to-jump mode" a
        // non-monotonic function of one number, which a small network can't carve out.)
        isJumpStyle ? 1.f : 0.f,
        // Same idea as feature 2 but zoomed into the last 150u, where jump timing is decided.
        // Over the full 440u range a 60u launch window is a sliver the model can barely resolve.
        nearestHazard ? 1.f - std::clamp(ahead / kNearRange, 0.f, 1.f) : 0.f,
        nearestHazard ? std::clamp(1.f - secondsToHazard / 0.8f, 0.f, 1.f) : 0.f,
        std::clamp(solidRelY / 150.f, -1.5f, 1.5f),
        std::clamp(clusterSpan / kClusterRange, 0.f, 1.f),
        isHoldStyle ? 1.f : 0.f
    };
}

// ---------------------------------------------------------------------------
// Network: 12 -> 12 (tanh) -> 1 (sigmoid)
// ---------------------------------------------------------------------------

void OnDeviceAI::initNetwork() {
    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;
    float s1 = std::sqrt(6.f / static_cast<float>(F + H));

    m_params.fill(0.f);
    for (size_t i = 0; i < H * F; ++i) {
        m_params[i] = (randomUnit() * 2.f - 1.f) * s1;
    }
    // With the prior on, the output layer starts at zero: the network adds no correction yet,
    // so the very first attempt plays exactly like the prior and learning only has to supply
    // *corrections*. Without the prior (cold start) it needs small random outputs to learn.
    if (!m_usePrior) {
        float* w2 = m_params.data() + H * F + H;
        for (size_t h = 0; h < H; ++h) {
            w2[h] = (randomUnit() * 2.f - 1.f) * 0.3f;
        }
    }
    m_adamM.fill(0.f);
    m_adamV.fill(0.f);
    m_adamT = 0;
}

float OnDeviceAI::forward(Features const& f, std::array<float, kHiddenUnits>& hidden) const {
    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;
    float const* w1 = m_params.data();
    float const* b1 = w1 + H * F;
    float const* w2 = b1 + H;
    float z = w2[H]; // b2

    for (size_t h = 0; h < H; ++h) {
        float a = b1[h];
        for (size_t i = 0; i < F; ++i) {
            a += w1[h * F + i] * f[i];
        }
        hidden[h] = std::tanh(a);
        z += w2[h] * hidden[h];
    }
    return z;
}

float OnDeviceAI::predictHoldProbability(Features const& features) const {
    std::array<float, kHiddenUnits> hidden;
    return sigmoid(forward(features, hidden));
}

float OnDeviceAI::classBalance(int action) const {
    // Holding is usually the rarer action; without this the model drifts to "never jump".
    float frac = std::clamp(m_holdFrac, 0.05f, 0.95f);
    return std::clamp(0.5f / (action ? frac : 1.f - frac), 0.7f, 3.f);
}

// One Adam step on a weighted mini-batch with soft targets (weighted cross-entropy).
void OnDeviceAI::adamStep(std::vector<ExperienceSample const*> const& batch, float learningRate) {
    if (batch.empty()) return;
    constexpr size_t F = kFeatureCount;
    constexpr size_t H = kHiddenUnits;

    std::array<float, kParamCount> grad{};
    float* gW1 = grad.data();
    float* gb1 = gW1 + H * F;
    float* gW2 = gb1 + H;
    float* gb2 = gW2 + H;
    float const* w2 = m_params.data() + H * F + H;

    std::array<float, H> hidden;
    for (auto const* s : batch) {
        float prior = m_usePrior ? priorLogit(s->features) : 0.f;
        float p = sigmoid(forward(s->features, hidden) + prior);
        float g = std::clamp(s->weight * classBalance(s->action) * (p - s->target), -4.f, 4.f);

        *gb2 += g;
        for (size_t h = 0; h < H; ++h) {
            gW2[h] += g * hidden[h];
            float dpre = g * w2[h] * (1.f - hidden[h] * hidden[h]);
            gb1[h] += dpre;
            for (size_t i = 0; i < F; ++i) {
                gW1[h * F + i] += dpre * s->features[i];
            }
        }
    }

    float inv = 1.f / static_cast<float>(batch.size());
    float norm = 0.f;
    for (auto& g : grad) {
        g *= inv;
        norm += g * g;
    }
    norm = std::sqrt(norm);
    float clip = norm > 5.f ? 5.f / norm : 1.f;

    constexpr float beta1 = 0.9f;
    constexpr float beta2 = 0.999f;
    constexpr float eps = 1e-8f;
    ++m_adamT;
    float t = static_cast<float>(m_adamT);
    float lrT = learningRate * std::sqrt(1.f - std::pow(beta2, t)) / (1.f - std::pow(beta1, t));

    for (size_t i = 0; i < kParamCount; ++i) {
        float g = grad[i] * clip;
        m_adamM[i] = beta1 * m_adamM[i] + (1.f - beta1) * g;
        m_adamV[i] = beta2 * m_adamV[i] + (1.f - beta2) * g * g;
        m_params[i] -= lrT * m_adamM[i] / (std::sqrt(m_adamV[i]) + eps);
    }
    m_updates += batch.size();
}

// ---------------------------------------------------------------------------
// Prior + decisions
// ---------------------------------------------------------------------------

float OnDeviceAI::heuristicHold(Features const& f) const {
    bool grounded = f[5] > 0.5f;
    bool jumpMode = f[7] > 0.5f;

    if (jumpMode) {
        if (!grounded) return 0.15f; // releasing mid-air avoids accidental buffered re-jumps
        if (f[8] > 0.f) {
            float relX = (1.f - f[8]) * kNearRange;
            float span = f[11] * kClusterRange;
            float lo = kPriorLaunchMin + kPriorMargin;
            float hi = kPriorLaunchMax - span - kPriorMargin;
            if (relX >= lo && relX <= hi) return 0.9f;
        }
        return 0.1f;
    }

    if (grounded && f[2] > 0.25f) return 0.85f;
    if (f[12] > 0.5f) return f[1] > 0.f ? 0.78f : 0.22f; // ship, wave
    if (f[4] > 0.45f && !grounded) return 0.72f;
    return 0.2f;
}

float OnDeviceAI::priorLogit(Features const& f) const {
    // The prior is a head start, never a cage: its strength fades to zero over the first
    // kPriorFadeAttempts attempts. The network is always trained against the *current*
    // strength, so it takes over smoothly, and a prior that is wrong for some game/level
    // (hitbox sizes, speeds...) cannot trap the AI.
    float strength = 1.f - static_cast<float>(m_episodes) / kPriorFadeAttempts;
    if (strength <= 0.f) return 0.f;
    float h = std::clamp(heuristicHold(f), 0.02f, 0.98f);
    return strength * std::log(h / (1.f - h));
}

float OnDeviceAI::confidenceAt(Features const& features, float x, float y) const {
    std::array<float, kHiddenUnits> hidden;
    float z = forward(features, hidden) + (m_usePrior ? priorLogit(features) : 0.f);
    float p = sigmoid(z) - deathPenaltyAt(x, y, 1) + deathPenaltyAt(x, y, 0);
    return std::clamp(p, 0.f, 1.f);
}

AiDecision OnDeviceAI::decide(Features const& features, float x, float y, bool allowExploration) {
    AiDecision d;
    d.confidence = confidenceAt(features, x, y);
    d.hold = d.confidence >= kHoldThreshold;
    if (!allowExploration) return d;

    // A running exploration burst keeps its (flipped) action for a few frames. Random
    // single-frame flips are meaningless in GD; timing differences are what matter.
    if (m_exploreFrames > 0) {
        --m_exploreFrames;
        d.hold = m_exploreHold;
        d.exploring = true;
        return d;
    }

    // Near a spot where we keep dying, occasionally try the opposite input.
    DeathSpotMemory const* worst = nullptr;
    for (auto const& spot : m_deathSpots) {
        if (spot.deaths < 2) continue;
        if (std::hypot(spot.x - x, spot.y - y) > 65.f) continue;
        if (!worst || spot.deaths > worst->deaths) worst = &spot;
    }
    if (worst) {
        float p = std::min(0.10f, 0.025f * static_cast<float>(worst->deaths - 1));
        if (randomUnit() < p) {
            m_exploreHold = !d.hold;
            m_exploreFrames = 3 + static_cast<int>(nextRandom() % 10);
                d.hold = m_exploreHold;
            d.exploring = true;
        }
    }
    return d;
}

// ---------------------------------------------------------------------------
// Experience + outcome learning
// ---------------------------------------------------------------------------

void OnDeviceAI::settleSample(ExperienceSample const& s, bool critical) {
    auto& dq = critical ? m_critical : m_routine;
    size_t cap = critical ? kMaxCritical : kMaxRoutine;
    if (dq.size() >= cap) dq.pop_front();
    dq.push_back(s);
}

void OnDeviceAI::recordStep(
    Features const& features,
    int action,
    bool fromPlayer,
    float stepReward,
    float x,
    float y
) {
    int act = action ? 1 : 0;

    // Larger rewards mark one-off events (a real input change, passing through a portal/pad).
    // Everything else is a per-frame sample.
    bool isEvent = stepReward >= 0.25f;
    bool keep = isEvent;
    if (!isEvent) {
        ++m_tick;
        bool edge = act != m_prevAction;
        m_prevAction = act;
        // Frames with nothing around are nearly identical; keep input changes, frames near a
        // hazard/interactable and a thin 1-in-6 slice of the rest. This keeps the replay
        // memory about the *decisions* instead of empty road.
        bool nearThreat = features[2] > 0.12f || features[4] > 0.2f;
        keep = edge || nearThreat || (++m_idleCounter % 6 == 0);
    }
    if (!keep) return;

    ExperienceSample sample;
    sample.features = features;
    sample.action = act;
    sample.target = static_cast<float>(act);
    sample.weight = 1.f + 2.f * (fromPlayer ? stepReward + 0.15f : stepReward);
    sample.x = x;
    sample.y = y;
    sample.tick = m_tick;

    m_holdFrac += 0.002f * (static_cast<float>(act) - m_holdFrac);

    if (m_pending.size() >= kMaxPending) {
        // An old sample that survived this long without an outcome is implicitly fine.
        settleSample(m_pending.front(), false);
        m_pending.pop_front();
    }
    m_pending.push_back(sample);
}

void OnDeviceAI::addDeathSpot(float x, float y, int action) {
    for (auto& spot : m_deathSpots) {
        if (std::hypot(spot.x - x, spot.y - y) < 55.f && spot.lastAction == action) {
            ++spot.deaths;
            spot.x = (spot.x + x) * 0.5f;
            spot.y = (spot.y + y) * 0.5f;
            m_lastSpotDeaths = spot.deaths;
            return;
        }
    }

    if (m_deathSpots.size() >= kMaxDeathSpots) {
        m_deathSpots.erase(m_deathSpots.begin());
    }
    m_deathSpots.push_back(DeathSpotMemory{x, y, 1, action});
    m_lastSpotDeaths = 1;
}

void OnDeviceAI::recordDeathSpot(float x, float y, int actionAtDeath) {
    addDeathSpot(x, y, actionAtDeath);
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

void OnDeviceAI::beginAttempt() {
    if (!m_pending.empty()) {
        // Attempt ended without a verdict (manual restart, etc.): neutral, no blame.
        for (auto& s : m_pending) {
            s.target = static_cast<float>(s.action);
            settleSample(s, false);
        }
        m_pending.clear();
    }
    m_exploreFrames = 0;
    m_exploreHold = false;
    m_prevAction = 0;
    m_idleCounter = 0;
}

void OnDeviceAI::discardRecentSteps(size_t recentSteps) {
    size_t count = std::min(recentSteps, m_pending.size());
    m_pending.erase(m_pending.end() - static_cast<std::ptrdiff_t>(count), m_pending.end());
}

void OnDeviceAI::applyOutcomeReward(float terminalReward, size_t recentSteps) {
    if (m_pending.empty()) {
        beginAttempt();
        return;
    }

    bool failure = terminalReward < 0.f;
    float window = static_cast<float>(std::max<size_t>(recentSteps, 1));
    float tau = window * 0.35f;

    // Dying at the same place again and again is stronger evidence than a first death.
    float repeat = failure ? 1.f + 0.25f * static_cast<float>(std::min(m_lastSpotDeaths - 1, 6)) : 1.f;

    m_fresh.clear();
    for (auto& s : m_pending) {
        float age = static_cast<float>(m_tick >= s.tick ? m_tick - s.tick : 0);
        float a = static_cast<float>(s.action);
        float recency = age <= window ? std::exp(-age / tau) : 0.f;
        bool critical = false;

        if (failure) {
            // Soft, time-decayed blame: the input right before the crash is the prime suspect,
            // inputs a second earlier barely are. (Old code flipped the label of all of the last
            // 80 frames, which taught "always jump" because most of those frames were idle.)
            float shift = 0.9f * recency;
            s.target = a + (1.f - 2.f * a) * shift;
            s.weight *= 1.f + 2.f * recency * repeat;
            critical = recency > 0.15f;
        } else {
            s.target = a; // survived: keep doing what we did, weighted by recency
            s.weight *= 1.f + 0.5f * std::min(terminalReward, 2.f) * std::max(recency, 0.f) * (failure ? 0.f : 1.f);
            // Doing X at a place where X used to kill us and surviving anyway is the most
            // valuable evidence there is: weight it up so the network learns the correction.
            for (auto const& spot : m_deathSpots) {
                if (spot.lastAction == s.action && std::hypot(spot.x - s.x, spot.y - s.y) < 65.f) {
                    s.weight *= 1.f + static_cast<float>(std::min(spot.deaths, 4));
                    break;
                }
            }
        }

        settleSample(s, critical);
        if (critical) m_fresh.push_back(s);
    }
    if (m_fresh.size() > 256) {
        m_fresh.erase(m_fresh.begin(), m_fresh.end() - 256);
    }
    m_pending.clear();
    ++m_episodes;

    trainReplay();
    beginAttempt();
    saveToDisk();
}

ExperienceSample const* OnDeviceAI::drawSample() {
    float r = randomUnit();
    if (!m_fresh.empty() && r < 0.3f) return &m_fresh[nextRandom() % m_fresh.size()];
    if (!m_critical.empty() && r < 0.65f) return &m_critical[nextRandom() % m_critical.size()];
    if (!m_routine.empty()) return &m_routine[nextRandom() % m_routine.size()];
    if (!m_critical.empty()) return &m_critical[nextRandom() % m_critical.size()];
    if (!m_fresh.empty()) return &m_fresh[nextRandom() % m_fresh.size()];
    return nullptr;
}

// Bounded training burst (default 40 x 32 = 1280 sample updates). The old code did
// epochs x whole-buffer (up to 65k updates) on the game thread after every death.
void OnDeviceAI::trainReplay(size_t steps, size_t batchSize) {
    std::vector<ExperienceSample const*> batch;
    batch.reserve(batchSize);
    for (size_t step = 0; step < steps; ++step) {
        batch.clear();
        for (size_t i = 0; i < batchSize; ++i) {
            if (auto const* s = drawSample()) batch.push_back(s);
        }
        if (batch.empty()) return;
        adamStep(batch, kLearningRate);
    }
}

void OnDeviceAI::resetModel(bool usePrior) {
    m_usePrior = usePrior;
    initNetwork();
    m_episodes = 0;
    m_updates = 0;
    m_tick = 0;
    m_holdFrac = 0.5f;
    m_pending.clear();
    m_critical.clear();
    m_routine.clear();
    m_fresh.clear();
    m_deathSpots.clear();
    beginAttempt();
    saveToDisk();
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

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

    uint32_t magic = kModelMagic;
    uint32_t version = kModelVersion;
    uint32_t features = static_cast<uint32_t>(kFeatureCount);
    uint32_t hidden = static_cast<uint32_t>(kHiddenUnits);
    uint64_t updates = m_updates;
    uint64_t episodes = m_episodes;
    out.write(reinterpret_cast<char const*>(&magic), sizeof(magic));
    out.write(reinterpret_cast<char const*>(&version), sizeof(version));
    out.write(reinterpret_cast<char const*>(&features), sizeof(features));
    out.write(reinterpret_cast<char const*>(&hidden), sizeof(hidden));
    out.write(reinterpret_cast<char const*>(m_params.data()), sizeof(float) * m_params.size());
    out.write(reinterpret_cast<char const*>(&updates), sizeof(updates));
    out.write(reinterpret_cast<char const*>(&episodes), sizeof(episodes));
}

void OnDeviceAI::loadFromDisk() {
    auto path = modelFilePath();
    std::ifstream in(path, std::ios::binary);

    bool loaded = false;
    if (in.is_open()) {
        uint32_t magic = 0, version = 0, features = 0, hidden = 0;
        in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
        in.read(reinterpret_cast<char*>(&version), sizeof(version));
        in.read(reinterpret_cast<char*>(&features), sizeof(features));
        in.read(reinterpret_cast<char*>(&hidden), sizeof(hidden));

        // Version 1 files held a different (linear, 8-feature) model and cannot be reused.
        if (in && magic == kModelMagic && version == kModelVersion &&
            features == kFeatureCount && hidden == kHiddenUnits) {
            std::array<float, kParamCount> params{};
            uint64_t updates = 0, episodes = 0;
            in.read(reinterpret_cast<char*>(params.data()), sizeof(float) * params.size());
            in.read(reinterpret_cast<char*>(&updates), sizeof(updates));
            in.read(reinterpret_cast<char*>(&episodes), sizeof(episodes));
            bool finite = std::all_of(params.begin(), params.end(), [](float v) { return std::isfinite(v); });
            if (in && finite) {
                m_params = params;
                m_updates = updates;
                m_episodes = episodes;
                m_adamM.fill(0.f);
                m_adamV.fill(0.f);
                m_adamT = 0;
                loaded = true;
            }
        }
    }

    if (!loaded) {
        initNetwork();
        m_episodes = 0;
    }
}

bool OnDeviceAI::exportToFile() const {
    auto path = exportFilePath();
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    out << std::setprecision(9);
    out << "PFAI_EXPORT_V2\n";
    out << "features " << kFeatureCount << " hidden " << kHiddenUnits << "\n";
    out << "updates " << m_updates << "\n";
    out << "episodes " << m_episodes << "\n";
    out << "params";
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
    if (!std::getline(in, header) || header != "PFAI_EXPORT_V2") return false;

    std::string tag;
    size_t features = 0, hidden = 0;
    uint64_t updates = 0, episodes = 0;
    if (!(in >> tag >> features) || tag != "features" || features != kFeatureCount) return false;
    if (!(in >> tag >> hidden) || tag != "hidden" || hidden != kHiddenUnits) return false;
    if (!(in >> tag >> updates) || tag != "updates") return false;
    if (!(in >> tag >> episodes) || tag != "episodes") return false;
    if (!(in >> tag) || tag != "params") return false;

    std::array<float, kParamCount> params{};
    for (auto& p : params) {
        if (!(in >> p) || !std::isfinite(p)) return false;
    }

    m_params = params;
    m_updates = updates;
    m_episodes = episodes;
    m_adamM.fill(0.f);
    m_adamV.fill(0.f);
    m_adamT = 0;
    saveToDisk();
    return true;
}

} // namespace pathfinder
