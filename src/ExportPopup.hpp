// ExportPopup.hpp
#pragma once
#include <Geode/ui/Popup.hpp>
#include "../macro/MacroExporter.hpp"

class ExportPopup : public geode::Popup {
private:
    pathfinder::macro::MacroData m_macro;

    bool setup() override;
    void onExport(cocos2d::CCObject* sender);

public:
    static ExportPopup* create(const pathfinder::macro::MacroData& macro);
};
