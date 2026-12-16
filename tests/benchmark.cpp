// Learning-speed benchmark: how many attempts does each AI need to beat a random level?
//
//   ./benchmark [levels=30] [maxAttempts=300]
//
// Every level is random (spike singles/doubles/triples). All AIs run in self-play from
// scratch and use exactly the same decision/learning hooks the mod calls in-game.
#include "legacy_ai.hpp"
#include "sim.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <numeric>
#include <string>

namespace {

struct LegacyPolicy {
    legacy::LegacyAI ai;
    int lastAction = 0;

    void begin() {}
    bool act(sim::World const& w) {
        auto snap = w.snapshot();
        auto f = ai.extractFeatures(snap, w.nearby());
        auto d = ai.decide(snap, f);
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

struct NewPolicy {
    pathfinder::OnDeviceAI ai;
    int lastAction = 0;

    NewPolicy(uint64_t seed, bool prior) {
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
        auto d = ai.decide(f, snap.x, snap.y, std::getenv("PF_NO_EXPLORE") == nullptr);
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

struct Summary {
    std::string name;
    std::vector<int> firstClear; // 0 = never
    std::vector<float> progress25, progress50;
    double learnMsPerDeath = 0.0;
};

void print(Summary const& s, int maxAttempts) {
    int n = static_cast<int>(s.firstClear.size());
    auto within = [&](int k) {
        int c = 0;
        for (int v : s.firstClear) c += (v > 0 && v <= k);
        return 100.0 * c / n;
    };
    std::vector<int> eff;
    for (int v : s.firstClear) eff.push_back(v > 0 ? v : maxAttempts + 1);
    std::sort(eff.begin(), eff.end());
    int median = eff[eff.size() / 2];
    auto mean = [](std::vector<float> const& v) {
        return 100.0 * std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
    };
    std::printf("  %-26s cleared<=25: %5.1f%%  <=50: %5.1f%%  <=100: %5.1f%%  <=%d: %5.1f%%  | median attempts: %s  | best%% @25: %5.1f  @50: %5.1f | learn ms/death: %.3f\n",
        s.name.c_str(), within(25), within(50), within(100), maxAttempts, within(maxAttempts),
        median > maxAttempts ? (">" + std::to_string(maxAttempts)).c_str() : std::to_string(median).c_str(),
        mean(s.progress25), mean(s.progress50), s.learnMsPerDeath);
}

template <class MakePolicy>
Summary bench(std::string name, int levels, int maxAttempts, sim::Params params, MakePolicy make) {
    Summary s;
    s.name = std::move(name);
    double ms = 0.0;
    int deaths = 0;
    for (int seed = 1; seed <= levels; ++seed) {
        auto level = sim::makeLevel(static_cast<uint32_t>(seed));
        auto policy = make(static_cast<uint64_t>(seed));
        auto r = sim::run(*policy, level, params, maxAttempts);
        s.firstClear.push_back(r.firstClear);
        auto at = [&](int k) { return r.bestProgress[std::min<size_t>(k, r.bestProgress.size()) - 1]; };
        s.progress25.push_back(at(25));
        s.progress50.push_back(at(50));
        ms += r.learnMillis;
        deaths += r.deaths;
    }
    s.learnMsPerDeath = deaths ? ms / deaths : 0.0;
    return s;
}

void scenario(char const* title, int levels, int maxAttempts, sim::Params params) {
    std::printf("\n%s (%d random levels, up to %d attempts each)\n", title, levels, maxAttempts);
    print(bench("old AI (v0.1.0)", levels, maxAttempts, params,
                [](uint64_t) { return std::make_unique<LegacyPolicy>(); }), maxAttempts);
    print(bench("new AI, cold start", levels, maxAttempts, params,
                [](uint64_t seed) { return std::make_unique<NewPolicy>(seed, false); }), maxAttempts);
    print(bench("new AI, warm start", levels, maxAttempts, params,
                [](uint64_t seed) { return std::make_unique<NewPolicy>(seed, true); }), maxAttempts);
}

} // namespace

int main(int argc, char** argv) {
    int levels = argc > 1 ? std::atoi(argv[1]) : 30;
    int maxAttempts = argc > 2 ? std::atoi(argv[2]) : 300;

    scenario("Scenario A: spike hitboxes as the prior assumes", levels, maxAttempts, {8.f, 14.f});
    // Hitboxes the hand-written prior is wrong about: the AI has to correct it from outcomes.
    scenario("Scenario B: taller spikes (12x28) than the prior assumes (8x14)", levels, maxAttempts, {12.f, 28.f});
    return 0;
}
