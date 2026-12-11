#include "bot_tab.hpp"
#include "bot.hpp"
#include "gd_style.hpp"
#include "macro.hpp"
#include "solver.hpp"

#include <Geode/Geode.hpp>
#include <imgui.h>

using namespace geode::prelude;

namespace {
    solver::Options options;
}

void bot_tab::draw() {
    auto* level = PlayLayer::get();
    if (level) {
        ImGui::Text("Уровень: %s", std::string(level->m_level->m_levelName).c_str());
        ImGui::TextDisabled(macro::exists(level->m_level) ? "Макрос записан" : "Макроса пока нет");
    } else {
        ImGui::TextWrapped("Зайди в уровень, чтобы бот прошёл его сам или записал твой макрос.");
    }
    ImGui::Spacing();

    if (bot::mode() == bot::Mode::Idle && !solver::active()) {
        ImGui::Checkbox("Собирать все монетки", &options.coins);
        ImGui::Checkbox("Не пропускать порталы", &options.portals);
        ImGui::BeginDisabled(!level);
        if (gd_style::button("Пройти сам", {160, gd_style::BIG_HEIGHT})) {
            solver::start(options);
        }
        ImGui::SameLine();
        if (gd_style::button("Записать", {160, gd_style::BIG_HEIGHT})) {
            bot::record();
        }
        ImGui::SameLine();
        if (gd_style::button("Воспроизвести", {160, gd_style::BIG_HEIGHT})) {
            bot::play();
        }
        ImGui::EndDisabled();
    } else if (gd_style::button("Стоп", {160, gd_style::BIG_HEIGHT}, gd_style::Tint::Red)) {
        solver::stop();
        bot::stop();
    }

    if (!bot::status().empty()) {
        ImGui::Spacing();
        ImGui::TextWrapped("%s", bot::status().c_str());
    }
}
