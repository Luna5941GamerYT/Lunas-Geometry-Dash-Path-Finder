#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/Popup.hpp>

using namespace geode::prelude;

class PathFinderSettingsPopup : public Popup<> {
private:
    void addToggleRow(CCMenu* menu, float yPos, char const* label, std::string const& settingKey) {
        auto rowLabel = CCLabelBMFont::create(label, "bigFont.fnt");
        rowLabel->setScale(0.45f);
        rowLabel->setAnchorPoint({0.f, 0.5f});
        rowLabel->setPosition({-135.f, yPos});
        menu->addChild(rowLabel);

        auto onSpr = CCSprite::createWithSpriteFrameName("GJ_checkOn_001.png");
        auto offSpr = CCSprite::createWithSpriteFrameName("GJ_checkOff_001.png");
        onSpr->setScale(0.75f);
        offSpr->setScale(0.75f);

        bool currentVal = Mod::get()->getSettingValue<bool>(settingKey);

        auto toggler = CCMenuItemToggler::create(
            offSpr,
            onSpr,
            this,
            menu_selector(PathFinderSettingsPopup::onToggleSetting)
        );
        toggler->setID(settingKey);
        toggler->toggle(currentVal);
        toggler->setPosition({125.f, yPos});
        menu->addChild(toggler);
    }

    void onToggleSetting(CCObject* sender) {
        auto toggler = static_cast<CCMenuItemToggler*>(sender);
        if (!toggler) return;

        std::string key = toggler->getID();
        // CCMenuItemToggler passes the state BEFORE the click toggles it
        bool nextState = !toggler->isToggled();
        Mod::get()->setSettingValue<bool>(key, nextState);
        log::debug("Path Finder setting '{}' set to {}", key, nextState);
    }

protected:
    bool setup() override {
        this->setTitle("Path Finder Settings");

        auto menu = CCMenu::create();
        menu->setPosition(this->m_mainLayer->getContentSize() / 2.f);
        this->m_mainLayer->addChild(menu);

        addToggleRow(menu, 48.f,  "Enable Path Finder", "enabled");
        addToggleRow(menu, 16.f,  "Show Calculated Path", "show-path");
        addToggleRow(menu, -16.f, "Highlight Obstacles", "show-hitboxes");
        addToggleRow(menu, -48.f, "Auto-Recalculate", "auto-recalculate");

        return true;
    }

public:
    static PathFinderSettingsPopup* create() {
        auto ret = new PathFinderSettingsPopup();
        if (ret->initAnchored(320.f, 210.f)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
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
        if (auto popup = PathFinderSettingsPopup::create()) {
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
