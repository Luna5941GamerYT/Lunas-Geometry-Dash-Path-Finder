#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

class $modify(PathFinderPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) {
            return false;
        }

        if (Mod::get()->getSettingValue<bool>("enabled")) {
            log::info("Path Finder initialized for level: {}", level->m_levelName);
        }

        return true;
    }
};
