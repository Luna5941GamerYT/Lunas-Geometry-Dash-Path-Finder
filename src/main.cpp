#include "pathfinder.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>

using namespace geode::prelude;

class PathFinderSettingsLayer : public CCLayer {
private:
    enum class Tab {
        Settings,
        AI,
        About,
        Changelog
    };

    Tab m_currentTab = Tab::Settings;
    CCNode* m_contentContainer = nullptr;

    void onClose(CCObject*) {
        this->removeFromParentAndCleanup(true);
    }

    void onTabSettings(CCObject*) { switchTab(Tab::Settings); }
    void onTabAI(CCObject*) { switchTab(Tab::AI); }
    void onTabAbout(CCObject*) { switchTab(Tab::About); }
    void onTabChangelog(CCObject*) { switchTab(Tab::Changelog); }

    void switchTab(Tab tab) {
        m_currentTab = tab;
        if (!m_contentContainer) return;
        m_contentContainer->removeAllChildrenWithCleanup(true);

        switch (tab) {
            case Tab::Settings:  buildSettingsTab(); break;
            case Tab::AI:        buildAITab(); break;
            case Tab::About:     buildAboutTab(); break;
            case Tab::Changelog: buildChangelogTab(); break;
        }
    }

    void addToggle(CCMenu* menu, char const* labelText, char const* settingKey, float y) {
        auto label = CCLabelBMFont::create(labelText, "bigFont.fnt");
        label->setScale(0.35f);
        label->setAnchorPoint({0.f, 0.5f});
        label->setPosition({-145.f, y});
        menu->addChild(label);

        bool current = Mod::get()->getSettingValue<bool>(settingKey);
        auto statusLabel = CCLabelBMFont::create(current ? "ON" : "OFF", "bigFont.fnt");
        statusLabel->setScale(0.35f);
        statusLabel->setColor(current ? ccColor3B{80, 255, 120} : ccColor3B{255, 95, 95});

        auto btn = CCMenuItemSpriteExtra::create(
            statusLabel,
            this,
            menu_selector(PathFinderSettingsLayer::onToggle)
        );
        btn->setUserObject(CCString::create(settingKey));
        btn->setPosition({130.f, y});
        menu->addChild(btn);
    }

    void buildSettingsTab() {
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_contentContainer->addChild(menu);

        addToggle(menu, "Enable Path Finder", "enabled", 34.f);
        addToggle(menu, "Show Calculated Path", "show-path", 10.f);
        addToggle(menu, "Highlight Obstacles", "show-hitboxes", -14.f);
        addToggle(menu, "Auto-Recalculate", "auto-recalculate", -38.f);
    }

    void buildAITab() {
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_contentContainer->addChild(menu);

        addToggle(menu, "Learn From Player", "ai-learn-player", 36.f);
        addToggle(menu, "AI Self-Play", "ai-self-play", 12.f);

        auto const& ai = pathfinder::Engine::get().ai();
        auto stats = CCLabelBMFont::create(
            fmt::format("Samples: {} | Updates: {}", ai.sampleCount(), ai.totalUpdates()).c_str(),
            "chatFont.fnt"
        );
        stats->setScale(0.62f);
        stats->setPosition({0.f, -16.f});
        m_contentContainer->addChild(stats);

        auto trainSpr = ButtonSprite::create("Train Now", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        trainSpr->setScale(0.5f);
        auto trainBtn = CCMenuItemSpriteExtra::create(
            trainSpr, this, menu_selector(PathFinderSettingsLayer::onTrainNow)
        );
        trainBtn->setPosition({-52.f, -44.f});
        menu->addChild(trainBtn);

        auto resetSpr = ButtonSprite::create("Reset AI", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        resetSpr->setScale(0.5f);
        auto resetBtn = CCMenuItemSpriteExtra::create(
            resetSpr, this, menu_selector(PathFinderSettingsLayer::onResetAI)
        );
        resetBtn->setPosition({52.f, -44.f});
        menu->addChild(resetBtn);
    }

    void onTrainNow(CCObject*) {
        auto& ai = pathfinder::Engine::get().ai();
        ai.trainBatch(8, 0.02f);
        ai.saveToDisk();
        switchTab(Tab::AI);
    }

    void onResetAI(CCObject*) {
        pathfinder::Engine::get().ai().resetModel();
        switchTab(Tab::AI);
    }

    void buildAboutTab() {
        auto titleLine = CCLabelBMFont::create("Path Finder (v0.1.0)", "goldFont.fnt");
        titleLine->setScale(0.48f);
        titleLine->setPosition({0.f, 34.f});
        m_contentContainer->addChild(titleLine);

        auto authorLine = CCLabelBMFont::create("By Luna5941", "bigFont.fnt");
        authorLine->setScale(0.38f);
        authorLine->setPosition({0.f, 8.f});
        m_contentContainer->addChild(authorLine);

        auto descLine = CCLabelBMFont::create("Pathfinding, hitbox scan & Hold/Release AI", "chatFont.fnt");
        descLine->setScale(0.65f);
        descLine->setPosition({0.f, -20.f});
        m_contentContainer->addChild(descLine);

        auto sdkLine = CCLabelBMFont::create("GD 2.2091 | Geode SDK v6.1.0", "chatFont.fnt");
        sdkLine->setScale(0.65f);
        sdkLine->setColor({180, 220, 255});
        sdkLine->setPosition({0.f, -40.f});
        m_contentContainer->addChild(sdkLine);
    }

    void buildChangelogTab() {
        auto header = CCLabelBMFont::create("v0.1.0 Changes", "goldFont.fnt");
        header->setScale(0.45f);
        header->setPosition({0.f, 36.f});
        m_contentContainer->addChild(header);

        char const* lines[] = {
            "- Added Pause Menu Path Finder button & tabs",
            "- Added player POS/velocity/gamemode & hitbox scan",
            "- Added Hold/Release predictor & on-device AI",
            "- Added player input learning & self-play training"
        };

        float y = 12.f;
        for (auto line : lines) {
            auto lbl = CCLabelBMFont::create(line, "chatFont.fnt");
            lbl->setScale(0.62f);
            lbl->setAnchorPoint({0.f, 0.5f});
            lbl->setPosition({-145.f, y});
            m_contentContainer->addChild(lbl);
            y -= 18.f;
        }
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
    }

protected:
    bool init() override {
        if (!CCLayer::init()) return false;

        auto winSize = CCDirector::sharedDirector()->getWinSize();

        auto dimBg = CCLayerColor::create({0, 0, 0, 150}, winSize.width, winSize.height);
        this->addChild(dimBg, 0);

        auto panel = CCScale9Sprite::create("GJ_square01.png");
        panel->setContentSize({360.f, 240.f});
        panel->setPosition(winSize / 2.f);
        this->addChild(panel, 1);

        auto title = CCLabelBMFont::create("Path Finder", "goldFont.fnt");
        title->setScale(0.65f);
        title->setPosition({winSize.width / 2.f, winSize.height / 2.f + 96.f});
        this->addChild(title, 2);

        auto menu = CCMenu::create();
        menu->setPosition(winSize / 2.f);
        this->addChild(menu, 2);

        auto makeTabBtn = [&](char const* text, float x, SEL_MenuHandler handler) {
            auto spr = ButtonSprite::create(text, "goldFont.fnt", "GJ_button_01.png", 0.6f);
            spr->setScale(0.48f);
            auto btn = CCMenuItemSpriteExtra::create(spr, this, handler);
            btn->setPosition({x, 66.f});
            menu->addChild(btn);
        };

        makeTabBtn("Settings",  -118.f, menu_selector(PathFinderSettingsLayer::onTabSettings));
        makeTabBtn("AI",         -40.f, menu_selector(PathFinderSettingsLayer::onTabAI));
        makeTabBtn("About",       38.f, menu_selector(PathFinderSettingsLayer::onTabAbout));
        makeTabBtn("Changelog", 116.f, menu_selector(PathFinderSettingsLayer::onTabChangelog));

        m_contentContainer = CCNode::create();
        m_contentContainer->setPosition(winSize / 2.f);
        this->addChild(m_contentContainer, 3);

        switchTab(Tab::Settings);

        auto closeSpr = ButtonSprite::create("Close", "goldFont.fnt", "GJ_button_01.png", 0.7f);
        closeSpr->setScale(0.62f);
        auto closeBtn = CCMenuItemSpriteExtra::create(
            closeSpr, this, menu_selector(PathFinderSettingsLayer::onClose)
        );
        closeBtn->setPosition({0.f, -94.f});
        menu->addChild(closeBtn);

        this->setKeypadEnabled(true);
        return true;
    }

    void keyBackClicked() override {
        this->removeFromParentAndCleanup(true);
    }

public:
    static PathFinderSettingsLayer* create() {
        auto ret = new PathFinderSettingsLayer();
        if (ret && ret->init()) {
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
        if (auto layer = PathFinderSettingsLayer::create()) {
            if (auto scene = CCDirector::sharedDirector()->getRunningScene()) {
                scene->addChild(layer, 999);
            }
        }
    }
};

class $modify(PathFinderPlayerObject, PlayerObject) {
    void pushButton(PlayerButton button) {
        PlayerObject::pushButton(button);
        if (button == PlayerButton::Jump) {
            if (auto pl = PlayLayer::get()) {
                pathfinder::Engine::get().onPlayerInputChanged(pl, this, true);
            }
        }
    }

    void releaseButton(PlayerButton button) {
        PlayerObject::releaseButton(button);
        if (button == PlayerButton::Jump) {
            if (auto pl = PlayLayer::get()) {
                pathfinder::Engine::get().onPlayerInputChanged(pl, this, false);
            }
        }
    }
};

class $modify(PathFinderPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) {
            return false;
        }

        pathfinder::Engine::get();
        if (Mod::get()->getSettingValue<bool>("enabled")) {
            log::info("Path Finder initialized for level: {}", level->m_levelName);
        }

        return true;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        pathfinder::Engine::get().onFrameTick(this, this->m_player1);
    }

    void resetLevel() {
        bool died = this->m_player1 && this->m_player1->m_isDead;
        pathfinder::Engine::get().onAttemptReset(this, this->m_player1, died);
        PlayLayer::resetLevel();
    }
};
