// Minimal stand-in for <Geode/Geode.hpp> so src/ai.cpp (the learner) can be compiled and
// tested on a normal machine without the Geode SDK or Geometry Dash.
#pragma once

#include <cstdlib>
#include <filesystem>
#include <string>

class GameObject;
class PlayerObject;
class PlayLayer;

namespace cocos2d {
struct CCPoint {
    float x = 0.f;
    float y = 0.f;
    CCPoint() = default;
    CCPoint(float px, float py) : x(px), y(py) {}
};
}

namespace geode {
class Mod {
public:
    static Mod* get() {
        static Mod instance;
        return &instance;
    }
    std::filesystem::path getSaveDir() const {
        char const* dir = std::getenv("PF_TEST_SAVE_DIR");
        return dir ? dir : "/tmp/pf_test_save";
    }
};
namespace prelude {
using geode::Mod;
}
}
