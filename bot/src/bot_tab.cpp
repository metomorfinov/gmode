#include "bot_tab.hpp"
#include "bot.hpp"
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
        if (ImGui::Button("Пройти сам", {140, 0})) {
            solver::start(options);
        }
        ImGui::SameLine();
        if (ImGui::Button("Записать", {140, 0})) {
            bot::record();
        }
        ImGui::SameLine();
        if (ImGui::Button("Воспроизвести", {140, 0})) {
            bot::play();
        }
        ImGui::EndDisabled();
    } else if (ImGui::Button("Стоп", {140, 0})) {
        solver::stop();
        bot::stop();
    }

    if (!bot::status().empty()) {
        ImGui::Spacing();
        ImGui::TextWrapped("%s", bot::status().c_str());
    }
}
