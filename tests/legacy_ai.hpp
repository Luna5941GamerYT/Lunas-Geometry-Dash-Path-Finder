// The original (v0.1.0) learner, copied unchanged apart from removing disk I/O and the
// Geode settings lookups. It exists only so tests/benchmark.cpp can compare old vs new.
#pragma once

#include "pathfinder.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace legacy {

using namespace pathfinder;
using F8 = std::array<float, 8>;

struct Sample {
    F8 features{};
    int action = 0;
    float reward = 0.f;
    float x = 0.f;
    float y = 0.f;
};

class LegacyAI {
public:
    struct Decision {
        bool hold = false;
        float confidence = 0.f;
    };

    static float sigmoid(float x) {
        x = std::clamp(x, -12.f, 12.f);
        return 1.f / (1.f + std::exp(-x));
    }

    F8 extractFeatures(PlayerSnapshot const& player, std::vector<NearbyObjectInfo> const& nearby) const {
        float minHazardDist = 440.f;
        float hazardRelY = 0.f;
        float minSolidDist = 440.f;
        float minInteractableDist = 440.f;
        for (auto const& obj : nearby) {
            if (obj.category == HitboxCategory::SpawnAntiCheat) continue;
            if (obj.relX < -15.f) continue;
            float dist = std::hypot(obj.relX, obj.relY);
            if (obj.category == HitboxCategory::Hazard && dist < minHazardDist) {
                minHazardDist = dist;
                hazardRelY = obj.relY;
            } else if (obj.category == HitboxCategory::Solid && dist < minSolidDist) {
                minSolidDist = dist;
            } else if (obj.category == HitboxCategory::Interactable && dist < minInteractableDist) {
                minInteractableDist = dist;
            }
        }
        return {
            std::clamp(player.velY / 18.f, -1.5f, 1.5f),
            std::clamp(hazardRelY / 150.f, -1.5f, 1.5f),
            1.f - std::clamp(minHazardDist / 440.f, 0.f, 1.f),
            1.f - std::clamp(minSolidDist / 440.f, 0.f, 1.f),
            1.f - std::clamp(minInteractableDist / 440.f, 0.f, 1.f),
            player.isGrounded ? 1.f : 0.f,
            player.isUpsideDown ? 1.f : 0.f,
            std::clamp(static_cast<float>(player.gamemodeId) / 7.f, 0.f, 1.f)
        };
    }

    float predict(F8 const& f) const {
        float z = m_bias;
        for (size_t i = 0; i < f.size(); ++i) z += m_weights[i] * f[i];
        return sigmoid(z);
    }

    Decision decide(PlayerSnapshot const& snap, F8 const& features) const {
        float prob = predict(features);
        float heuristicHold = 0.2f;
        if (snap.isGrounded && features[2] > 0.25f) {
            heuristicHold = 0.85f;
        } else if (snap.gamemodeId == 1 || snap.gamemodeId == 4) {
            heuristicHold = (features[1] > 0.f) ? 0.78f : 0.22f;
        } else if (features[4] > 0.45f && !snap.isGrounded) {
            heuristicHold = 0.72f;
        }
        float blended = (m_updates < 120) ? (0.35f * prob + 0.65f * heuristicHold) : prob;
        float holdPenalty = deathPenaltyAt(snap.x, snap.y, 1);
        float releasePenalty = deathPenaltyAt(snap.x, snap.y, 0);
        blended = std::clamp(blended - holdPenalty + releasePenalty, 0.f, 1.f);
        return {blended >= 0.52f, blended};
    }

    void recordStep(F8 const& features, int action, bool fromPlayer, float stepReward, float x, float y) {
        Sample s;
        s.features = features;
        s.action = action ? 1 : 0;
        s.reward = fromPlayer ? (stepReward + 0.15f) : stepReward;
        s.x = x;
        s.y = y;
        if (m_buffer.size() >= kMaxBuffer) m_buffer.erase(m_buffer.begin());
        m_buffer.push_back(s);
    }

    void recordDeathSpot(float x, float y, int actionAtDeath) {
        for (auto& spot : m_spots) {
            if (std::hypot(spot.x - x, spot.y - y) < 55.f) {
                ++spot.deaths;
                spot.x = (spot.x + x) * 0.5f;
                spot.y = (spot.y + y) * 0.5f;
                spot.lastAction = actionAtDeath;
                return;
            }
        }
        if (m_spots.size() >= 128) m_spots.erase(m_spots.begin());
        m_spots.push_back(DeathSpotMemory{x, y, 1, actionAtDeath});
    }

    float deathPenaltyAt(float x, float y, int candidateAction) const {
        float penalty = 0.f;
        for (auto const& spot : m_spots) {
            float dist = std::hypot(spot.x - x, spot.y - y);
            if (dist < 65.f && spot.lastAction == candidateAction) {
                float proximity = 1.f - (dist / 65.f);
                penalty += std::min(0.65f, 0.22f * static_cast<float>(spot.deaths)) * proximity;
            }
        }
        return penalty;
    }

    void applyOutcomeReward(float terminalReward, size_t recentSteps) {
        if (m_buffer.empty()) return;
        size_t start = m_buffer.size() > recentSteps ? m_buffer.size() - recentSteps : 0;
        for (size_t i = start; i < m_buffer.size(); ++i) {
            float weight = static_cast<float>(i - start + 1) / static_cast<float>(m_buffer.size() - start);
            float spotPenalty = (terminalReward < 0.f)
                ? deathPenaltyAt(m_buffer[i].x, m_buffer[i].y, m_buffer[i].action)
                : 0.f;
            m_buffer[i].reward += (terminalReward - spotPenalty) * weight;
        }
        trainBatch(8, 0.025f);
    }

    void trainBatch(size_t epochs, float learningRate) {
        if (m_buffer.empty()) return;
        for (size_t e = 0; e < epochs; ++e) {
            for (auto const& sample : m_buffer) {
                float pred = predict(sample.features);
                float target = (sample.reward < -0.5f)
                    ? (sample.action ? 0.f : 1.f)
                    : static_cast<float>(sample.action);
                float scale = std::clamp(0.4f + std::abs(sample.reward), 0.2f, 3.0f);
                float error = (pred - target) * scale;
                for (size_t i = 0; i < m_weights.size(); ++i) {
                    m_weights[i] -= learningRate * error * sample.features[i];
                    m_weights[i] = std::clamp(m_weights[i], -5.f, 5.f);
                }
                m_bias -= learningRate * error;
                m_bias = std::clamp(m_bias, -5.f, 5.f);
                ++m_updates;
            }
        }
    }

    size_t updates() const { return m_updates; }

private:
    F8 m_weights{};
    float m_bias = 0.f;
    size_t m_updates = 0;
    std::vector<Sample> m_buffer;
    std::vector<DeathSpotMemory> m_spots;
    static constexpr size_t kMaxBuffer = 8192;
};

} // namespace legacy
