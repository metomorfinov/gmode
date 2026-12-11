#pragma once

#include <string>

namespace bot {
    enum class Mode { Idle, Recording, Playing };

    Mode mode();
    std::string const& status();
    void setStatus(std::string text);

    // Both restart the current level from the start; they only report a status outside a level.
    void record();
    void play();
    void stop();
}
