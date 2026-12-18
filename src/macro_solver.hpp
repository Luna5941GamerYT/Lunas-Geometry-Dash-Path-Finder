#pragma once

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

class GJGameLevel;

namespace pathfinder::macro {

enum class GamemodeId : int {
    Cube = 0,
    Ship = 1,
    Ball = 2,
    UFO = 3,
    Wave = 4,
    Robot = 5,
    Spider = 6,
    Swing = 7
};

struct MacroEvent {
    uint64_t frame = 0;
    float x = 0.f;
    bool down = false;
    bool player2 = false;
    uint8_t button = 1; // 1 = Jump (GDReplayFormat PlayerButton::Jump)
    int gamemodeId = 0;
    int speedMode = 1;
};

struct SolveProgress {
    float percent = 0.f;
    float currentX = 0.f;
    float levelLengthX = 1.f;
    bool running = false;
    bool completed = false;
    bool failed = false;
    int attempt = 1;
    int eventsRecorded = 0;
    int activeMode = 0;
    int activeSpeed = 1;
    bool dualActive = false;
    std::string statusText;
};

class MacroSolver {
public:
    static MacroSolver& get();

    void startSolve(GJGameLevel* level);
    void cancelSolve();
    void stepSolver(float budgetSeconds);
    SolveProgress getProgress() const;

    std::filesystem::path defaultExportPath() const;
    bool exportMacro(std::filesystem::path const& targetPath, std::string& outError) const;
    bool exportGdr(std::filesystem::path const& targetPath, std::string& outError) const;

private:
    enum class HitboxCategory { Solid, Hazard, Interactable };
    enum class OrbKind { None, Jump, GravityFlip, BlackDrop, Dash };

    struct SolverObject {
        int objectId = 0;
        float x = 0.f;
        float y = 0.f;
        float w = 30.f;
        float h = 30.f;
        HitboxCategory category = HitboxCategory::Solid;
        OrbKind orbKind = OrbKind::None;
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
    };

    mutable std::mutex m_mutex;

    std::string m_levelName = "Level";
    uint32_t m_levelId = 0;
    float m_levelLengthX = 3000.f;
    float m_bestX = 0.f;
    int m_stuckFrames = 0;
    uint64_t m_frame = 0;
    int m_attempt = 1;
    bool m_dual = false;
    bool m_running = false;
    bool m_completed = false;
    bool m_failed = false;
    std::string m_status = "Idle";

    SimState m_p1;
    SimState m_p2;
    std::vector<SolverObject> m_objects;
    std::vector<MacroEvent> m_events;
    std::vector<uint64_t> m_deaths;

    float speedMultiplier(int speedMode) const;
    float baseSpeedPxPerSec(int speedMode, bool mini) const;
    void parseLevelObjects(std::string const& levelString);
    void applyPortalsAt(SimState& p1, SimState& p2, bool& dual, float prevX);
    bool checkHazardCollision(SimState const& p) const;
    void advancePlayer(SimState& p, float dt, bool wantHold, bool isP2, uint64_t frame, bool record);
};

} // namespace pathfinder::macro
