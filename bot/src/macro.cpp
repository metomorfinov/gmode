#include "macro.hpp"

#include <Geode/Geode.hpp>
#include <asp/fs/fs.hpp>

using namespace geode::prelude;

namespace {
    constexpr double FRAMERATE = 480.0;

    std::string fileName(GJGameLevel* level) {
        if (int id = level->m_levelID.value(); id > 0) {
            return fmt::format("{}.gdr.json", id);
        }
        std::string name;
        for (char c : std::string(level->m_levelName)) {
            name += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
        }
        return fmt::format("local-{}.gdr.json", name);
    }

    asp::fs::Path macrosDir() {
        return Mod::get()->getSaveDir() / "macros";
    }

    asp::fs::Path macroPath(GJGameLevel* level) {
        return macrosDir() / fileName(level);
    }
}

// GDR-style JSON so other bots that honor `framerate` can read it.
Result<> macro::save(GJGameLevel* level, Macro const& macro) {
    auto inputs = matjson::Value::array();
    for (auto const& input : macro.inputs) {
        inputs.push(matjson::makeObject({
            {"frame", input.frame},
            {"btn", input.button},
            {"2p", input.player2},
            {"down", input.down},
        }));
    }
    auto json = matjson::makeObject({
        {"gameVersion", GEODE_GD_VERSION},
        {"framerate", FRAMERATE},
        {"seed", macro.seed},
        {"botInfo", matjson::makeObject({{"name", "gmode"}, {"version", Mod::get()->getVersion().toNonVString()}})},
        {"levelInfo", matjson::makeObject({{"id", level->m_levelID.value()}, {"name", std::string(level->m_levelName)}})},
        {"inputs", std::move(inputs)},
    });
    if (auto dir = asp::fs::createDirAll(macrosDir()); !dir) {
        return Err(fmt::format("не создать папку макросов: {}", dir.unwrapErr()));
    }
    if (auto written = asp::fs::write(macroPath(level), json.dump(0)); !written) {
        return Err(fmt::format("не записать макрос: {}", written.unwrapErr()));
    }
    return Ok();
}

Result<macro::Macro> macro::load(GJGameLevel* level) {
    auto text = asp::fs::readToString(macroPath(level));
    if (!text) {
        return Err("для этого уровня нет макроса");
    }
    auto json = matjson::Value::parse(text.unwrap());
    if (!json) {
        return Err("файл макроса повреждён");
    }
    auto const& root = json.unwrap();
    double framerate = root["framerate"].asDouble().unwrapOr(FRAMERATE);
    Macro out{.seed = root["seed"].asUInt().unwrapOr(0)};
    if (auto inputs = root["inputs"].asArray()) {
        for (auto const& input : inputs.unwrap()) {
            auto frame = input["frame"].asDouble().unwrapOr(0) * FRAMERATE / framerate;
            out.inputs.push_back({
                .frame = static_cast<uint32_t>(frame),
                .button = static_cast<int>(input["btn"].asInt().unwrapOr(1)),
                .player2 = input["2p"].asBool().unwrapOr(false),
                .down = input["down"].asBool().unwrapOr(false),
            });
        }
    }
    return Ok(std::move(out));
}

bool macro::exists(GJGameLevel* level) {
    return asp::fs::exists(macroPath(level));
}
