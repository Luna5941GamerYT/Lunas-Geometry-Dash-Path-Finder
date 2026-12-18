#include "macro_solver.hpp"
#include <Geode/Geode.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <optional>
#include <string>

using namespace geode::prelude;

class PathFindProgressPopup : public CCLayer {
private:
    GJGameLevel* m_level = nullptr;
    CCLabelBMFont* m_percentLabel = nullptr;
    CCLabelBMFont* m_detailLabel = nullptr;
    CCMenuItemSpriteExtra* m_exportBtn = nullptr;

    void tickSolver(float dt) {
        auto& solver = pathfinder::macro::MacroSolver::get();
        solver.stepSolver(dt);
        auto p = solver.getProgress();

        if (m_percentLabel) {
            m_percentLabel->setString(fmt::format("{:05.2f}%", p.percent).c_str());
            m_percentLabel->setColor(p.completed ? ccColor3B{90, 255, 140} : ccColor3B{255, 225, 100});
        }
        if (m_detailLabel) {
            m_detailLabel->setString(
                fmt::format("{} | Att: {} | Inputs: {}", p.statusText, p.attempt, p.eventsRecorded).c_str()
            );
        }
        if (m_exportBtn) {
            m_exportBtn->setEnabled(p.completed);
            m_exportBtn->setOpacity(p.completed ? 255 : 130);
        }
    }

    void onExport(CCObject*) {
        auto& solver = pathfinder::macro::MacroSolver::get();
        auto defaultPath = solver.defaultExportPath();

#if defined(GEODE_IS_DESKTOP)
        geode::utils::file::FilePickOptions options;
        options.defaultPath = std::optional<asp::fs::Path>(asp::fs::Path(defaultPath.string()));

        geode::utils::file::pick(
            geode::utils::file::PickMode::SaveFile,
            options
        ).listen([this, &solver, defaultPath](auto result) {
            if (!result || result->isErr()) return;
            auto chosenAsp = result->unwrap();
            std::filesystem::path chosen = chosenAsp.empty()
                ? defaultPath
                : std::filesystem::path(chosenAsp.string());

            std::string err;
            if (solver.exportMacro(chosen, err)) {
                FLAlertLayer::create("Exported", fmt::format("Saved macro to:\n{}", chosen.string()).c_str(), "OK")->show();
            } else {
                FLAlertLayer::create("Export Failed", err.c_str(), "OK")->show();
            }
        });
#else
        std::string err;
        if (solver.exportMacro(defaultPath, err)) {
            geode::utils::file::openFolder(asp::fs::Path(defaultPath.parent_path().string()));
            FLAlertLayer::create("Exported", fmt::format("Saved macro to:\n{}", defaultPath.string()).c_str(), "OK")->show();
        } else {
            FLAlertLayer::create("Export Failed", err.c_str(), "OK")->show();
        }
#endif
    }

    void onClose(CCObject*) {
        pathfinder::macro::MacroSolver::get().cancelSolve();
        this->unschedule(schedule_selector(PathFindProgressPopup::tickSolver));
        this->removeFromParentAndCleanup(true);
    }

protected:
    bool init(GJGameLevel* level) {
        if (!CCLayer::init()) return false;
        m_level = level;

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        this->addChild(CCLayerColor::create({0, 0, 0, 175}, winSize.width, winSize.height));

        auto panel = CCScale9Sprite::create("GJ_square01.png");
        panel->setContentSize({350.f, 200.f});
        panel->setPosition(winSize / 2.f);
        this->addChild(panel);

        auto title = CCLabelBMFont::create("Path Finder Solver", "goldFont.fnt");
        title->setScale(0.55f);
        title->setPosition({winSize.width / 2.f, winSize.height / 2.f + 72.f});
        this->addChild(title);

        m_percentLabel = CCLabelBMFont::create("00.00%", "bigFont.fnt");
        m_percentLabel->setScale(0.85f);
        m_percentLabel->setPosition({winSize.width / 2.f, winSize.height / 2.f + 22.f});
        this->addChild(m_percentLabel);

        m_detailLabel = CCLabelBMFont::create("Starting...", "chatFont.fnt");
        m_detailLabel->setScale(0.62f);
        m_detailLabel->setPosition({winSize.width / 2.f, winSize.height / 2.f - 16.f});
        this->addChild(m_detailLabel);

        auto menu = CCMenu::create();
        menu->setPosition(winSize / 2.f);
        this->addChild(menu);

        auto expSpr = ButtonSprite::create("Export", "goldFont.fnt", "GJ_button_01.png", 0.65f);
        expSpr->setScale(0.55f);
        m_exportBtn = CCMenuItemSpriteExtra::create(expSpr, this, menu_selector(PathFindProgressPopup::onExport));
        m_exportBtn->setPosition({-65.f, -62.f});
        m_exportBtn->setEnabled(false);
        m_exportBtn->setOpacity(130);
        menu->addChild(m_exportBtn);

        auto closeSpr = ButtonSprite::create("Close", "goldFont.fnt", "GJ_button_01.png", 0.65f);
        closeSpr->setScale(0.55f);
        auto closeBtn = CCMenuItemSpriteExtra::create(closeSpr, this, menu_selector(PathFindProgressPopup::onClose));
        closeBtn->setPosition({65.f, -62.f});
        menu->addChild(closeBtn);

        pathfinder::macro::MacroSolver::get().startSolve(level);
        this->schedule(schedule_selector(PathFindProgressPopup::tickSolver), 0.03f);
        return true;
    }

public:
    static PathFindProgressPopup* create(GJGameLevel* level) {
        auto ret = new PathFindProgressPopup();
        if (ret && ret->init(level)) {
            ret->autorelease();
            return ret;
        }
        CC_SAFE_DELETE(ret);
        return nullptr;
    }
};

class $modify(PathFinderLevelInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;

        auto spr = ButtonSprite::create("Path Find", "goldFont.fnt", "GJ_button_01.png", 0.65f);
        spr->setScale(0.62f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(PathFinderLevelInfoLayer::onPathFind));
        btn->setID("pathfinder-solve-btn"_spr);

        if (auto menu = this->getChildByID("left-side-menu")) {
            menu->addChild(btn);
            menu->updateLayout();
        } else {
            auto winSize = CCDirector::sharedDirector()->getWinSize();
            auto fallback = CCMenu::create();
            fallback->setPosition({48.f, winSize.height * 0.5f});
            fallback->addChild(btn);
            this->addChild(fallback, 20);
        }
        return true;
    }

    void onPathFind(CCObject*) {
        if (!this->m_level) return;
        if (auto scene = CCDirector::sharedDirector()->getRunningScene()) {
            scene->addChild(PathFindProgressPopup::create(this->m_level), 1500);
        }
    }
};
