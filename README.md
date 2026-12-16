# Path Finder

A cross-platform **Geode** mod for **Geometry Dash (2.2091)** built with **Geode SDK v6.1.0**, adding a pause-menu settings overlay, toggleable path/obstacle options, and in-game About and Changelog views.

## Features (v0.1.0)

- **Pause Menu Integration:** Adds a **Path Finder** button to `PauseLayer` that opens an in-game settings overlay (`PathFinderSettingsLayer`).
- **Quick Toggles:** Toggle **Enable Path Finder**, **Show Calculated Path**, **Highlight Obstacles**, and **Auto-Recalculate** directly in-game.
- **About & Changelog Tabs:** Switch between **Settings**, **About**, and **Changelog** inside the overlay without leaving the pause screen.
- **Multi-Platform Builds:** Configured via GitHub Actions (`geode-sdk/build-geode-mod-docker`) to build and merge into a universal `.geode` package across `android64`, `android32`, `ios`, `win`, `macm1`, and `macintel`.

## Requirements & Compatibility

- **Geometry Dash:** `2.2091`
- **Geode SDK:** `6.1.0`
- **C++ Standard:** `C++23`

## Installation

1. Download the merged `.geode` package from the latest GitHub Actions artifact or release.
2. Place or open the `.geode` file with **Geode** on your platform (Windows, macOS, iOS, or Android).
3. Launch Geometry Dash and pause inside a level to open **Path Finder**.

## Project Structure

- `mod.json` — Geode mod metadata (`luna5941gameryt.path-finder`) and setting definitions.
- `CMakeLists.txt` — C++23 build configuration and Geode SDK setup.
- `src/main.cpp` — `PauseLayer` button/overlay (`PathFinderSettingsLayer`) and `PlayLayer` initialization hook.
- `src/ai.cpp` — on-device learner (features, small neural net, replay memory, death-spot memory, persistence).
- `src/pathfinder.cpp` — hitbox scanning and the per-frame `Engine` that feeds the learner.
- `tests/` — simulator, unit tests and benchmark for the learner (no Geode needed).
- `.github/workflows/build.yml` — Automated multi-target Docker build and universal package merge workflow.
- `changelog.md` — Release history and changes.

## Testing the AI

The learner (`src/ai.cpp`) has no Geode dependency, so it can be tested and benchmarked on any machine with a C++20 compiler:

```sh
tests/run.sh          # unit tests + old-vs-new learning benchmark
tests/run.sh test     # unit tests only
tests/run.sh bench 50 # benchmark with 50 random levels
```

## Author

Created by **Luna5941GamerYT** (`Luna5941GamerYT`).
