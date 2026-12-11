#pragma once

#include <Geode/binding/PlayerObject.hpp>

// A practice respawn restores only part of PlayerObject, so inputs found after a respawn could
// fail in a run from the start. A snapshot taken with the checkpoint restores the rest.
namespace practice_fix {
    struct Snapshot {
#define PLAIN_FIELD(name) decltype(PlayerObject::name) name;
#define CONTAINER_FIELD(name) decltype(PlayerObject::name) name;
#include "player_fields.inc"
#undef PLAIN_FIELD
#undef CONTAINER_FIELD
    };

    Snapshot capture(PlayerObject* player);
    void apply(PlayerObject* player, Snapshot const& snapshot);
    // Whether the player moves on exactly as it did when the snapshot was taken.
    bool sameMotion(PlayerObject* player, Snapshot const& snapshot);
}
