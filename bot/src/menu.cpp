#include "bot_tab.hpp"
#include "gd_style.hpp"
#include "mods_tab.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCKeyboardDispatcher.hpp>
#include <imgui-cocos.hpp>

using namespace geode::prelude;

namespace {
    void draw() {
        // GD hides the system cursor inside levels, so ImGui draws its own there.
        ImGui::GetIO().MouseDrawCursor = PlayLayer::get() != nullptr;
        ImGui::SetNextWindowSize({640, 480}, ImGuiCond_FirstUseEver);
        ImGui::Begin("gmode", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse);
        gd_style::title("gmode");
        ImGui::TextDisabled("%s - Home: скрыть/показать", Mod::get()->getVersion().toVString().c_str());
        if (ImGui::BeginTabBar("tabs")) {
            if (ImGui::BeginTabItem("Бот")) {
                bot_tab::draw();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Моды")) {
                mods_tab::draw();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::End();
    }
}

$on_mod(Loaded) {
    ImGuiCocos::get().setup(gd_style::load).draw(draw);
    ImGuiCocos::get().setVisible(false);
}

class $modify(CCKeyboardDispatcher) {
    bool dispatchKeyboardMSG(enumKeyCodes key, bool down, bool repeat, double time) {
        if (key == KEY_Home && down && !repeat) {
            ImGuiCocos::get().toggle();
            return true;
        }
        return CCKeyboardDispatcher::dispatchKeyboardMSG(key, down, repeat, time);
    }
};
