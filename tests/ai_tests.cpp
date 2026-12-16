// Unit tests for the on-device learner. Build/run with tests/run.sh test
#include "pathfinder.hpp"
#include "sim.hpp"

#include <cmath>
#include <cstdio>
#include <fstream>

using namespace pathfinder;

static int g_failures = 0;
#define CHECK(cond, msg)                                                                  \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::printf("  FAIL  %s  (%s:%d)\n", msg, __FILE__, __LINE__);               \
            ++g_failures;                                                                 \
        } else {                                                                          \
            std::printf("  ok    %s\n", msg);                                            \
        }                                                                                 \
    } while (0)

namespace {

Features idleFeatures() { return Features{}; } // nothing around, in the air

Features spikeAheadFeatures() {
    Features f{};
    f[1] = -0.05f; // hazard roughly level with the player
    f[2] = 0.86f;
    f[5] = 1.f;    // grounded
    f[7] = 1.f;    // cube
    f[8] = 0.6f;   // ~60u ahead (feature 8 is scaled over 150u)
    f[9] = 0.75f;
    return f;
}

struct Policy {
    OnDeviceAI ai;
    int lastAction = 0;
    Policy(uint64_t seed, bool prior) {
        ai.setSeed(seed);
        ai.resetModel(prior);
    }
    void begin() {
        ai.beginAttempt();
        lastAction = 0;
    }
    bool act(sim::World const& w) {
        auto snap = w.snapshot();
        auto f = ai.extractFeatures(snap, w.nearby());
        auto d = ai.decide(f, snap.x, snap.y, true);
        lastAction = d.hold ? 1 : 0;
        ai.recordStep(f, lastAction, false, 0.03f, snap.x, snap.y);
        return d.hold;
    }
    void onDeath(float x, float y) {
        ai.recordDeathSpot(x, y, lastAction);
        ai.applyOutcomeReward(-2.f, 80);
    }
    void onWin() { ai.applyOutcomeReward(1.5f, 90); }
};

void testPersistence() {
    std::printf("persistence\n");
    OnDeviceAI a;
    a.setSeed(7);
    a.resetModel(true);
    // a little training so the weights differ from the freshly distilled ones
    for (int i = 0; i < 5; ++i) {
        for (int k = 0; k < 30; ++k) a.recordStep(spikeAheadFeatures(), 0, false, 0.03f, 100.f + k, 13.f);
        a.recordDeathSpot(130.f, 13.f, 0);
        a.applyOutcomeReward(-2.f, 80);
    }
    a.saveToDisk();

    OnDeviceAI b;
    b.loadFromDisk();
    CHECK(std::abs(a.predictHoldProbability(spikeAheadFeatures()) - b.predictHoldProbability(spikeAheadFeatures())) < 1e-6f,
          "binary save/load round-trips the model");
    CHECK(b.episodeCount() == a.episodeCount(), "attempt counter is persisted");

    CHECK(a.exportToFile(), "export succeeds");
    OnDeviceAI c;
    CHECK(c.importFromFile(), "import succeeds");
    CHECK(std::abs(a.predictHoldProbability(idleFeatures()) - c.predictHoldProbability(idleFeatures())) < 1e-6f,
          "text export/import round-trips the model");

    // A v0.1.0 model file (different layout) must be ignored, not misread.
    {
        std::ofstream out(a.modelFilePath(), std::ios::binary | std::ios::trunc);
        uint32_t magic = 0x50464149, version = 1;
        float junk[9] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
        out.write(reinterpret_cast<char const*>(&magic), 4);
        out.write(reinterpret_cast<char const*>(&version), 4);
        out.write(reinterpret_cast<char const*>(junk), sizeof(junk));
    }
    OnDeviceAI d;
    d.loadFromDisk();
    float p = d.predictHoldProbability(spikeAheadFeatures());
    CHECK(std::isfinite(p) && d.episodeCount() == 0, "old v1 model file is ignored (fresh warm-started model)");
}

void testPrior() {
    std::printf("prior\n");
    OnDeviceAI ai;
    ai.setSeed(3);
    ai.resetModel(true);
    float jump = ai.confidenceAt(spikeAheadFeatures(), 0.f, 0.f);
    float idle = ai.confidenceAt(idleFeatures(), 0.f, 0.f);
    std::printf("        confidence(spike in launch window) = %.3f, confidence(idle) = %.3f\n", jump, idle);
    CHECK(jump > 0.8f, "fresh AI jumps when a spike is in the launch window");
    CHECK(idle < 0.3f, "fresh AI stays released on empty road");

    // The prior must be correctable: repeatedly dying while *holding* in the window should push
    // the AI away from holding there.
    for (int attempt = 0; attempt < 30; ++attempt) {
        for (int k = 0; k < 8; ++k) ai.recordStep(spikeAheadFeatures(), 1, false, 0.03f, 500.f + k, 13.f);
        ai.recordDeathSpot(508.f, 13.f, 1);
        ai.applyOutcomeReward(-2.f, 80);
    }
    ai.clearDeathSpots();
    float corrected = ai.confidenceAt(spikeAheadFeatures(), 0.f, 0.f);
    std::printf("        after 30 deaths while holding there: %.3f\n", corrected);
    CHECK(corrected < jump - 0.3f, "outcomes override a wrong prior");
}

void testCreditAssignment() {
    std::printf("credit assignment\n");
    OnDeviceAI ai;
    ai.setSeed(11);
    ai.resetModel(false); // cold: only outcomes teach it
    float idleBefore = ai.predictHoldProbability(idleFeatures());
    float spikeBefore = ai.predictHoldProbability(spikeAheadFeatures());

    for (int attempt = 0; attempt < 25; ++attempt) {
        // 200 uneventful frames of releasing on empty road ...
        for (int k = 0; k < 200; ++k) ai.recordStep(idleFeatures(), 0, false, 0.03f, 10.f * k, 13.f);
        // ... then the AI stays released next to a spike and dies.
        for (int k = 0; k < 8; ++k) ai.recordStep(spikeAheadFeatures(), 0, false, 0.03f, 2000.f + k, 13.f);
        ai.recordDeathSpot(2008.f, 13.f, 0);
        ai.applyOutcomeReward(-2.f, 80);
    }
    float idleAfter = ai.predictHoldProbability(idleFeatures());
    float spikeAfter = ai.predictHoldProbability(spikeAheadFeatures());
    std::printf("        P(hold | spike): %.3f -> %.3f, P(hold | idle): %.3f -> %.3f\n", spikeBefore, spikeAfter, idleBefore, idleAfter);
    CHECK(spikeAfter > spikeBefore + 0.1f && spikeAfter > 0.7f, "dying while released next to a spike raises P(hold) there");
    CHECK(idleAfter < 0.5f, "blame does not leak onto idle frames (old code taught 'always jump')");
    (void)idleBefore;
}

void testBoundedTraining() {
    std::printf("bounded training cost\n");
    OnDeviceAI ai;
    ai.setSeed(5);
    ai.resetModel(false);
    for (int k = 0; k < 20000; ++k) ai.recordStep(spikeAheadFeatures(), k % 2, false, 0.03f, k, 13.f);
    size_t before = ai.totalUpdates();
    ai.applyOutcomeReward(-2.f, 80);
    size_t used = ai.totalUpdates() - before;
    CHECK(used <= 40 * 32, "one death costs at most 1280 sample updates regardless of history size");
    CHECK(ai.sampleCount() <= 2048 + 2048 + 6144, "replay memory stays capped");
}

void testDeathSpots() {
    std::printf("death-spot memory\n");
    OnDeviceAI ai;
    ai.recordDeathSpot(500.f, 13.f, 1);
    ai.recordDeathSpot(500.f, 13.f, 1);
    CHECK(ai.deathPenaltyAt(500.f, 13.f, 1) > 0.4f, "repeated deaths build a penalty on the fatal action");
    CHECK(ai.deathPenaltyAt(500.f, 13.f, 0) == 0.f, "the opposite action is not penalised");
    CHECK(ai.deathPenaltyAt(900.f, 13.f, 1) == 0.f, "penalty is local");
    ai.clearDeathSpots();
    CHECK(ai.deathPenaltyAt(500.f, 13.f, 1) == 0.f, "clearDeathSpots wipes the memory");
}

void testLearnsLevels() {
    std::printf("end-to-end learning (cold start, no prior)\n");
    int cleared = 0;
    constexpr int kLevels = 10;
    for (int seed = 1; seed <= kLevels; ++seed) {
        auto level = sim::makeLevel(static_cast<uint32_t>(seed));
        Policy policy(static_cast<uint64_t>(seed), false);
        auto r = sim::run(policy, level, {8.f, 14.f}, 200);
        if (r.firstClear) ++cleared;
    }
    std::printf("        cleared %d/%d random levels within 200 attempts\n", cleared, kLevels);
    CHECK(cleared >= 8, "cold-start AI clears most random levels within 200 attempts");
}

} // namespace

int main() {
    testPersistence();
    testPrior();
    testCreditAssignment();
    testBoundedTraining();
    testDeathSpots();
    testLearnsLevels();
    std::printf(g_failures ? "\n%d FAILED\n" : "\nall tests passed\n", g_failures);
    return g_failures ? 1 : 0;
}
