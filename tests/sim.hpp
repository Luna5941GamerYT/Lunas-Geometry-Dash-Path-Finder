// A tiny Geometry-Dash-like cube simulator used to measure how fast an AI learns.
// Physics constants are GD's real cube values (per 60 fps frame): jump 11.18 u, gravity
// 0.958 u/frame^2, 311.58 u/s forward speed. Holding on the ground jumps (and re-jumps on
// landing), exactly like the game.
#pragma once

#include "pathfinder.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <vector>

namespace sim {

struct Params {
    float spikeW = 8.f;  // spike hitbox width
    float spikeH = 14.f; // spike hitbox height
};

struct Level {
    std::vector<float> spikes; // hitbox centre x of every spike
    float length = 7000.f;
};

inline Level makeLevel(uint32_t seed, float length = 7000.f) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> uni(0.f, 1.f);
    Level level;
    level.length = length;
    float x = 600.f;
    while (x < length - 400.f) {
        float r = uni(rng);
        int n = r < 0.65f ? 1 : 2; // triples leave a ~2-frame window with these hitboxes: not a fair test
        for (int i = 0; i < n; ++i) level.spikes.push_back(x + 30.f * static_cast<float>(i));
        x += 30.f * static_cast<float>(n - 1) + 200.f + 220.f * uni(rng);
    }
    return level;
}

class World {
public:
    enum class Status { Alive, Dead, Won };

    World(Level const& level, Params params) : m_level(level), m_p(params) { reset(); }

    void reset() {
        m_x = 0.f;
        m_y = kHalf;
        m_vy = 0.f;
        m_grounded = true;
    }

    Status step(bool hold) {
        if (hold && m_grounded) {
            m_vy = 11.18f;
            m_grounded = false;
        }
        if (!m_grounded) m_vy -= 0.958f;
        m_y += m_vy;
        if (m_y <= kHalf && m_vy <= 0.f) {
            m_y = kHalf;
            m_vy = 0.f;
            m_grounded = true;
        }
        m_x += 5.193f;

        float bottom = m_y - kHalf;
        for (float sx : m_level.spikes) {
            if (sx < m_x - 60.f) continue;
            if (sx > m_x + 60.f) break;
            if (std::abs(m_x - sx) < m_p.spikeW * 0.5f + kHalf && bottom < m_p.spikeH) return Status::Dead;
        }
        return m_x >= m_level.length ? Status::Won : Status::Alive;
    }

    pathfinder::PlayerSnapshot snapshot() const {
        pathfinder::PlayerSnapshot s;
        s.x = m_x;
        s.y = m_y;
        s.velX = 311.58f;
        s.velY = m_vy;
        s.isGrounded = m_grounded;
        return s;
    }

    std::vector<pathfinder::NearbyObjectInfo> nearby() const {
        std::vector<pathfinder::NearbyObjectInfo> out;
        for (float sx : m_level.spikes) {
            float dx = sx - m_x;
            if (dx < -80.f) continue;
            if (dx > 440.f) break;
            pathfinder::NearbyObjectInfo o;
            o.x = sx;
            o.y = m_p.spikeH * 0.5f;
            o.relX = dx;
            o.relY = o.y - m_y;
            o.width = m_p.spikeW;
            o.height = m_p.spikeH;
            o.category = pathfinder::HitboxCategory::Hazard;
            out.push_back(o);
        }
        return out;
    }

    float x() const { return m_x; }
    float y() const { return m_y; }
    float progress() const { return std::min(1.f, m_x / m_level.length); }

private:
    static constexpr float kHalf = 13.f;
    Level const& m_level;
    Params m_p;
    float m_x = 0.f, m_y = kHalf, m_vy = 0.f;
    bool m_grounded = true;
};

struct RunResult {
    int firstClear = 0; // 1-based attempt of first completion, 0 = never
    std::vector<float> bestProgress; // best progress after attempt i (1-based -> index i-1)
    double learnMillis = 0.0;        // wall time spent inside learning calls
    int deaths = 0;
};

// Policy concept: begin(), bool act(World const&), onDeath(x, y), onWin()
template <class Policy>
RunResult run(Policy& policy, Level const& level, Params params, int maxAttempts) {
    using clock = std::chrono::steady_clock;
    RunResult r;
    World world(level, params);
    float best = 0.f;
    for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
        world.reset();
        policy.begin();
        for (int frame = 0; frame < 4000; ++frame) {
            bool hold = policy.act(world);
            auto status = world.step(hold);
            if (status == World::Status::Dead) {
                auto t0 = clock::now();
                policy.onDeath(world.x(), world.y());
                r.learnMillis += std::chrono::duration<double, std::milli>(clock::now() - t0).count();
                ++r.deaths;
                break;
            }
            if (status == World::Status::Won) {
                auto t0 = clock::now();
                policy.onWin();
                r.learnMillis += std::chrono::duration<double, std::milli>(clock::now() - t0).count();
                r.firstClear = attempt;
                break;
            }
        }
        best = std::max(best, world.progress());
        r.bestProgress.push_back(best);
        if (r.firstClear) {
            // Once cleared, progress stays at 100% for the remaining attempts.
            while (static_cast<int>(r.bestProgress.size()) < maxAttempts) r.bestProgress.push_back(1.f);
            break;
        }
    }
    return r;
}

} // namespace sim
