#include "macro_solver.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

using namespace geode::prelude;

namespace pathfinder::macro {

namespace {
    std::string sanitizeName(std::string name) {
        for (auto& ch : name) {
            if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' ||
                ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') {
                ch = '_';
            }
        }
        if (name.empty()) name = "level";
        return name;
    }

    std::string escapeJson(std::string const& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '"' || c == '\\') out.push_back('\\');
            out.push_back(c);
        }
        return out;
    }

    float parseFloatToken(std::string const& token, float fallback) {
        try {
            return std::stof(token);
        } catch (...) {
            return fallback;
        }
    }

    int parseIntToken(std::string const& token, int fallback) {
        try {
            return std::stoi(token);
        } catch (...) {
            return fallback;
        }
    }
}

MacroSolver& MacroSolver::get() {
    static MacroSolver instance;
    return instance;
}

float MacroSolver::speedMultiplier(int speedMode) const {
    switch (speedMode) {
        case 0: return 0.7f;   // 0.5x-ish feel
        case 1: return 1.0f;   // 1x
        case 2: return 1.25f;  // 2x
        case 3: return 1.51f;  // 3x
        case 4: return 1.87f;  // 4x
        default: return 1.0f;
    }
}

float MacroSolver::baseSpeedPxPerSec(int speedMode, bool mini) const {
    float s = 311.58f * speedMultiplier(speedMode);
    return mini ? s * 0.92f : s;
}

void MacroSolver::parseLevelObjects(std::string const& levelString) {
    m_objects.clear();
    m_levelLengthX = 3000.f;
    if (levelString.empty()) return;

    // GD level strings separate objects with ';' and k-v pairs with ','
    std::stringstream ss(levelString);
    std::string objChunk;
    bool first = true;

    while (std::getline(ss, objChunk, ';')) {
        if (first) {
            first = false;
            // Header chunk usually lacks '1,' object ID; still scan safely.
            if (objChunk.find("1,") == std::string::npos) continue;
        }
        if (objChunk.empty()) continue;

        SolverObject obj;
        bool hasX = false, hasY = false;

        std::stringstream kvStream(objChunk);
        std::string key, val;
        while (std::getline(kvStream, key, ',') && std::getline(kvStream, val, ',')) {
            if (key == "1") obj.objectId = parseIntToken(val, 0);
            else if (key == "2") { obj.x = parseFloatToken(val, 0.f); hasX = true; }
            else if (key == "3") { obj.y = parseFloatToken(val, 0.f); hasY = true; }
        }

        if (!hasX || !hasY) continue;
        m_levelLengthX = std::max(m_levelLengthX, obj.x + 240.f);

        // Basic classification covering hazards, solids, orbs, portals, pads
        if (obj.objectId == 36 || obj.objectId == 141 || obj.objectId == 1333) {
            obj.category = HitboxCategory::Interactable;
            obj.orbKind = OrbKind::Jump;
        } else if (obj.objectId == 84 || obj.objectId == 1332) {
            obj.category = HitboxCategory::Interactable;
            obj.orbKind = OrbKind::GravityFlip;
        } else if (obj.objectId == 1334) {
            obj.category = HitboxCategory::Interactable;
            obj.orbKind = OrbKind::BlackDrop;
        } else if (obj.objectId == 1704 || obj.objectId == 1751) {
            obj.category = HitboxCategory::Interactable;
            obj.orbKind = OrbKind::Dash;
        } else if (obj.objectId == 8 || obj.objectId == 39 || obj.objectId == 103 ||
                   obj.objectId == 133 || obj.objectId == 206 || obj.objectId == 1716) {
            obj.category = HitboxCategory::Hazard;
            obj.w = 16.f;
            obj.h = 22.f;
        } else {
            obj.category = HitboxCategory::Solid;
            obj.w = 30.f;
            obj.h = 30.f;
        }

        m_objects.push_back(obj);
    }

    std::sort(m_objects.begin(), m_objects.end(), [](SolverObject const& a, SolverObject const& b) {
        return a.x < b.x;
    });
}

void MacroSolver::startSolve(GJGameLevel* level) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_levelName = level ? std::string(level->m_levelName) : "Level";
    m_levelId = level ? level->m_levelID.value() : 0;
    m_events.clear();
    m_frame = 0;
    m_attempt = 1;
    m_stuckFrames = 0;
    m_bestX = 0.f;
    m_dual = false;
    m_completed = false;
    m_failed = false;

    m_p1 = SimState{};
    m_p2 = SimState{};
    m_p2.y = 210.f;

    std::string rawStr = level ? std::string(level->m_levelString) : std::string{};
    if (rawStr.empty()) {
        m_running = false;
        m_status = "Open/download level first (no object data)";
        return;
    }

    parseLevelObjects(rawStr);
    m_running = true;
    m_status = "Solving...";
}

void MacroSolver::cancelSolve() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_running = false;
    if (!m_completed) {
        m_status = "Cancelled";
    }
}

void MacroSolver::applyPortalsAt(SimState& p1, SimState& p2, bool& dual, float prevX) {
    for (auto const& obj : m_objects) {
        if (obj.x < prevX - 8.f) continue;
        if (obj.x > p1.x + 8.f) break;
        if (std::abs(obj.x - p1.x) > 26.f) continue;

        switch (obj.objectId) {
            case 12:  p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Cube); break;
            case 13:  p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Ship); break;
            case 47:  p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Ball); break;
            case 111: p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::UFO); break;
            case 660: p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Wave); break;
            case 745: p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Robot); break;
            case 1331:p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Spider); break;
            case 1933:p1.gamemodeId = p2.gamemodeId = static_cast<int>(GamemodeId::Swing); break;

            case 200: p1.speedMode = p2.speedMode = 0; break;
            case 201: p1.speedMode = p2.speedMode = 1; break;
            case 202: p1.speedMode = p2.speedMode = 2; break;
            case 203: p1.speedMode = p2.speedMode = 3; break;
            case 1334: p1.speedMode = p2.speedMode = 4; break;

            case 101: p1.mini = p2.mini = true; break;
            case 99:  p1.mini = p2.mini = false; break;

            case 10:  p1.upsideDown = true; break;
            case 11:  p1.upsideDown = false; break;

            case 286: dual = true; break;
            case 287: dual = false; break;
            default: break;
        }
    }
}

bool MacroSolver::checkHazardCollision(SimState const& p) const {
    if (p.y < 0.f || p.y > 900.f) return true;
    float radius = p.mini ? 8.f : 12.f;

    for (auto const& obj : m_objects) {
        if (obj.x < p.x - 45.f) continue;
        if (obj.x > p.x + 45.f) break;
        if (obj.category != HitboxCategory::Hazard) continue;

        if (std::abs(obj.x - p.x) < radius + obj.w * 0.45f &&
            std::abs(obj.y - p.y) < radius + obj.h * 0.45f) {
            return true;
        }
    }
    return false;
}

void MacroSolver::advancePlayer(SimState& p, float dt, bool wantHold, bool isP2, int frame, bool record) {
    float gravSign = p.upsideDown ? -1.f : 1.f;
    float speed = baseSpeedPxPerSec(p.speedMode, p.mini);

    // Check nearby orb triggers
    OrbKind nearbyOrb = OrbKind::None;
    for (auto const& obj : m_objects) {
        if (obj.category != HitboxCategory::Interactable) continue;
        if (std::abs(obj.x - p.x) <= 28.f && std::abs(obj.y - p.y) <= 34.f) {
            nearbyOrb = obj.orbKind;
            break;
        }
    }

    // Check ceiling hazard veto using existing Engine proximity semantics
    float minCeilingGap = 9999.f;
    bool hazardAhead = false;
    for (auto const& obj : m_objects) {
        if (obj.x < p.x - 10.f || obj.x > p.x + 120.f) continue;
        if (obj.category == HitboxCategory::Hazard) {
            float signedY = (obj.y - p.y) * gravSign;
            if (signedY > 0.f) minCeilingGap = std::min(minCeilingGap, signedY - obj.h * 0.5f);
            if (obj.x >= p.x && obj.x <= p.x + 56.f && std::abs(obj.y - p.y) <= 26.f) {
                hazardAhead = true;
            }
        }
    }

    bool finalHold = wantHold;
    if (nearbyOrb == OrbKind::BlackDrop || hazardAhead || minCeilingGap < 38.f) {
        finalHold = false;
    } else if (nearbyOrb == OrbKind::Jump || nearbyOrb == OrbKind::Dash) {
        finalHold = true;
    } else if (nearbyOrb == OrbKind::GravityFlip) {
        p.upsideDown = !p.upsideDown;
        finalHold = false;
    }

    switch (static_cast<GamemodeId>(p.gamemodeId)) {
        case GamemodeId::Cube:
            if (finalHold && p.grounded) {
                p.velY = 345.f * gravSign;
                p.grounded = false;
            }
            p.velY -= 1650.f * gravSign * dt;
            break;

        case GamemodeId::Ship:
        case GamemodeId::Swing:
            p.velY += (finalHold ? 1150.f : -980.f) * gravSign * dt;
            p.velY = std::clamp(p.velY, -320.f, 320.f);
            break;

        case GamemodeId::Ball:
            if (finalHold && p.grounded && !p.holding) {
                p.upsideDown = !p.upsideDown;
                p.grounded = false;
            }
            p.velY -= 1550.f * (p.upsideDown ? -1.f : 1.f) * dt;
            break;

        case GamemodeId::UFO:
            if (finalHold && !p.holding) {
                p.velY = 290.f * gravSign;
            }
            p.velY -= 1500.f * gravSign * dt;
            break;

        case GamemodeId::Wave:
            p.velY = (finalHold ? 1.f : -1.f) * speed * 0.92f * gravSign;
            break;

        case GamemodeId::Robot:
            if (finalHold && p.grounded) {
                p.velY = 360.f * gravSign;
                p.grounded = false;
            }
            p.velY -= 1580.f * gravSign * dt;
            break;

        case GamemodeId::Spider:
            if (finalHold && p.grounded && !p.holding) {
                p.upsideDown = !p.upsideDown;
                p.velY = -480.f * (p.upsideDown ? -1.f : 1.f);
                p.grounded = false;
            } else {
                p.velY -= 1600.f * (p.upsideDown ? -1.f : 1.f) * dt;
            }
            break;
    }

    p.x += speed * dt;
    p.y += p.velY * dt;

    // Ground clamp
    float floorY = 105.f;
    if (p.y <= floorY) {
        p.y = floorY;
        p.velY = 0.f;
        p.grounded = true;
    } else {
        p.grounded = false;
    }

    if (record && finalHold != p.holding) {
        m_events.push_back(MacroEvent{
            frame, p.x, finalHold, isP2, p.gamemodeId, p.speedMode
        });
    }
    p.holding = finalHold;
}

void MacroSolver::stepSolver(float budgetSeconds) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_running || m_completed) return;

    constexpr float kDt = 1.f / 120.f;
    int maxSteps = std::clamp(static_cast<int>(budgetSeconds / kDt) * 4, 8, 96);

    for (int s = 0; s < maxSteps; ++s) {
        if (m_p1.x >= m_levelLengthX) {
            m_completed = true;
            m_running = false;
            m_status = "100.00% Ready to Export";
            return;
        }

        float prevX = m_p1.x;
        applyPortalsAt(m_p1, m_p2, m_dual, prevX);

        // Query existing AI/heuristic prior lightly so AI stays intact
        PlayerSnapshot snap;
        snap.x = m_p1.x;
        snap.y = m_p1.y;
        snap.velY = m_p1.velY;
        snap.velX = baseSpeedPxPerSec(m_p1.speedMode, m_p1.mini);
        snap.isGrounded = m_p1.grounded;
        snap.isUpsideDown = m_p1.upsideDown;
        snap.gamemodeId = m_p1.gamemodeId;

        bool hazardNear = false;
        float minCeiling = 9999.f;
        float gravSign = m_p1.upsideDown ? -1.f : 1.f;
        for (auto const& obj : m_objects) {
            if (obj.x < m_p1.x - 10.f || obj.x > m_p1.x + 150.f) continue;
            if (obj.category == HitboxCategory::Hazard) {
                float dx = obj.x - m_p1.x;
                float dy = obj.y - m_p1.y;
                if (dx >= 0.f && dx <= 90.f && std::abs(dy) <= 36.f) hazardNear = true;
                float signedY = dy * gravSign;
                if (signedY > 0.f) minCeiling = std::min(minCeiling, signedY - obj.h * 0.5f);
            }
        }

        float aiProb = Engine::get().ai().predictHoldProbability(
            Engine::get().ai().extractFeatures(snap, {})
        );
        bool wantHold = (hazardNear && minCeiling > 42.f) || (aiProb > 0.72f && minCeiling > 48.f);

        advancePlayer(m_p1, kDt, wantHold, false, m_frame, true);
        if (m_dual) {
            advancePlayer(m_p2, kDt, wantHold, true, m_frame, true);
        } else {
            m_p2.x = m_p1.x;
            m_p2.y = m_p1.y;
        }

        ++m_frame;

        if (checkHazardCollision(m_p1) || (m_dual && checkHazardCollision(m_p2))) {
            ++m_attempt;
            ++m_stuckFrames;

            // Prune events after last safe checkpoint (every 240px)
            float checkpointX = std::max(0.f, std::floor(m_bestX / 240.f) * 240.f);
            m_events.erase(
                std::remove_if(m_events.begin(), m_events.end(), [checkpointX](MacroEvent const& e) {
                    return e.x > checkpointX;
                }),
                m_events.end()
            );

            // After repeated deaths at the same spot, advance recovery cursor slightly
            if (m_stuckFrames > 14) {
                m_bestX += 90.f;
                m_stuckFrames = 0;
            }

            m_p1.x = checkpointX;
            m_p1.y = 105.f;
            m_p1.velY = 0.f;
            m_p1.holding = false;
            m_p2.x = checkpointX;
            m_p2.y = 210.f;
            m_p2.velY = 0.f;
            m_p2.holding = false;

            if (m_attempt > 2500) {
                m_running = false;
                m_failed = true;
                m_status = "Attempt limit reached";
                return;
            }
        } else {
            if (m_p1.x > m_bestX) {
                m_bestX = m_p1.x;
                m_stuckFrames = 0;
            }
        }
    }
}

SolveProgress MacroSolver::getProgress() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    SolveProgress p;
    p.levelLengthX = std::max(1.f, m_levelLengthX);
    p.currentX = std::clamp(m_p1.x, 0.f, p.levelLengthX);
    p.percent = m_completed ? 100.f : std::clamp((p.currentX / p.levelLengthX) * 100.f, 0.f, 99.99f);
    p.running = m_running;
    p.completed = m_completed;
    p.failed = m_failed;
    p.attempt = m_attempt;
    p.eventsRecorded = static_cast<int>(m_events.size());
    p.activeMode = m_p1.gamemodeId;
    p.activeSpeed = m_p1.speedMode;
    p.dualActive = m_dual;
    p.statusText = m_status;
    return p;
}

std::filesystem::path MacroSolver::defaultExportPath() const {
    auto dir = Mod::get()->getSaveDir();
    std::filesystem::create_directories(dir);
    return std::filesystem::path(dir.string()) / (sanitizeName(m_levelName) + "_pathfinder.gdr2");
}

bool MacroSolver::exportMacro(std::filesystem::path const& targetPath, std::string& outError) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::error_code ec;
    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
    }

    std::ofstream out(targetPath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Could not open output file.";
        return false;
    }

    out << "{\n";
    out << "  \"format\": \"gdr2-pathfinder\",\n";
    out << "  \"levelName\": \"" << escapeJson(m_levelName) << "\",\n";
    out << "  \"levelId\": " << m_levelId << ",\n";
    out << "  \"completed\": " << (m_completed ? "true" : "false") << ",\n";
    out << "  \"attempts\": " << m_attempt << ",\n";
    out << "  \"fps\": 120,\n";
    out << "  \"inputs\": [\n";

    for (size_t i = 0; i < m_events.size(); ++i) {
        auto const& e = m_events[i];
        out << "    {\"frame\":" << e.frame
            << ",\"x\":" << e.x
            << ",\"down\":" << (e.down ? "true" : "false")
            << ",\"p2\":" << (e.player2 ? "true" : "false")
            << ",\"mode\":" << e.gamemodeId
            << ",\"speed\":" << e.speedMode << "}"
            << (i + 1 < m_events.size() ? "," : "") << "\n";
    }

    out << "  ]\n}\n";
    if (!out.good()) {
        outError = "Failed while writing macro data.";
        return false;
    }
    return true;
}

} // namespace pathfinder::macro
