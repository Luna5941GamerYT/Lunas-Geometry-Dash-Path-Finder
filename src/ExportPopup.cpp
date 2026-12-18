// ExportPopup.cpp
#include "ExportPopup.hpp"

using namespace geode::prelude;
using namespace pathfinder::macro;

ExportPopup* ExportPopup::create(const MacroData& macro) {
    auto ret = new ExportPopup();
    ret->m_macro = extractNormalizedMacro(macro);
    if (ret->initAnchored(300.f, 160.f, "GJ_square01.png")) {
        ret->autorelease();
        return ret;
    }
    delete ret;
    return nullptr;
}

bool ExportPopup::setup() {
    this->setTitle("Export Macro");

    auto menu = CCMenu::create();
    menu->setPosition({ m_size.width / 2.f, m_size.height / 2.f - 10.f });

    auto addBtn = [&](const char* label, ExportFormat fmt, float x) {
        auto spr = ButtonSprite::create(label, "goldFont.fnt", "GJ_button_01.png", 0.7f);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ExportPopup::onExport));
        btn->setTag(static_cast<int>(fmt));
        btn->setPosition({ x, 0.f });
        menu->addChild(btn);
    };

    addBtn(".JSON", ExportFormat::JSON, -90.f);
    addBtn(".GDR2", ExportFormat::GDR2, 0.f);
    addBtn(".GDR",  ExportFormat::GDR,  90.f);

    m_mainLayer->addChild(menu);
    return true;
}

void ExportPopup::onExport(CCObject* sender) {
    auto fmt = static_cast<ExportFormat>(sender->getTag());
    auto saveDir = Mod::get()->getSaveDir() / "macros";

    auto res = exportMacroFile(m_macro, fmt, saveDir);
    if (!res) {
        Notification::create("Export failed: " + res.unwrapErr(), NotificationIcon::Error)->show();
        return;
    }

    Notification::create(
        "Saved " + res.unwrap().filename().string(),
        NotificationIcon::Success
    )->show();
}
