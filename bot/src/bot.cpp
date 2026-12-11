#include "bot.hpp"
#include "macro.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>

using namespace geode::prelude;
using bot::Mode;

namespace {
    struct State {
        Mode mode = Mode::Idle;
        macro::Macro macro;
        size_t next = 0;
        bool injecting = false;
        std::string status;
    };

    State s;

    bool isActive(GJBaseGameLayer* layer) {
        return s.mode != Mode::Idle && layer == PlayLayer::get();
    }

    PlayLayer* levelOrComplain() {
        auto* level = PlayLayer::get();
        if (!level) {
            s.status = "Сначала зайди в уровень.";
        } else if (level->m_isPracticeMode) {
            s.status = "Выключи режим практики: бот работает только в обычном.";
            return nullptr;
        }
        return level;
    }
}

Mode bot::mode() {
    return s.mode;
}

std::string const& bot::status() {
    return s.status;
}

void bot::setStatus(std::string text) {
    s.status = std::move(text);
}

void bot::record() {
    auto* level = levelOrComplain();
    if (!level) {
        return;
    }
    s.macro = {.seed = macro::SEED};
    s.mode = Mode::Recording;
    s.status = "Запись: пройди уровень до конца. Смерть начинает запись заново.";
    level->resetLevelFromStart();
}

void bot::play() {
    auto* level = levelOrComplain();
    if (!level) {
        return;
    }
    auto loaded = macro::load(level->m_level);
    if (!loaded) {
        s.status = loaded.unwrapErr();
        return;
    }
    s.macro = std::move(loaded).unwrap();
    s.mode = Mode::Playing;
    s.status = fmt::format("Воспроизведение: {} нажатий.", s.macro.inputs.size());
    level->resetLevelFromStart();
}

void bot::stop() {
    s.mode = Mode::Idle;
    s.status = "Остановлено.";
}

class $modify(BotBaseLayer, GJBaseGameLayer) {
    void handleButton(bool down, int button, bool isPlayer1) {
        if (!isActive(this)) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            return;
        }
        if (s.mode == Mode::Playing && !s.injecting) {
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
        if (s.mode == Mode::Recording) {
            s.macro.inputs.push_back({m_gameState.m_currentProgress, button, !isPlayer1, down});
        }
    }

    // Inputs are recorded inside this call, so replaying them here lands on the same tick.
    void processQueuedButtons(float dt, bool clearInputQueue) {
        if (isActive(this)) {
            // Clicks between ticks depend on frame timing and would not replay exactly.
            m_clickBetweenSteps = false;
            if (s.mode == Mode::Playing) {
                s.injecting = true;
                auto const& inputs = s.macro.inputs;
                while (s.next < inputs.size() && inputs[s.next].frame <= m_gameState.m_currentProgress) {
                    auto const& input = inputs[s.next++];
                    this->handleButton(input.down, input.button, !input.player2);
                }
                s.injecting = false;
            }
        }
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
    }
};

class $modify(BotPlayLayer, PlayLayer) {
    void resetLevel() {
        if (s.mode != Mode::Idle) {
            GameToolbox::fast_srand(s.macro.seed);
        }
        PlayLayer::resetLevel();
        if (s.mode == Mode::Recording) {
            s.macro.inputs.clear();
        }
        s.next = 0;
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        if (s.mode == Mode::Recording) {
            auto saved = macro::save(m_level, s.macro);
            s.status = saved ? fmt::format("Макрос сохранён: {} нажатий.", s.macro.inputs.size()) : saved.unwrapErr();
        } else if (s.mode == Mode::Playing) {
            s.status = "Макрос прошёл уровень.";
            log::info("playback completed the level");
        }
        s.mode = Mode::Idle;
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        PlayLayer::destroyPlayer(player, object);
        // GD "kills" the player with an anticheat spike on start; that is not a real death.
        if (s.mode == Mode::Playing && object != m_anticheatSpike && m_playerDied) {
            s.mode = Mode::Idle;
            s.status = fmt::format("Макрос разбился на {}%.", static_cast<int>(getCurrentPercent()));
            log::info("playback died at {}%", getCurrentPercent());
        }
    }

    void onQuit() {
        s.mode = Mode::Idle;
        PlayLayer::onQuit();
    }
};
