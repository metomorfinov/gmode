#include "solver.hpp"
#include "bot.hpp"
#include "macro.hpp"
#include "practice_fix.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <random>
#include <unordered_map>

using namespace geode::prelude;
using Clock = std::chrono::steady_clock;

// Go-Explore: an archive of reached cells (stretch of the level, height, game mode), each with a
// practice checkpoint. Every attempt restarts from a promising cell and explores with random inputs.
namespace {
    // The hold state may change every DECISION units of m_currentProgress (two physics ticks).
    constexpr unsigned DECISION = 4;
    constexpr size_t CELL_DECISIONS = 8;
    constexpr float CELL_HEIGHT = 15;
    constexpr double RISING = 1;
    // Each exploration gets its own chances per decision to press and to release, picked from these:
    // a quick press with a rare release holds through dash orbs and long ship climbs, frequent
    // switches spam waves.
    constexpr std::array<double, 4> SWITCH_CHANCES{0.01, 0.03, 0.1, 0.3};
    // An exploration that finds no new cell for this many decisions is abandoned.
    constexpr size_t IDLE_LIMIT = 60;
    // A cell this many decisions behind the furthest one is e times less likely to be picked.
    constexpr double PICK_FALLOFF = 60;
    // After STUCK_PATIENCE attempts without getting further, each kind of player state (game mode, size,
    // gravity, dual) reached within STUCK_HORIZON decisions of the furthest point gets its own frontier:
    // the way on may need another portal taken earlier.
    constexpr int STUCK_PATIENCE = 2000;
    constexpr size_t STUCK_HORIZON = 2000;
    constexpr int KINDS = 1 << 10;
    // A cell this far behind its frontier is practically never picked again. Its checkpoint (half a megabyte
    // on big levels) is freed unless the cell lies on the way to a cell still in play, which polishing replays.
    constexpr size_t FORGET_BEHIND = STUCK_HORIZON + 10 * static_cast<size_t>(PICK_FALLOFF);
    constexpr size_t FORGET_STEP = 250;
    // With coins on, each collected coin makes a cell this many times more likely to be picked.
    constexpr double COIN_BONUS = 10;
    constexpr int MAX_COINS = 3;
    // Cells up to this far before the next missing coin and at its height get picked up to
    // 1 + COIN_PULL times more often, so the search heads for secret paths.
    constexpr float COIN_LOOKAHEAD = 900;
    constexpr double COIN_PULL = 20;
    // After the search, input pairs are removed while the run still converges back to the found path
    // within this many progress units (two seconds), for at most this long.
    constexpr unsigned POLISH_HORIZON = 960;
    constexpr auto POLISH_TIME = std::chrono::seconds(45);
    // A polished run that fails from the start gets the last removal before the failure put back,
    // up to this many times, before the found inputs are kept instead.
    constexpr int VERIFY_REPAIRS = 20;
    // Simulation time per rendered frame; the rest keeps the game and the menu responsive.
    constexpr auto FRAME_BUDGET = std::chrono::milliseconds(12);
    constexpr float TICK = 1.f / 240.f;

    // Portals that overlap in x are alternative routes: touching any one of them passes the gate.
    // A gate is proven once a run that passed it lives on GATE_PROOF units further. Until then,
    // GATE_PATIENCE misses drop it as decoration or a trap off the route.
    constexpr float GATE_PROOF = 900;
    constexpr int GATE_PATIENCE = 1000;

    struct Gate {
        float right;
        std::vector<GameObject*> portals;
        int misses = 0;
        bool proven = false;
        bool dropped = false;
    };

    // A reached state and the inputs from its parent (or the level start) up to it.
    struct Node {
        int parent;
        size_t decision;
        unsigned frame;
        uint64_t cell;
        std::vector<macro::Input> inputs;
    };

    struct Cell {
        int node;
        CheckpointObject* checkpoint;
        uint64_t rng;
        practice_fix::Snapshot player1;
        practice_fix::Snapshot player2;
        std::vector<GameObject*> coins;
        int kind;
        bool held;
        size_t nextGate;
        cocos2d::CCPoint position;
        int visits = 0;

        int coinCount() const {
            return std::min(static_cast<int>(coins.size()), MAX_COINS);
        }
    };

    enum class Phase { Search, Polish, Verify };

    // A checkpoint on the found path. It stops being valid once a removed input changes the path before it.
    struct Anchor {
        unsigned frame;
        Cell const* cell;
        bool valid = true;
    };

    struct State {
        bool active = false;
        Phase phase = Phase::Search;
        bool coins = false;
        int requiredCoins = 0;
        std::vector<GameObject*> coinObjects;
        bool portals = false;
        std::vector<Gate> gates;
        std::vector<Node> nodes;
        std::unordered_map<uint64_t, Cell> cells;
        // Furthest decision reached with each number of coins, and the attempt that last moved one.
        std::array<size_t, MAX_COINS + 1> furthest{};
        int advancedAt = 0;
        // Furthest decision at the last forgetOldCells.
        size_t forgottenAt = 0;
        // Furthest decision per kind of player state and number of coins.
        std::vector<size_t> kindFurthest = std::vector<size_t>(KINDS * (MAX_COINS + 1));
        // The running exploration: started at node `parent` (-1 is the level start) at decision `base`.
        int parent = -1;
        size_t base = 0;
        // Recorded the way bot::record does, so the playback presses on exactly the same frames.
        std::vector<macro::Input> inputs;
        // Coins picked up on the way here. Counted by the solver itself: GD keeps secret coins
        // out of m_collectedItems.
        std::vector<GameObject*> pickedCoins;
        size_t nextGate = 0;
        double pressChance = 0;
        double releaseChance = 0;
        size_t idle = 0;
        bool want = false;
        bool held = false;
        size_t lastDecision = SIZE_MAX;
        // Polish and verify: `found` is the search result, `polished` the accepted inputs so far,
        // `replay` the inputs injected now. Polish tests removing polished[pair] and polished[pair + 1].
        std::vector<macro::Input> found;
        std::vector<macro::Input> polished;
        std::vector<macro::Input> replay;
        std::vector<Anchor> anchors;
        // Accepted removals, in order, and how many of them the verify run has put back.
        std::vector<std::array<macro::Input, 2>> removed;
        int repairs = 0;
        size_t pair = 0;
        size_t next = 0;
        size_t nextAnchor = 0;
        Clock::time_point polishDeadline;
        double searchSeconds = 0;
        bool injecting = false;
        bool died = false;
        bool finished = false;
        int attempts = 0;
        int best = 0;
        uint64_t ticks = 0;
        std::mt19937_64 random{1};
        float musicVolume = 0;
        float sfxVolume = 0;
        Clock::time_point started;
    };

    State s;

    bool isSearching(GJBaseGameLayer* layer) {
        return s.active && layer == PlayLayer::get();
    }

    size_t decisionAt(GJBaseGameLayer* layer) {
        return layer->m_gameState.m_currentProgress / DECISION;
    }

    void mix(uint64_t& hash, int64_t value) {
        hash = (hash ^ static_cast<uint64_t>(value)) * 0x9e3779b97f4a7c15;
        hash ^= hash >> 29;
    }

    int collectedCoins() {
        return std::min(static_cast<int>(s.pickedCoins.size()), MAX_COINS);
    }

    void findCoins(GJBaseGameLayer* layer) {
        s.coinObjects.clear();
        for (auto* object : CCArrayExt<GameObject*>(layer->m_objects)) {
            auto type = object->getType();
            if (type == GameObjectType::SecretCoin || type == GameObjectType::UserCoin) {
                s.coinObjects.push_back(object);
            }
        }
    }

    // GD picks up coins and enters portals when a player's rect touches them.
    bool touches(PlayLayer* layer, GameObject* object) {
        auto rect = object->getObjectRect();
        return layer->m_player1->getObjectRect().intersectsRect(rect) ||
            (layer->m_gameState.m_isDualMode && layer->m_player2->getObjectRect().intersectsRect(rect));
    }

    // The level only scrolls forward: a run that leaves more coins behind than the level has to spare
    // can no longer collect all of them and counts as a death.
    void checkCoins(PlayLayer* layer) {
        float x = layer->m_player1->getObjectRect().getMinX();
        int missed = 0;
        for (auto* coin : s.coinObjects) {
            if (std::find(s.pickedCoins.begin(), s.pickedCoins.end(), coin) != s.pickedCoins.end()) {
                continue;
            }
            // Triggers move coins in and toggle them on and off: a coin counts only if touched while enabled.
            if (!coin->m_isGroupDisabled && touches(layer, coin)) {
                s.pickedCoins.push_back(coin);
            } else {
                missed += coin->getObjectRect().getMaxX() < x;
            }
        }
        s.died |= missed > static_cast<int>(s.coinObjects.size()) - s.requiredCoins;
    }

    bool isRoutePortal(GameObjectType type) {
        switch (type) {
            case GameObjectType::InverseGravityPortal:
            case GameObjectType::NormalGravityPortal:
            case GameObjectType::GravityTogglePortal:
            case GameObjectType::CubePortal:
            case GameObjectType::ShipPortal:
            case GameObjectType::BallPortal:
            case GameObjectType::UfoPortal:
            case GameObjectType::WavePortal:
            case GameObjectType::RobotPortal:
            case GameObjectType::SpiderPortal:
            case GameObjectType::SwingPortal:
            case GameObjectType::RegularSizePortal:
            case GameObjectType::MiniSizePortal:
            case GameObjectType::DualPortal:
            case GameObjectType::SoloPortal:
                return true;
            default:
                return false;
        }
    }

    void findGates(PlayLayer* layer) {
        std::vector<GameObject*> portals;
        for (auto* object : CCArrayExt<GameObject*>(layer->m_objects)) {
            if (isRoutePortal(object->getType())) {
                portals.push_back(object);
            }
        }
        std::ranges::sort(portals, {}, [](GameObject* portal) { return portal->getObjectRect().getMinX(); });
        s.gates.clear();
        float start = layer->m_player1->getObjectRect().getMaxX();
        for (auto* portal : portals) {
            auto rect = portal->getObjectRect();
            if (rect.getMaxX() < start) {
                continue;
            }
            if (!s.gates.empty() && rect.getMinX() <= s.gates.back().right) {
                s.gates.back().right = std::max(s.gates.back().right, rect.getMaxX());
                s.gates.back().portals.push_back(portal);
            } else {
                s.gates.push_back({rect.getMaxX(), {portal}});
            }
        }
    }

    // Flying past a gate without touching any of its portals counts as a death.
    void checkGates(PlayLayer* layer) {
        float x = layer->m_player1->getObjectRect().getMinX();
        for (size_t i = s.nextGate; i-- > 0 && !s.gates[i].proven;) {
            s.gates[i].proven = !s.gates[i].dropped && x > s.gates[i].right + GATE_PROOF;
        }
        while (s.nextGate < s.gates.size()) {
            auto& gate = s.gates[s.nextGate];
            if (gate.dropped || std::ranges::any_of(gate.portals, [&](GameObject* portal) { return touches(layer, portal); })) {
                ++s.nextGate;
                continue;
            }
            if (x <= gate.right) {
                return;
            }
            s.died = true;
            if (!gate.proven && ++gate.misses >= GATE_PATIENCE) {
                gate.dropped = true;
                auto* portal = gate.portals.front();
                log::info("solver: dropped the portal gate at {:.0f}%: {} portals, type {} at y {:.0f}, player at y {:.0f}",
                    100 * gate.right / layer->m_levelLength, gate.portals.size(), static_cast<int>(portal->getType()),
                    portal->getPositionY(), layer->m_player1->m_position.y);
            }
            return;
        }
    }

    int kindOf(PlayLayer* layer, PlayerObject* p) {
        int kind = layer->m_gameState.m_isDualMode;
        for (bool flag : {p->m_isShip, p->m_isBird, p->m_isBall, p->m_isDart, p->m_isRobot, p->m_isSpider,
                          p->m_isSwing, p->m_isUpsideDown, p->m_vehicleSize < 1}) {
            kind = kind << 1 | flag;
        }
        return kind;
    }

    // Item counters the player changed (blocks hit, items picked up) can open paths and coins later on.
    uint64_t itemsHash(GJBaseGameLayer* layer) {
        uint64_t sum = 0;
        for (auto [id, value] : layer->m_effectManager->m_itemCountMap) {
            if (value != 0) {
                uint64_t item = 0;
                mix(item, id);
                mix(item, value);
                sum += item;
            }
        }
        return sum;
    }

    uint64_t cellKey(PlayLayer* layer, size_t decision, int coins) {
        uint64_t key = 0;
        mix(key, decision / CELL_DECISIONS);
        mix(key, coins);
        mix(key, s.held);
        mix(key, static_cast<int64_t>(itemsHash(layer)));
        for (auto* p : {layer->m_player1, layer->m_player2}) {
            mix(key, static_cast<int64_t>(std::floor(p->m_position.y / CELL_HEIGHT)));
            mix(key, kindOf(layer, p));
            // Rising and falling at the same height lead to different places: a jump over a spike to an orb
            // needs the rising one, and the cell keeps whichever came first.
            mix(key, (p->m_yVelocity > RISING) - (p->m_yVelocity < -RISING));
        }
        return key;
    }

    void setHeld(GJBaseGameLayer* layer, bool held) {
        if (held == s.held) {
            return;
        }
        s.injecting = true;
        layer->handleButton(held, 1, true);
        s.injecting = false;
        s.held = held;
    }

    void restoreVolume() {
        auto* engine = FMODAudioEngine::sharedEngine();
        engine->setBackgroundMusicVolume(s.musicVolume);
        engine->setEffectsVolume(s.sfxVolume);
    }

    void releaseCells() {
        for (auto& [key, cell] : s.cells) {
            if (cell.checkpoint) {
                cell.checkpoint->release();
            }
        }
        s.cells.clear();
    }

    double secondsSince(Clock::time_point start) {
        return std::chrono::duration<double>(Clock::now() - start).count();
    }

    // The nodes from the level start to the running exploration.
    std::vector<int> chain() {
        std::vector<int> nodes;
        for (int n = s.parent; n >= 0; n = s.nodes[n].parent) {
            nodes.push_back(n);
        }
        std::ranges::reverse(nodes);
        return nodes;
    }

    // Saves and plays `inputs`, or only cleans up without them.
    void finish(PlayLayer* layer, std::vector<macro::Input> const* inputs) {
        log::info("solver {}: {} attempts, {} cells, {} ticks in {:.1f}s", inputs ? "solved" : "stopped", s.attempts,
            s.cells.size(), s.ticks, secondsSince(s.started));
        s.active = false;
        releaseCells();
        layer->removeAllCheckpoints();
        restoreVolume();
        if (layer->m_isPracticeMode) {
            layer->togglePracticeMode(false);
        }
        if (!inputs) {
            return;
        }
        if (auto saved = macro::save(layer->m_level, {.inputs = *inputs, .seed = macro::SEED}); !saved) {
            bot::setStatus(saved.unwrapErr());
            return;
        }
        bot::play();
        bot::setStatus(fmt::format("Путь найден за {:.0f} с, попыток: {}. Бот проходит уровень.", s.searchSeconds, s.attempts));
    }

    void beginExploration(int parent, size_t base) {
        s.parent = parent;
        s.base = base;
        s.inputs.clear();
        s.idle = 0;
        s.want = false;
        std::uniform_int_distribution<size_t> chance(0, SWITCH_CHANCES.size() - 1);
        s.pressChance = SWITCH_CHANCES[chance(s.random)];
        s.releaseChance = SWITCH_CHANCES[chance(s.random)];
        s.died = false;
        s.finished = false;
        s.lastDecision = SIZE_MAX;
        ++s.attempts;
    }

    void restartFromStart(PlayLayer* layer) {
        setHeld(layer, false);
        GameToolbox::fast_srand(macro::SEED);
        layer->resetLevel();
        beginExploration(-1, 0);
        s.pickedCoins.clear();
        s.nextGate = 0;
    }

    double coinPull(Cell const& cell) {
        GameObject* next = nullptr;
        for (auto* coin : s.coinObjects) {
            bool missing = std::find(cell.coins.begin(), cell.coins.end(), coin) == cell.coins.end();
            if (missing && coin->getPositionX() > cell.position.x && (!next || coin->getPositionX() < next->getPositionX())) {
                next = coin;
            }
        }
        if (!next || next->getPositionX() - cell.position.x > COIN_LOOKAHEAD) {
            return 1;
        }
        return 1 + COIN_PULL * std::exp(-std::abs(next->getPositionY() - cell.position.y) / (3 * CELL_HEIGHT));
    }

    // Prefers cells near the furthest point, with more coins, and fresh over ones that keep dying.
    Cell* pick() {
        bool stuck = s.attempts - s.advancedAt > STUCK_PATIENCE;
        std::vector<Cell*> options;
        std::vector<double> weights;
        for (auto& [key, cell] : s.cells) {
            if (!cell.checkpoint) {
                continue;
            }
            size_t front = s.furthest[cell.coinCount()];
            if (size_t kindFront = s.kindFurthest[cell.kind * (MAX_COINS + 1) + cell.coinCount()];
                stuck && kindFront + STUCK_HORIZON >= front) {
                front = kindFront;
            }
            double behind = static_cast<double>(front - s.nodes[cell.node].decision);
            double weight = std::exp(-behind / PICK_FALLOFF) * std::pow(COIN_BONUS, cell.coinCount()) / (1 + cell.visits);
            options.push_back(&cell);
            weights.push_back(s.coins ? weight * coinPull(cell) : weight);
        }
        std::discrete_distribution<size_t> distribution(weights.begin(), weights.end());
        return options[distribution(s.random)];
    }

    void respawnAt(PlayLayer* layer, Cell const& cell) {
        setHeld(layer, false);
        // The checkpoint array stays empty except during the respawn: storeCheckpoint and
        // removeCheckpoint expect it in creation order and crash otherwise.
        auto* array = layer->m_checkpointArray;
        array->addObject(cell.checkpoint);
        layer->resetLevel();
        array->removeObject(cell.checkpoint);
        GameToolbox::fast_srand(cell.rng);
        practice_fix::apply(layer->m_player1, cell.player1);
        practice_fix::apply(layer->m_player2, cell.player2);
        beginExploration(cell.node, s.nodes[cell.node].decision);
        // The snapshot already holds the button in PlayerObject; pressing again would be a new click,
        // and the release queued before the respawn must not reach the restored player.
        layer->m_queuedButtons.clear();
        s.held = s.want = cell.held;
        s.pickedCoins = cell.coins;
        s.nextGate = cell.nextGate;
    }

    void restart(PlayLayer* layer) {
        if (s.cells.empty()) {
            restartFromStart(layer);
            return;
        }
        auto* cell = pick();
        ++cell->visits;
        respawnAt(layer, *cell);
    }

    void forgetOldCells() {
        std::vector<bool> keep(s.nodes.size());
        for (auto& [key, cell] : s.cells) {
            if (!cell.checkpoint || s.nodes[cell.node].decision + FORGET_BEHIND < s.furthest[cell.coinCount()]) {
                continue;
            }
            for (int n = cell.node; n >= 0 && !keep[n]; n = s.nodes[n].parent) {
                keep[n] = true;
            }
        }
        for (auto& [key, cell] : s.cells) {
            if (cell.checkpoint && !keep[cell.node]) {
                cell.checkpoint->release();
                cell.checkpoint = nullptr;
            }
        }
    }

    // Cells are taken while holding too, so long holds (dash orbs) can be found in pieces.
    void addCell(PlayLayer* layer, uint64_t key, size_t k, int coins) {
        auto* checkpoint = layer->createCheckpoint();
        checkpoint->retain();
        s.nodes.push_back({s.parent, k, layer->m_gameState.m_currentProgress, key, std::move(s.inputs)});
        s.parent = static_cast<int>(s.nodes.size() - 1);
        s.base = k;
        s.inputs.clear();
        s.idle = 0;
        if (k > s.furthest[coins]) {
            s.furthest[coins] = k;
            s.advancedAt = s.attempts;
        }
        int kind = kindOf(layer, layer->m_player1);
        auto& kindFront = s.kindFurthest[kind * (MAX_COINS + 1) + coins];
        kindFront = std::max(kindFront, k);
        s.cells.emplace(key, Cell{s.parent, checkpoint, GameToolbox::getfast_srand(),
            practice_fix::capture(layer->m_player1), practice_fix::capture(layer->m_player2), s.pickedCoins, kind,
            s.held, s.nextGate, layer->m_player1->m_position});
        if (k >= s.forgottenAt + FORGET_STEP) {
            s.forgottenAt = k;
            forgetOldCells();
        }
    }

    // Runs between physics steps. Returns false if it abandoned the exploration instead.
    bool atBoundary(PlayLayer* layer) {
        size_t k = decisionAt(layer);
        if (k == s.lastDecision) {
            return true;
        }
        s.lastDecision = k;
        if (k > s.base) {
            int coins = s.coins ? collectedCoins() : 0;
            auto key = cellKey(layer, k, coins);
            if (!s.cells.contains(key)) {
                addCell(layer, key, k, coins);
            } else if (++s.idle > IDLE_LIMIT) {
                restart(layer);
                return false;
            }
        }
        if (std::bernoulli_distribution(s.want ? s.releaseChance : s.pressChance)(s.random)) {
            s.want = !s.want;
        }
        return true;
    }

    bool hasAllCoins() {
        return !s.coins || collectedCoins() >= s.requiredCoins;
    }

    bool sameCoins(std::vector<GameObject*> const& coins) {
        return s.pickedCoins.size() == coins.size() &&
            std::ranges::all_of(coins, [](GameObject* coin) { return std::ranges::find(s.pickedCoins, coin) != s.pickedCoins.end(); });
    }

    // Replays `inputs` from the latest valid anchor at or before `frame`.
    void replayFrom(PlayLayer* layer, std::vector<macro::Input> inputs, unsigned frame) {
        auto anchor = std::ranges::find_if(s.anchors.rbegin(), s.anchors.rend(),
            [&](Anchor const& a) { return a.valid && a.cell->checkpoint && a.frame <= frame; });
        unsigned from = 0;
        if (anchor == s.anchors.rend()) {
            restartFromStart(layer);
        } else {
            respawnAt(layer, *anchor->cell);
            from = anchor->frame;
        }
        s.replay = std::move(inputs);
        s.next = std::ranges::lower_bound(s.replay, from, {}, &macro::Input::frame) - s.replay.begin();
    }

    void beginTrial(PlayLayer* layer) {
        if (s.pair + 1 >= s.polished.size() || Clock::now() > s.polishDeadline) {
            log::info("solver polish removed {} of {} inputs", s.found.size() - s.polished.size(), s.found.size());
            s.phase = Phase::Verify;
            replayFrom(layer, s.polished, 0);
            return;
        }
        auto first = s.polished.begin() + static_cast<ptrdiff_t>(s.pair);
        std::vector<macro::Input> trial(s.polished.begin(), first);
        trial.insert(trial.end(), first + 2, s.polished.end());
        unsigned changedUntil = (first + 1)->frame;
        replayFrom(layer, std::move(trial), first->frame);
        s.nextAnchor = std::ranges::upper_bound(s.anchors, changedUntil, {}, &Anchor::frame) - s.anchors.begin();
    }

    void rejectTrial(PlayLayer* layer) {
        ++s.pair;
        beginTrial(layer);
    }

    // The trial matches the found path again from `until` on, so anchors in between no longer hold.
    void acceptTrial(PlayLayer* layer, unsigned until) {
        unsigned changed = s.polished[s.pair].frame;
        for (auto& anchor : s.anchors) {
            anchor.valid &= anchor.frame <= changed || anchor.frame >= until;
        }
        s.removed.push_back({s.polished[s.pair], s.polished[s.pair + 1]});
        s.polished = std::move(s.replay);
        beginTrial(layer);
    }

    // The polished run failed at `frame`: puts back the last removal before it. False if there is none left.
    bool repair(unsigned frame) {
        auto culprit = std::ranges::max_element(s.removed, {}, [&](auto const& pair) {
            return pair[0].frame < frame ? static_cast<int64_t>(pair[0].frame) : -1;
        });
        if (culprit == s.removed.end() || (*culprit)[0].frame >= frame || ++s.repairs > VERIFY_REPAIRS) {
            return false;
        }
        for (auto const& input : *culprit) {
            s.polished.insert(std::ranges::lower_bound(s.polished, input.frame, {}, &macro::Input::frame), input);
        }
        s.removed.erase(culprit);
        return true;
    }

    bool converged(PlayLayer* layer, Cell const& cell) {
        return s.held == cell.held && practice_fix::sameMotion(layer->m_player1, cell.player1) &&
            (!layer->m_gameState.m_isDualMode || practice_fix::sameMotion(layer->m_player2, cell.player2)) &&
            sameCoins(cell.coins) && s.nextGate == cell.nextGate;
    }

    // Runs between physics steps while polishing. Returns false if it ended the trial instead.
    bool polishBoundary(PlayLayer* layer) {
        unsigned frame = layer->m_gameState.m_currentProgress;
        while (s.nextAnchor < s.anchors.size() && s.anchors[s.nextAnchor].frame < frame) {
            ++s.nextAnchor;
        }
        if (s.nextAnchor < s.anchors.size()) {
            auto const& anchor = s.anchors[s.nextAnchor];
            if (anchor.frame == frame && anchor.valid && converged(layer, *anchor.cell)) {
                acceptTrial(layer, frame);
                return false;
            }
        }
        if (frame > s.polished[s.pair + 1].frame + POLISH_HORIZON) {
            rejectTrial(layer);
            return false;
        }
        return true;
    }

    void startPolish(PlayLayer* layer) {
        s.searchSeconds = secondsSince(s.started);
        for (int n : chain()) {
            auto const& node = s.nodes[n];
            s.found.insert(s.found.end(), node.inputs.begin(), node.inputs.end());
            s.anchors.push_back({node.frame, &s.cells.at(node.cell)});
        }
        s.found.insert(s.found.end(), s.inputs.begin(), s.inputs.end());
        s.polished = s.found;
        s.phase = Phase::Polish;
        s.polishDeadline = Clock::now() + POLISH_TIME;
        beginTrial(layer);
    }

    // A death, the level end or a gate missed.
    void endRun(PlayLayer* layer) {
        bool success = s.finished && !s.died && hasAllCoins();
        switch (s.phase) {
            case Phase::Search:
                if (success) {
                    startPolish(layer);
                } else {
                    restart(layer);
                }
                break;
            case Phase::Polish:
                if (success) {
                    acceptTrial(layer, UINT_MAX);
                } else {
                    rejectTrial(layer);
                }
                break;
            case Phase::Verify:
                if (success) {
                    finish(layer, &s.polished);
                } else if (unsigned frame = layer->m_gameState.m_currentProgress; repair(frame)) {
                    log::info("solver: polished inputs failed at {:.0f}%, putting one removal back", layer->getCurrentPercent());
                    replayFrom(layer, s.polished, 0);
                } else {
                    log::info("solver: polished inputs failed from the start, keeping the found ones");
                    finish(layer, &s.found);
                }
                break;
        }
    }

    void report(PlayLayer* layer) {
        int percent = static_cast<int>(layer->getCurrentPercent());
        if (s.phase == Phase::Polish) {
            bot::setStatus(fmt::format("Путь найден за {:.0f} с. Убираю лишние нажатия: {}/{}", s.searchSeconds, s.pair,
                s.polished.size()));
            return;
        }
        if (s.phase == Phase::Verify) {
            bot::setStatus(fmt::format("Проверяю путь с начала: {}%", percent));
            return;
        }
        if (percent / 10 > s.best / 10) {
            log::info("solver reached {}% after {} attempts, {} cells", percent, s.attempts, s.cells.size());
        }
        s.best = std::max(s.best, percent);
        auto coins = s.coins ? fmt::format(", монет {}/{}", collectedCoins(), s.requiredCoins) : "";
        bot::setStatus(fmt::format("Ищу путь: {}% (лучший {}%){}, попыток: {}", percent, s.best, coins, s.attempts));
    }
}

bool solver::active() {
    return s.active;
}

void solver::start(Options options) {
    auto* layer = PlayLayer::get();
    if (!layer) {
        bot::setStatus("Сначала зайди в уровень.");
        return;
    }
    if (layer->m_isPlatformer) {
        bot::setStatus("Платформеры бот пока не проходит.");
        return;
    }
    bot::stop();
    if (auto* pause = CCScene::get()->getChildByType<PauseLayer>(0)) {
        pause->onResume(nullptr);
    }
    auto* engine = FMODAudioEngine::sharedEngine();
    int required = std::min(layer->m_level->m_coins, MAX_COINS);
    s = State{
        .active = true,
        .coins = options.coins && required > 0,
        .requiredCoins = required,
        .portals = options.portals,
        .musicVolume = engine->m_musicVolume,
        .sfxVolume = engine->m_sfxVolume,
        .started = Clock::now(),
    };
    findCoins(layer);
    s.requiredCoins = std::min(s.requiredCoins, static_cast<int>(s.coinObjects.size()));
    s.coins = s.coins && s.requiredCoins > 0;
    if (s.portals) {
        findGates(layer);
    }
    log::info("solver started on {} ({}): coins {} ({} of {} coin objects), {} portal gates",
        std::string(layer->m_level->m_levelName), layer->m_level->m_levelID.value(), s.coins, s.requiredCoins,
        s.coinObjects.size(), s.gates.size());
    engine->setBackgroundMusicVolume(0);
    engine->setEffectsVolume(0);
    if (!layer->m_isPracticeMode) {
        layer->togglePracticeMode(true);
    }
    layer->removeAllCheckpoints();
    restartFromStart(layer);
    bot::setStatus("Ищу путь…");
}

void solver::stop() {
    if (auto* layer = PlayLayer::get(); s.active && layer) {
        finish(layer, nullptr);
        bot::setStatus("Остановлено.");
    }
}

class $modify(SolverBaseLayer, GJBaseGameLayer) {

    void handleButton(bool down, int button, bool isPlayer1) {
        if (isSearching(this) && !s.injecting) {
            return;
        }
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void processQueuedButtons(float dt, bool clearInputQueue) {
        if (isSearching(this)) {
            m_clickBetweenSteps = false;
            if (s.phase != Phase::Search) {
                while (s.next < s.replay.size() && s.replay[s.next].frame <= m_gameState.m_currentProgress) {
                    setHeld(this, s.replay[s.next++].down);
                }
            } else if (s.want != s.held) {
                s.inputs.push_back({.frame = m_gameState.m_currentProgress, .down = s.want});
                setHeld(this, s.want);
            }
        }
        GJBaseGameLayer::processQueuedButtons(dt, clearInputQueue);
    }

    // Instead of one frame, simulate as many single ticks as fit into the frame budget.
    void update(float dt) {
        if (!isSearching(this)) {
            GJBaseGameLayer::update(dt);
            return;
        }
        auto* layer = PlayLayer::get();
        auto deadline = Clock::now() + FRAME_BUDGET;
        while (s.active && Clock::now() < deadline) {
            bool running = s.phase == Phase::Search ? atBoundary(layer)
                : s.phase == Phase::Polish ? polishBoundary(layer) : true;
            if (!running) {
                continue;
            }
            GJBaseGameLayer::update(TICK);
            ++s.ticks;
            if (s.coins) {
                checkCoins(layer);
            }
            if (s.portals) {
                checkGates(layer);
            }
            if (s.finished || s.died) {
                endRun(layer);
            }
        }
        if (s.active) {
            report(layer);
        }
    }
};

class $modify(SolverPlayLayer, PlayLayer) {
    // Deaths only end the exploration: no explosion and no respawn delay.
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        if (s.active && object != m_anticheatSpike) {
            s.died = true;
            return;
        }
        PlayLayer::destroyPlayer(player, object);
    }

    void playEndAnimationToPos(CCPoint position) {
        if (s.active) {
            s.finished = true;
            return;
        }
        PlayLayer::playEndAnimationToPos(position);
    }

    void levelComplete() {
        if (s.active) {
            s.finished = true;
            return;
        }
        PlayLayer::levelComplete();
    }

    // Practice auto-checkpoints would end up in the array and be respawned at.
    void storeCheckpoint(CheckpointObject* checkpoint) {
        if (s.active) {
            return;
        }
        PlayLayer::storeCheckpoint(checkpoint);
    }

    void onQuit() {
        if (s.active) {
            restoreVolume();
            releaseCells();
            s = State{};
        }
        PlayLayer::onQuit();
    }
};

class $modify(SolverPlayer, PlayerObject) {
    // Practice auto-checkpoints: storeCheckpoint is blocked during the search, so their diamonds
    // would stay in the level for good.
    void tryPlaceCheckpoint() {
        if (!s.active) {
            PlayerObject::tryPlaceCheckpoint();
        }
    }
};
