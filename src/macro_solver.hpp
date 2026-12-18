#pragma once

#include "pathfinder.hpp"
#include <Geode/Geode.hpp>
#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace pathfinder::macro {

enum class SpeedMode {
    Half = 0,
    Normal = 1,
    Fast = 2,
    Faster = 3,
    Fastest = 4
};

struct MacroEvent {
    int frame = 0;
    float x = 0.f;
    bool down = false;
    bool player2 = false;
    int gamemodeId = 0;
    int speedMode = 1;
};

struct SimState {
    float x = 0.f;
    float y = 105.f;
    float velY = 0.f;
    int gamemodeId = 0;
    int speedMode = 1;
    bool mini = false;
    bool upsideDown = false;
    bool grounded = true;
    bool holding = false;
    bool dead = false;
};

struct SolverObject {
    float x = 0.f;
    float y = 0.f;
    float w = 30.f;
    float h = 30.f;
    HitboxCategory category = HitboxCategory::Other;
    OrbKind orbKind = OrbKind::None;
    int objectId = 0;
};

struct SolveProgress {
    float percent = 0.f;          // 0.00 to 100.00
    bool running = false;
    bool completed = false;       // true when 100.00% reached
    bool failed = false;
    int attempt = 0;
    int eventsRecorded = 0;
    float currentX = 0.f;
    float levelLengthX = 1.f;
    int activeMode = 0;
    int activeSpeed = 1;
    bool dualActive = false;
    std::string statusText = "Ready";
};

class MacroSolver {
public:
    static MacroSolver& get();

    void startSolve(GJGameLevel* level);
    void cancelSolve();
    void stepSolver(float budgetSeconds = 0.012f);

    SolveProgress getProgress() const;
    bool exportMacro(std::filesystem::path const& targetPath, std::string& outError) const;
    std::filesystem::path defaultExportPath() const;

private:
    void parseLevelObjects(std::string const& levelString);
    float speedMultiplier(int speedMode) const;
    float baseSpeedPxPerSec(int speedMode, bool mini) const;
    void advancePlayer(SimState& p, float dt, bool wantHold, bool isP2, int frame, bool record);
    bool checkHazardCollision(SimState const& p) const;
    void applyPortalsAt(SimState& p1, SimState& p2, bool& dual, float prevX);

    mutable std::mutex m_mutex;
    std::string m_levelName = "Level";
    int m_levelId = 0;
    float m_levelLengthX = 3000.f;
    std::vector<SolverObject> m_objects;
    std::vector<MacroEvent> m_events;

    SimState m_p1;
    SimState m_p2;
    bool m_dual = false;
    int m_frame = 0;
    int m_attempt = 0;
    int m_stuckFrames = 0;
    float m_bestX = 0.f;
    bool m_running = false;
    bool m_completed = false;
    bool m_failed = false;
    std::string m_status = "Ready";
};

} // namespace pathfinder::macro
