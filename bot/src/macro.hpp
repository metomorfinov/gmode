#pragma once

#include <Geode/Result.hpp>

#include <cstdint>
#include <vector>

class GJGameLevel;

namespace macro {
    // Random triggers repeat between attempts only with the same seed.
    inline constexpr uint64_t SEED = 1;

    // `frame` is GJGameState::m_currentProgress, which counts 480 per second since 2.208.
    struct Input {
        uint32_t frame = 0;
        int button = 1;
        bool player2 = false;
        bool down = false;
    };

    struct Macro {
        std::vector<Input> inputs;
        uint64_t seed = 0;
    };

    geode::Result<> save(GJGameLevel* level, Macro const& macro);
    geode::Result<Macro> load(GJGameLevel* level);
    bool exists(GJGameLevel* level);
}
