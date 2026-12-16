#include "pathfinder.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>

using namespace geode::prelude;

class ResetAIConfirmLayer : public CCLayer {
private:
    std::function<void()> m_onConfirm;

    void onCancel(CCObject*) {
        this->removeFromParentAndCleanup(true);
    }

    void onConfirm(CCObject*) {
        auto cb = m_onConfirm;
        this->removeFromParentAndCleanup(true);
        if (cb) cb();
    }

protected:
    bool init(std::function<void()> onConfirm) {
        if (!CCLayer::init()) return false;
        m_onConfirm = std::move(onConfirm);

        auto winSize = CCDirector::sharedDirector()->getWinSize();

        auto dimBg = CCLayerColor::create({0, 0, 0, 175}, winSize.width, winSize.height);
        this->addChild(dimBg, 0);

        auto panel = CCScale9Sprite::create("GJ_square01.png");
        panel->setContentSize({340.f, 185.f});
        panel->setPosition(winSize / 2.f);
        this->addChild(panel, 1);

        auto title = CCLabelBMFont::create("Wipe All AI Data?", "goldFont.fnt");
        title->setScale(0.55f);
        title->setColor({255, 110, 110});
        title->setPosition({winSize.width / 2.f, winSize.height / 2.f + 62.f});
        this->addChild(title, 2);

        auto line1 = CCLabelBMFont::create("This will wipe all trained AI data.", "chatFont.fnt");
        line1->setScale(0.68f);
        line1->setPosition({winSize.width / 2.f, winSize.height / 2.f + 22.f});
        this->addChild(line1, 2);

        auto line2 = CCLabelBMFont::create("Resetting is NOT recommended!", "chatFont.fnt");
        line2->setScale(0.68f);
        line2->setColor({255, 190, 90});
        line2->setPosition({winSize.width / 2.f, winSize.height / 2.f + 2.f});
        this->addChild(line2, 2);

        auto menu = CCMenu::create();
        menu->setPosition(winSize / 2.f);
        this->addChild(menu, 2);

        auto cancelSpr = ButtonSprite::create("Keep AI", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        cancelSpr->setScale(0.52f);
        auto cancelBtn = CCMenuItemSpriteExtra::create(
            cancelSpr, this, menu_selector(ResetAIConfirmLayer::onCancel)
        );
        cancelBtn->setPosition({-65.f, -52.f});
        menu->addChild(cancelBtn);

        auto wipeSpr = ButtonSprite::create("Wipe Data", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        wipeSpr->setScale(0.52f);
        auto wipeBtn = CCMenuItemSpriteExtra::create(
            wipeSpr, this, menu_selector(ResetAIConfirmLayer::onConfirm)
        );
        wipeBtn->setPosition({65.f, -52.f});
        menu->addChild(wipeBtn);

        this->setKeypadEnabled(true);
        return true;
    }

    void keyBackClicked() override {
        this->removeFromParentAndCleanup(true);
    }

public:
    static ResetAIConfirmLayer* create(std::function<void()> onConfirm) {
        auto ret = new ResetAIConfirmLayer();
        if (ret && ret->init(std::move(onConfirm))) {
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
};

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
    CCLabelBMFont* m_statusNote = nullptr;

    void onClose(CCObject*) {
        this->removeFromParentAndCleanup(true);
    }

    void onTabSettings(CCObject*) { switchTab(Tab::Settings); }
    void onTabAI(CCObject*) { switchTab(Tab::AI); }
    void onTabAbout(CCObject*) { switchTab(Tab::About); }
    void onTabChangelog(CCObject*) { switchTab(Tab::Changelog); }

    void setStatusNote(std::string const& text, ccColor3B color = {200, 230, 255}) {
        if (m_statusNote) {
            m_statusNote->setString(text.c_str());
            m_statusNote->setColor(color);
        }
    }

    void switchTab(Tab tab) {
        m_currentTab = tab;
        m_statusNote = nullptr;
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
        label->setScale(0.34f);
        label->setAnchorPoint({0.f, 0.5f});
        label->setPosition({-148.f, y});
        menu->addChild(label);

        bool current = Mod::get()->getSettingValue<bool>(settingKey);
        auto statusLabel = CCLabelBMFont::create(current ? "ON" : "OFF", "bigFont.fnt");
        statusLabel->setScale(0.34f);
        statusLabel->setColor(current ? ccColor3B{80, 255, 120} : ccColor3B{255, 95, 95});

        auto btn = CCMenuItemSpriteExtra::create(
            statusLabel,
            this,
            menu_selector(PathFinderSettingsLayer::onToggle)
        );
        btn->setUserObject(CCString::create(settingKey));
        btn->setPosition({132.f, y});
        menu->addChild(btn);
    }

    void buildSettingsTab() {
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_contentContainer->addChild(menu);

        addToggle(menu, "Enable Path Finder", "enabled", 34.f);
        addToggle(menu, "Show Jump Dots", "show-path", 10.f);
        addToggle(menu, "Highlight Hitboxes", "show-hitboxes", -14.f);
        addToggle(menu, "Auto-Recalculate", "auto-recalculate", -38.f);
    }

    void buildAITab() {
        auto menu = CCMenu::create();
        menu->setPosition({0.f, 0.f});
        m_contentContainer->addChild(menu);

        addToggle(menu, "Learn From Player", "ai-learn-player", 40.f);
        addToggle(menu, "AI Self-Play", "ai-self-play", 20.f);

        auto const& ai = pathfinder::Engine::get().ai();
        auto stats = CCLabelBMFont::create(
            fmt::format("Samples: {} | Attempts learned: {}", ai.sampleCount(), ai.episodeCount()).c_str(),
            "chatFont.fnt"
        );
        stats->setScale(0.58f);
        stats->setPosition({0.f, 2.f});
        m_contentContainer->addChild(stats);

        std::string recText = ai.episodeCount() < 15
            ? "Rec: Learn from 15+ attempts for steadier jumps"
            : (ai.episodeCount() < 60
                ? "Rec: Good start! 60+ attempts improves tough timings"
                : "Rec: Strong training data reached across attempts");

        auto recLabel = CCLabelBMFont::create(recText.c_str(), "chatFont.fnt");
        recLabel->setScale(0.52f);
        recLabel->setColor(ai.episodeCount() >= 15 ? ccColor3B{120, 255, 160} : ccColor3B{255, 215, 110});
        recLabel->setPosition({0.f, -15.f});
        m_contentContainer->addChild(recLabel);

        auto exportSpr = ButtonSprite::create("Export AI", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        exportSpr->setScale(0.44f);
        auto exportBtn = CCMenuItemSpriteExtra::create(
            exportSpr, this, menu_selector(PathFinderSettingsLayer::onExportAI)
        );
        exportBtn->setPosition({-90.f, -38.f});
        menu->addChild(exportBtn);

        auto importSpr = ButtonSprite::create("Import AI", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        importSpr->setScale(0.44f);
        auto importBtn = CCMenuItemSpriteExtra::create(
            importSpr, this, menu_selector(PathFinderSettingsLayer::onImportAI)
        );
        importBtn->setPosition({0.f, -38.f});
        menu->addChild(importBtn);

        auto resetSpr = ButtonSprite::create("Reset AI", "goldFont.fnt", "GJ_button_01.png", 0.6f);
        resetSpr->setScale(0.44f);
        auto resetBtn = CCMenuItemSpriteExtra::create(
            resetSpr, this, menu_selector(PathFinderSettingsLayer::onResetAI)
        );
        resetBtn->setPosition({90.f, -38.f});
        menu->addChild(resetBtn);

        m_statusNote = CCLabelBMFont::create("Save: pathfinder_ai_export.txt", "chatFont.fnt");
        m_statusNote->setScale(0.52f);
        m_statusNote->setColor({180, 220, 255});
        m_statusNote->setPosition({0.f, -62.f});
        m_contentContainer->addChild(m_statusNote);
    }

    void onExportAI(CCObject*) {
        bool ok = pathfinder::Engine::get().ai().exportToFile();
        setStatusNote(
            ok ? "Exported AI data to save folder!" : "Export failed!",
            ok ? ccColor3B{110, 255, 140} : ccColor3B{255, 100, 100}
        );
    }

    void onImportAI(CCObject*) {
        bool ok = pathfinder::Engine::get().ai().importFromFile();
        if (ok) {
            switchTab(Tab::AI);
            setStatusNote("Imported AI data successfully!", {110, 255, 140});
        } else {
            setStatusNote("No valid export file found!", {255, 100, 100});
        }
    }

    void onResetAI(CCObject*) {
        auto scene = CCDirector::sharedDirector()->getRunningScene();
        if (!scene) return;

        auto confirm = ResetAIConfirmLayer::create([this]() {
            pathfinder::Engine::get().ai().resetModel();
            this->switchTab(Tab::AI);
            this->setStatusNote("All AI training data wiped.", {255, 130, 130});
        });
        if (confirm) {
            scene->addChild(confirm, 1200);
        }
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

        auto descLine = CCLabelBMFont::create("Jump dots, hitbox scanner & Hold/Release AI", "chatFont.fnt");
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
            "- Dots stay ahead in front of player (no curve)",
            "- Blocks manual inputs while AI self-plays",
            "- Learns immediately on AI & player deaths",
            "- Rewards trigger boxes on clean exit only"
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

class $modify(PathFinderGameLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        if (down && isPlayer1 && pathfinder::Engine::get().isAiControlling() && !pathfinder::Engine::get().isApplyingAiInput()) {
            // Block manual player button presses while AI self-play controls gameplay
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }
};

class $modify(PathFinderPlayerObject, PlayerObject) {
    void pushButton(PlayerButton button) {
        auto& eng = pathfinder::Engine::get();
        if (button == PlayerButton::Jump && eng.isAiControlling() && !eng.isApplyingAiInput()) {
            return;
        }
        PlayerObject::pushButton(button);
        if (button == PlayerButton::Jump) {
            if (auto pl = PlayLayer::get()) {
                eng.onPlayerInputChanged(pl, this, true);
            }
        }
    }

    void releaseButton(PlayerButton button) {
        auto& eng = pathfinder::Engine::get();
        if (button == PlayerButton::Jump && eng.isAiControlling() && !eng.isApplyingAiInput()) {
            return;
        }
        PlayerObject::releaseButton(button);
        if (button == PlayerButton::Jump) {
            if (auto pl = PlayLayer::get()) {
                eng.onPlayerInputChanged(pl, this, false);
            }
        }
    }

    void playerDestroyed(bool p0) {
        if (auto pl = PlayLayer::get()) {
            pathfinder::Engine::get().onPlayerDeath(pl, this);
        }
        PlayerObject::playerDestroyed(p0);
    }
};

class $modify(PathFinderPlayLayer, PlayLayer) {
    struct Fields {
        CCDrawNode* m_drawNode = nullptr;
    };

    void ensureOverlay() {
        if (!m_fields->m_drawNode && this->m_objectLayer) {
            auto dn = CCDrawNode::create();
            dn->setID("pathfinder-overlay"_spr);
            this->m_objectLayer->addChild(dn, 999);
            m_fields->m_drawNode = dn;
        }
    }

    void redrawOverlay() {
        ensureOverlay();
        auto dn = m_fields->m_drawNode;
        if (!dn) return;
        dn->clear();

        if (!Mod::get()->getSettingValue<bool>("enabled")) return;

        auto const& decision = pathfinder::Engine::get().lastDecision();

        // Dots placed ahead in front of the player (no path line or falling curve)
        if (Mod::get()->getSettingValue<bool>("show-path")) {
            for (auto const& dot : decision.dots) {
                ccColor4F dotColor = dot.shouldJumpHere
                    ? ccColor4F{0.2f, 1.0f, 0.45f, 0.95f}  // Bright green where AI should jump
                    : ccColor4F{0.45f, 0.75f, 1.0f, 0.55f}; // Soft blue where no jump is needed

                float radius = dot.shouldJumpHere ? 6.f : 4.f;
                dn->drawDot({dot.x, dot.y}, radius, dotColor);
            }
        }

        // Draw categorized hitboxes (spawn anti-cheat hitbox drawn black)
        if (Mod::get()->getSettingValue<bool>("show-hitboxes")) {
            for (auto const& hb : decision.hitboxes) {
                float hw = std::max(6.f, hb.width * 0.5f);
                float hh = std::max(6.f, hb.height * 0.5f);
                CCPoint bl{hb.x - hw, hb.y - hh};
                CCPoint tr{hb.x + hw, hb.y + hh};

                ccColor4F boxColor{0.7f, 0.7f, 0.7f, 0.45f};
                switch (hb.category) {
                    case pathfinder::HitboxCategory::SpawnAntiCheat:
                        boxColor = {0.0f, 0.0f, 0.0f, 0.95f};
                        break;
                    case pathfinder::HitboxCategory::Hazard:
                        boxColor = {1.0f, 0.25f, 0.25f, 0.75f};
                        break;
                    case pathfinder::HitboxCategory::Solid:
                        boxColor = {0.25f, 0.65f, 1.0f, 0.65f};
                        break;
                    case pathfinder::HitboxCategory::Interactable:
                        boxColor = {1.0f, 0.8f, 0.2f, 0.75f};
                        break;
                    case pathfinder::HitboxCategory::Other:
                        boxColor = {0.75f, 0.75f, 0.75f, 0.4f};
                        break;
                }

                dn->drawRect(bl, tr, {0.f, 0.f, 0.f, 0.f}, 1.5f, boxColor);
            }
        }
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        if (!PlayLayer::init(level, dontCreateObjects)) {
            return false;
        }

        pathfinder::Engine::get().onLevelLoaded(std::string(level->m_levelName));
        ensureOverlay();
        if (Mod::get()->getSettingValue<bool>("enabled")) {
            log::info("Path Finder initialized for level: {}", level->m_levelName);
        }

        return true;
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        pathfinder::Engine::get().onFrameTick(this, this->m_player1);
        redrawOverlay();
    }

    void resetLevel() {
        bool died = this->m_player1 && this->m_player1->m_isDead;
        pathfinder::Engine::get().onAttemptReset(this, this->m_player1, died);
        PlayLayer::resetLevel();
        redrawOverlay();
    }

    void levelComplete() {
        pathfinder::Engine::get().onLevelComplete(this, this->m_player1);
        PlayLayer::levelComplete();
    }
};
