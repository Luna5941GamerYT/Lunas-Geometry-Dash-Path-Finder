# Changelog

All notable changes to **Path Finder** are documented in this file.

## [0.1.0] - 2026-12-18

### Added
- **In-game Path Finder menu & UI (`src/main.cpp`)**: Added a `Path Finder` button on `PauseLayer` opening a tabbed overlay (`Settings`, `AI`, `About`, `Changelog`), toggleable switches for `enabled`, `show-path`, `show-hitboxes`, `auto-recalculate`, `ai-learn-player`, and `ai-self-play`, plus a confirmation popup before wiping AI data.
- **Overlay rendering**: Added `CCDrawNode` jump prediction dots (green when jumping/holding, blue otherwise) and color-coded hitbox outlines for hazards, solids, interactables/orbs, spawn anti-cheat objects, and other entities.
- **Dedicated AI module (`src/ai.cpp`)**: Split `OnDeviceAI` into its own translation unit with a 12-feature MLP (16 hidden units), binary model persistence (`pathfinder_ai_model.bin`), and export/import support (`pathfinder_ai_export.txt`, `PFAI_EXPORT_V3`).
- **Death-spot memory & quarantine**: Added spatial death-spot tracking (`DeathSpotMemory`) that quarantines repeated death spots (4+ deaths) to pause bad backprop updates and stop oscillation.
- **Macro solver & LevelInfoLayer integration (`src/macro_solver.hpp`, `src/macro_solver.cpp`, `src/macro_ui.cpp`)**: Planned/added a `Path Find` button on `LevelInfoLayer` with a live `00.00%` progress popup, `Export` button enabled at `100.00%`, OS-aware save dialog on desktop (`geode::utils::file::pick`) with mobile folder fallback, and `.gdr2`-style JSON macro export covering all 8 gamemodes (Cube, Ship, Ball, UFO, Wave, Robot, Spider, Swing), duals, mini/gravity states, and speed changes while keeping the on-device AI intact.

### Changed
- **Architecture iterations**: Consolidated from an initial 4-file layout (`pathfinder.hpp`, `ai.cpp`, `pathfinder.cpp`, `main.cpp`) to a temporary 3-file merge (`pathfinder.hpp`, `pathfinder.cpp`, `main.cpp` after removing `ai.cpp` to resolve CI/glob conflicts), then restored the 4-file layout with `OnDeviceAI` moved back into `src/ai.cpp` and `Engine::onLevelLoaded` wired into `PlayLayer::init`.
- **Orb & gamemode steering (`src/pathfinder.cpp`)**: Widened orb detection windows, added per-orb handling (`Jump`, `GravityFlip`, `BlackDrop`, `Dash`, `Generic`), adjusted ball orb pulse cooldowns, and shifted Ship/Wave/Swing steering toward ceiling/floor gap centering.
- **Training gates & reward shaping**: Gated negative outcome backprop on minimum attempt travel distance and non-quarantined spots, discarded short/micro-attempt steps, and renamed UI stats from raw updates to `Attempts learned` (`episodeCount()`).
- **CI & build targets**: Updated Android 64 / multi-platform Geode v6.1.0 (`GD 2.2091`) workflows so all matrix jobs and universal package merges build cleanly.

### Fixed
- **Stale pulse & cooldown state**: Reset `m_forceReleaseTicks` and `m_orbPulseCooldown` on level load, spawn resets, and attempt resets so attempt 1 does not inherit leftover cooldowns.
- **Manual input blocking during self-play**: Intercepted `GJBaseGameLayer::handleButton` and `PlayerObject::pushButton` / `releaseButton` so manual clicks don't interfere when AI Self-Play is active.
- **Ceiling-hazard & forward-spike vetoes**: Added overhead hazard checks and a forward hazard veto to cut down tutorial/ceiling-spike death loops.
- **Death-penalty sign bug**: Fixed `evaluateStep` so `releasePenalty` no longer adds onto `blended` and accidentally forces a click/hold into hazards; kept `aiWeight` at `0.f` during initial self-play testing while stabilizing deterministic steering.
