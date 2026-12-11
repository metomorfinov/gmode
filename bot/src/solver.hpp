#pragma once

// Finds inputs that beat the current level by itself, exploring from practice checkpoints.
// The result is saved as a macro and played back from the start.
namespace solver {
    struct Options {
        // Only a run that collects every coin of the level counts.
        bool coins = false;
        // Flying past a game mode, gravity, size or dual portal counts as a death.
        bool portals = true;
    };

    bool active();
    void start(Options options);
    void stop();
}
