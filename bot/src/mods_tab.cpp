#include "mods_tab.hpp"
#include "catalog.hpp"
#include "gd_style.hpp"
#include "net.hpp"

#include <Geode/Geode.hpp>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <optional>
#include <unordered_map>

using namespace geode::prelude;

namespace {
    enum class Installed { No, Yes, Outdated };

    struct State {
        std::string query;
        catalog::Sort sort = catalog::Sort::Downloads;
        uint32_t page = 1;
        std::optional<catalog::Page> catalog;
        std::unordered_map<std::string, Installed> installed;
        std::string route;
        std::string error;
        std::string status;
        bool loading = false;
        bool installing = false;
        bool needsRestart = false;
        async::TaskHolder<Result<catalog::Page>> searchTask;
        async::TaskHolder<Result<std::vector<std::string>>> installTask;
    };

    State& state() {
        static State s;
        return s;
    }

    // Hashing installed files is slow enough to do once per page, not every frame.
    void refreshInstalled() {
        auto& s = state();
        s.installed.clear();
        if (!s.catalog) {
            return;
        }
        for (auto const& mod : s.catalog->mods) {
            auto const& v = mod.latest;
            s.installed[v.id] = !catalog::isInstalled(v.id) ? Installed::No
                : catalog::isOutdated(v) ? Installed::Outdated
                : Installed::Yes;
        }
    }

    void load() {
        auto& s = state();
        s.loading = true;
        s.route = net::route();
        s.searchTask.spawn(catalog::search(s.query, s.sort, s.page), [](Result<catalog::Page> res) {
            auto& s = state();
            s.loading = false;
            if (!res) {
                s.error = res.unwrapErr();
                return;
            }
            s.error.clear();
            s.catalog = std::move(res).unwrap();
            refreshInstalled();
        });
    }

    void install(std::string const& id) {
        auto& s = state();
        s.installing = true;
        s.status = fmt::format("Устанавливаю {}...", id);
        s.installTask.spawn(catalog::install(id), [](Result<std::vector<std::string>> res) {
            auto& s = state();
            s.installing = false;
            if (res) {
                s.status = fmt::format("Установлено: {}", utils::string::join(res.unwrap(), ", "));
                s.needsRestart = true;
            } else {
                s.status = fmt::format("Ошибка: {}", res.unwrapErr());
            }
            refreshInstalled();
        });
    }

    bool toolbar() {
        auto& s = state();
        bool reload = false;
        ImGui::SetNextItemWidth(260);
        reload |= ImGui::InputTextWithHint("##query", "Поиск модов", &s.query, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        reload |= gd_style::button("Найти");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160);
        constexpr const char* sorts[] = {"Популярные", "Обновлённые", "Новые"};
        int sort = static_cast<int>(s.sort);
        if (ImGui::Combo("##sort", &sort, sorts, IM_ARRAYSIZE(sorts))) {
            s.sort = static_cast<catalog::Sort>(sort);
            reload = true;
        }
        if (s.loading) {
            ImGui::SameLine();
            ImGui::TextDisabled("загрузка...");
        }
        return reload;
    }

    void messages() {
        auto& s = state();
        ImGui::TextDisabled("Сеть: %s", s.route.c_str());
        if (!s.error.empty()) {
            ImGui::TextColored({1.f, .45f, .45f, 1.f}, "%s", s.error.c_str());
        }
        if (!s.status.empty()) {
            ImGui::TextWrapped("%s", s.status.c_str());
        }
        if (s.needsRestart) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored({.45f, 1.f, .45f, 1.f}, "Новые моды заработают после перезапуска игры.");
            ImGui::SameLine();
            if (gd_style::button("Перезапустить")) {
                game::restart(true);
            }
        }
    }

    bool pagination() {
        auto& s = state();
        auto pages = std::max<uint32_t>(1, (s.catalog->count + catalog::PER_PAGE - 1) / catalog::PER_PAGE);
        bool changed = false;
        ImGui::BeginDisabled(s.page <= 1);
        if (gd_style::button("<", {40, 0})) {
            --s.page;
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%u / %u, всего %u", s.page, pages, s.catalog->count);
        ImGui::SameLine();
        ImGui::BeginDisabled(s.page >= pages);
        if (gd_style::button(">", {40, 0})) {
            ++s.page;
            changed = true;
        }
        ImGui::EndDisabled();
        return changed;
    }

    void modRow(catalog::Entry const& mod) {
        auto& s = state();
        auto const& v = mod.latest;
        ImGui::PushID(v.id.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(v.name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("v%s", v.version.c_str());
        ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorStartPos().x - 120);
        auto status = s.installed.contains(v.id) ? s.installed[v.id] : Installed::No;
        if (status == Installed::Yes) {
            ImGui::TextDisabled("Установлен");
        } else {
            ImGui::BeginDisabled(s.installing);
            if (gd_style::button(status == Installed::Outdated ? "Обновить" : "Установить", {120, 0})) {
                install(v.id);
            }
            ImGui::EndDisabled();
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s · %llu скачиваний", mod.developers.c_str(), static_cast<unsigned long long>(mod.downloads));
        ImGui::PopStyleColor();
        ImGui::TextWrapped("%s", v.description.c_str());
        ImGui::Separator();
        ImGui::PopID();
    }
}

void mods_tab::draw() {
    auto& s = state();
    if (!s.catalog && !s.loading && s.error.empty()) {
        load();
    }
    if (toolbar()) {
        s.page = 1;
        load();
    }
    messages();
    if (!s.catalog) {
        return;
    }
    if (pagination()) {
        load();
    }
    ImGui::Separator();
    ImGui::BeginChild("mods");
    for (auto const& mod : s.catalog->mods) {
        modRow(mod);
    }
    ImGui::EndChild();
}
