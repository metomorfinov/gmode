#include "gd_style.hpp"

#include <algorithm>
#include <filesystem>
#include <string_view>

namespace {
    // Windows fonts with Cyrillic; GD's own bitmap fonts have none.
    constexpr auto BODY_FONT = "C:\\Windows\\Fonts\\segoeuib.ttf";
    constexpr auto TITLE_FONT = "C:\\Windows\\Fonts\\seguibl.ttf";
    constexpr float BODY_SIZE = 18;
    constexpr float TITLE_SIZE = 32;

    ImFont* titleFont = nullptr;

    ImVec4 rgb(int r, int g, int b, float a = 1) {
        return {r / 255.f, g / 255.f, b / 255.f, a};
    }

    ImU32 color(int r, int g, int b) {
        return ImGui::GetColorU32(rgb(r, g, b));
    }

    ImFont* addFont(char const* path, float size) {
        return std::filesystem::exists(path) ? ImGui::GetIO().Fonts->AddFontFromFileTTF(path, size) : nullptr;
    }

    // GD labels have a dark outline that ImGui fonts lack, so the text is stamped around its position first.
    void outline(ImDrawList* draw, ImVec2 pos, ImU32 shade, char const* begin, char const* end, float width) {
        for (float dx : {-width, 0.f, width}) {
            for (float dy : {-width, 0.f, width}) {
                if (dx != 0 || dy != 0) {
                    draw->AddText({pos.x + dx, pos.y + dy}, shade, begin, end);
                }
            }
        }
    }

    void applyColors() {
        auto& style = ImGui::GetStyle();
        style.WindowRounding = 14;
        style.ChildRounding = 10;
        style.FrameRounding = 8;
        style.PopupRounding = 10;
        style.ScrollbarRounding = 8;
        style.GrabRounding = 8;
        style.TabRounding = 8;
        style.WindowBorderSize = 4;
        style.ChildBorderSize = 2;
        style.PopupBorderSize = 2;
        style.FrameBorderSize = 0;
        style.WindowPadding = {16, 12};
        style.FramePadding = {10, 6};
        style.ItemSpacing = {10, 8};

        auto* c = style.Colors;
        c[ImGuiCol_Text] = rgb(255, 255, 255);
        c[ImGuiCol_TextDisabled] = rgb(255, 222, 170, .8f);
        c[ImGuiCol_TextSelectedBg] = rgb(255, 200, 60, .4f);
        // The brown of GD popups, a darker brown for lists and the dark rim around both.
        c[ImGuiCol_WindowBg] = rgb(161, 88, 44);
        c[ImGuiCol_ChildBg] = rgb(122, 62, 28);
        c[ImGuiCol_PopupBg] = rgb(140, 72, 34);
        c[ImGuiCol_Border] = rgb(66, 32, 12);
        c[ImGuiCol_Separator] = rgb(96, 48, 20);
        // Text fields and checkboxes: GD's translucent dark boxes.
        c[ImGuiCol_FrameBg] = rgb(0, 0, 0, .3f);
        c[ImGuiCol_FrameBgHovered] = rgb(0, 0, 0, .4f);
        c[ImGuiCol_FrameBgActive] = rgb(0, 0, 0, .5f);
        c[ImGuiCol_CheckMark] = rgb(120, 255, 60);
        c[ImGuiCol_Button] = rgb(75, 180, 40);
        c[ImGuiCol_ButtonHovered] = rgb(100, 205, 55);
        c[ImGuiCol_ButtonActive] = rgb(55, 145, 30);
        c[ImGuiCol_Header] = rgb(200, 120, 50);
        c[ImGuiCol_HeaderHovered] = rgb(225, 145, 60);
        c[ImGuiCol_HeaderActive] = rgb(240, 165, 70);
        c[ImGuiCol_Tab] = rgb(112, 56, 24);
        c[ImGuiCol_TabHovered] = rgb(232, 150, 50);
        c[ImGuiCol_TabSelected] = rgb(214, 128, 38);
        c[ImGuiCol_TabSelectedOverline] = rgb(255, 222, 90);
        c[ImGuiCol_TabDimmed] = c[ImGuiCol_Tab];
        c[ImGuiCol_TabDimmedSelected] = c[ImGuiCol_TabSelected];
        c[ImGuiCol_TabDimmedSelectedOverline] = c[ImGuiCol_TabSelectedOverline];
        c[ImGuiCol_ScrollbarBg] = rgb(0, 0, 0, .15f);
        c[ImGuiCol_ScrollbarGrab] = rgb(96, 48, 20);
        c[ImGuiCol_ScrollbarGrabHovered] = rgb(120, 62, 28);
        c[ImGuiCol_ScrollbarGrabActive] = rgb(140, 72, 34);
        c[ImGuiCol_ResizeGrip] = rgb(66, 32, 12, .5f);
        c[ImGuiCol_ResizeGripHovered] = rgb(66, 32, 12, .8f);
        c[ImGuiCol_ResizeGripActive] = rgb(66, 32, 12);
    }
}

void gd_style::load() {
    addFont(BODY_FONT, BODY_SIZE);
    titleFont = addFont(TITLE_FONT, TITLE_SIZE);
    applyColors();
}

// GD's gold font: orange below, yellow above, dark brown rim.
void gd_style::title(char const* text) {
    ImGui::PushFont(titleFont, TITLE_SIZE);
    auto size = ImGui::CalcTextSize(text);
    ImGui::SetCursorPosX((ImGui::GetWindowWidth() - size.x) / 2);
    auto pos = ImGui::GetCursorScreenPos();
    auto* draw = ImGui::GetWindowDrawList();
    outline(draw, pos, color(70, 35, 0), text, nullptr, 2);
    draw->AddText(pos, color(255, 160, 20), text);
    draw->PushClipRect(pos, {pos.x + size.x, pos.y + size.y * .55f}, true);
    draw->AddText(pos, color(255, 235, 90), text);
    draw->PopClipRect();
    ImGui::Dummy(size);
    ImGui::PopFont();
}

bool gd_style::button(char const* label, ImVec2 size, Tint tint) {
    auto const& style = ImGui::GetStyle();
    auto text = ImGui::CalcTextSize(label, nullptr, true);
    if (size.x == 0) {
        size.x = text.x + style.FramePadding.x * 2 + 16;
    }
    if (size.y == 0) {
        size.y = ImGui::GetFrameHeight();
    }
    bool red = tint == Tint::Red;
    ImGui::PushStyleColor(ImGuiCol_Button, red ? rgb(200, 60, 45) : rgb(75, 180, 40));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, red ? rgb(225, 85, 65) : rgb(100, 205, 55));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, red ? rgb(160, 40, 30) : rgb(55, 145, 30));
    ImGui::PushStyleColor(ImGuiCol_Border, red ? rgb(80, 15, 10) : rgb(20, 70, 10));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.5f);
    ImGui::PushID(label);
    bool pressed = ImGui::Button("##gd", size);
    ImGui::PopID();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);

    auto min = ImGui::GetItemRectMin();
    auto max = ImGui::GetItemRectMax();
    ImVec2 pos{(min.x + max.x - text.x) / 2, (min.y + max.y - text.y) / 2};
    std::string_view shown(label);
    auto end = label + std::min(shown.find("##"), shown.size());
    auto* draw = ImGui::GetWindowDrawList();
    outline(draw, pos, color(0, 0, 0), label, end, 1.5f);
    draw->AddText(pos, color(255, 255, 255), label, end);
    return pressed;
}
