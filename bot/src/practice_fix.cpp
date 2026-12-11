#include "practice_fix.hpp"

practice_fix::Snapshot practice_fix::capture(PlayerObject* player) {
    Snapshot snapshot;
#define PLAIN_FIELD(name) snapshot.name = player->name;
#define CONTAINER_FIELD(name) snapshot.name = player->name;
#include "player_fields.inc"
#undef PLAIN_FIELD
#undef CONTAINER_FIELD
    return snapshot;
}

void practice_fix::apply(PlayerObject* player, Snapshot const& snapshot) {
#define PLAIN_FIELD(name) player->name = snapshot.name;
#define CONTAINER_FIELD(name) player->name = snapshot.name;
#include "player_fields.inc"
#undef PLAIN_FIELD
#undef CONTAINER_FIELD
}

bool practice_fix::sameMotion(PlayerObject* player, Snapshot const& snapshot) {
    auto const& p = *player;
    auto const& q = snapshot;
    return p.m_position == q.m_position && p.m_yVelocity == q.m_yVelocity && p.m_isOnGround == q.m_isOnGround &&
        p.m_isOnSlope == q.m_isOnSlope && p.m_isUpsideDown == q.m_isUpsideDown && p.m_vehicleSize == q.m_vehicleSize &&
        p.m_playerSpeed == q.m_playerSpeed && p.m_gravityMod == q.m_gravityMod && p.m_isDashing == q.m_isDashing &&
        p.m_isSideways == q.m_isSideways && p.m_isGoingLeft == q.m_isGoingLeft && p.m_jumpBuffered == q.m_jumpBuffered &&
        p.m_stateJumpBuffered == q.m_stateJumpBuffered && p.m_isShip == q.m_isShip && p.m_isBird == q.m_isBird &&
        p.m_isBall == q.m_isBall && p.m_isDart == q.m_isDart && p.m_isRobot == q.m_isRobot &&
        p.m_isSpider == q.m_isSpider && p.m_isSwing == q.m_isSwing;
}
