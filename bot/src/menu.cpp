#include "bot_tab.hpp"
#include "mods_tab.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/CCKeyboardDispatcher.hpp>
#include <imgui-cocos.hpp>

#include <filesystem>

using namespace geode::prelude;

namespace {
    // ImGui's built-in font has no Cyrillic glyphs.
    void loadFont() {
        constexpr auto path = "C:\\Windows\\Fonts\\segoeui.ttf";
        if (std::filesystem::exists(path)) {
            ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 18.f);
        }
    }

    void draw() {
        // GD hides the system cursor inside levels, so ImGui draws its own there.
        ImGui::GetIO().MouseDrawCursor = PlayLayer::get() != nullptr;
        ImGui::SetNextWindowSize({640, 480}, ImGuiCond_FirstUseEver);
        ImGui::Begin("gmode");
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
    ImGuiCocos::get().setup(loadFont).draw(draw);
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
