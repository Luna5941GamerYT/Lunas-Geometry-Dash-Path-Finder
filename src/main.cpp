#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;

class PathFinderSettingsLayer : public FLAlertLayer {
protected:
    bool init(float width, float height) {
        if (!FLAlertLayer::init(nullptr, "Path Finder Settings", "Close", nullptr, width, false, height, 0.f)) {
            return false;
        }

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto menu = CCMenu::create();
        menu->setPosition(winSize / 2.f);
        this->m_mainLayer->addChild(menu, 10);

        struct ToggleEntry {
            char const* label;
            char const* key;
            float y;
        };

        ToggleEntry entries[] = {
            {"Enable Path Finder",   "enabled",          42.f},
            {"Show Calculated Path", "show-path",        14.f},
            {"Highlight Obstacles",  "show-hitboxes",   -14.f},
            {"Auto-Recalculate",     "auto-recalculate",-42.f},
        };

        for (auto const& entry : entries) {
            auto label = CCLabelBMFont::create(entry.label, "bigFont.fnt");
            label->setScale(0.42f);
            label->setAnchorPoint({0.f, 0.5f});
            label->setPosition({-130.f, entry.y});
            menu->addChild(label);

            bool current = Mod::get()->getSettingValue<bool>(entry.key);
            auto statusLabel = CCLabelBMFont::create(current ? "ON" : "OFF", "bigFont.fnt");
            statusLabel->setScale(0.42f);
            statusLabel->setColor(current ? ccColor3B{80, 255, 120} : ccColor3B{255, 95, 95});

            auto btn = CCMenuItemSpriteExtra::create(
                statusLabel,
                this,
                menu_selector(PathFinderSettingsLayer::onToggle)
            );
            btn->setUserObject(CCString::create(entry.key));
            btn->setPosition({115.f, entry.y});
            menu->addChild(btn);
        }

        return true;
    }

    void onToggle(CCObject* sender) {
        auto btn = static_cast<CCMenuItemSpriteExtra*>(sender);
        if (!btn) return;

        auto keyObj = static_cast<CCString*>(btn->getUserObject());
        if (!keyObj) return;

        std::string key = keyObj->getCString();
        bool nextVal = !Mod::get()->getSettingValue<bool>(key);
        Mod::get()->setSettingValue<bool>(key, nextVal);

        if (auto label = static_cast<CCLabelBMFont*>(btn->getNormalImage())) {
            label->setString(nextVal ? "ON" : "OFF");
            label->setColor(nextVal ? ccColor3B{80, 255, 120} : ccColor3B{255, 95, 95});
        }

        log::info("Path Finder setting '{}' -> {}", key, nextVal);
    }

public:
    static PathFinderSettingsLayer* create() {
        auto ret = new PathFinderSettingsLayer();
        if (ret && ret->init(330.f, 210.f)) {
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
};

class $modify(PathFinderPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto winSize = CCDirector::sharedDirector()->getWinSize();

        auto btnSpr = ButtonSprite::create("Path Finder", "goldFont.fnt", "GJ_button_01.png", 0.7f);
        btnSpr->setScale(0.7f);

        auto btn = CCMenuItemSpriteExtra::create(
            btnSpr,
            this,
            menu_selector(PathFinderPauseLayer::onPathFinderButton)
        );
        btn->setID("path-finder-pause-btn"_spr);

        auto menu = CCMenu::create();
        menu->setPosition({winSize.width - 75.f, 55.f});
        menu->addChild(btn);
        menu->setID("path-finder-pause-menu"_spr);

        this->addChild(menu, 10);
    }

    void onPathFinderButton(CCObject*) {
        if (auto popup = PathFinderSettingsLayer::create()) {
            popup->show();
        }
    }
};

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
