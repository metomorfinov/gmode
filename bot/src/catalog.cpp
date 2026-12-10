#include "catalog.hpp"
#include "net.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/crypto.hpp>
#include <asp/fs/fs.hpp>

#include <optional>
#include <set>

using namespace geode::prelude;
using namespace catalog;

namespace {
    constexpr auto API = "https://api.geode-sdk.org/v1";

    net::Params gameParams() {
        return {
            {"gd", GEODE_GD_VERSION_STRING},
            {"geode", Loader::get()->getVersion().toNonVString(false)},
            {"platforms", "win"},
        };
    }

    std::string_view sortName(Sort sort) {
        switch (sort) {
            case Sort::RecentlyUpdated: return "recently_updated";
            case Sort::RecentlyPublished: return "recently_published";
            default: return "downloads";
        }
    }

    std::string str(matjson::Value const& value, std::string_view key) {
        return value[key].asString().unwrapOr("");
    }

    Version parseVersion(matjson::Value const& value) {
        Version out{
            .id = str(value, "mod_id"),
            .name = str(value, "name"),
            .version = str(value, "version"),
            .description = str(value, "description"),
            .downloadLink = str(value, "download_link"),
            .hash = str(value, "hash"),
        };
        if (auto deps = value["dependencies"].asArray()) {
            for (auto const& dep : deps.unwrap()) {
                out.dependencies.push_back({str(dep, "mod_id"), str(dep, "version"), dep["required"].asBool().unwrapOr(false)});
            }
        }
        return out;
    }

    std::string describeFailure(web::WebResponse const& res) {
        return res.code() <= 0 ? fmt::format("нет связи ({})", res.errorMessage()) : fmt::format("сервер ответил {}", res.code());
    }

    Result<matjson::Value> payload(web::WebResponse const& res) {
        if (!res.ok()) {
            return Err(describeFailure(res));
        }
        auto json = res.json();
        if (!json) {
            return Err("неожиданный ответ сервера Geode");
        }
        return Ok(json.unwrap()["payload"]);
    }

    asp::fs::Path modFile(std::string_view id) {
        return dirs::getModsDir() / fmt::format("{}.geode", id);
    }

    // `=1.2.3` pins an exact version; anything else means the latest one is fine.
    std::optional<std::string> exactVersion(std::string_view constraint) {
        if (!constraint.starts_with('=')) {
            return std::nullopt;
        }
        constraint.remove_prefix(1);
        if (constraint.starts_with('v')) {
            constraint.remove_prefix(1);
        }
        return std::string(constraint);
    }

    arc::Future<Result<Version>> fetchVersion(std::string id, std::optional<std::string> version) {
        auto url = version ? fmt::format("{}/mods/{}/versions/{}", API, id, *version) : fmt::format("{}/mods/{}/versions/latest", API, id);
        auto json = payload(co_await net::get(url, version ? net::Params{} : gameParams()));
        if (!json) {
            co_return Err(fmt::format("{}: {}", id, json.unwrapErr()));
        }
        co_return Ok(parseVersion(json.unwrap()));
    }

    arc::Future<Result<>> download(Version version) {
        auto res = co_await net::get(version.downloadLink);
        if (!res.ok()) {
            co_return Err(fmt::format("{} не скачался: {}", version.name, describeFailure(res)));
        }
        if (!utils::string::equalsIgnoreCase(sha256(res.data()).toString(), version.hash)) {
            co_return Err(fmt::format("{}: файл пришёл битым, попробуй ещё раз", version.name));
        }
        auto part = dirs::getTempDir() / fmt::format("{}.gmode-part", version.id);
        if (auto written = asp::fs::write(part, res.data()); !written) {
            co_return Err(fmt::format("{}: не записать файл ({})", version.name, written.unwrapErr()));
        }
        if (auto moved = asp::fs::rename(part, modFile(version.id)); !moved) {
            co_return Err(fmt::format("{}: не положить в папку модов ({})", version.name, moved.unwrapErr()));
        }
        co_return Ok();
    }

    arc::Future<Result<>> installWithDeps(Version version, std::set<std::string>& seen, std::vector<std::string>& names) {
        if (!seen.insert(version.id).second) {
            co_return Ok();
        }
        for (auto const& dep : version.dependencies) {
            if (!dep.required) {
                continue;
            }
            auto pinned = exactVersion(dep.version);
            if (isInstalled(dep.id) && !pinned) {
                continue;
            }
            auto target = co_await fetchVersion(dep.id, pinned);
            if (!target) {
                co_return Err(target.unwrapErr());
            }
            if (isInstalled(dep.id) && !isOutdated(target.unwrap())) {
                continue;
            }
            auto installed = co_await installWithDeps(target.unwrap(), seen, names);
            if (!installed) {
                co_return installed;
            }
        }
        auto downloaded = co_await download(version);
        if (!downloaded) {
            co_return downloaded;
        }
        names.push_back(fmt::format("{} {}", version.name, version.version));
        co_return Ok();
    }
}

arc::Future<Result<Page>> catalog::search(std::string query, Sort sort, uint32_t page) {
    auto params = gameParams();
    params.emplace_back("sort", sortName(sort));
    params.emplace_back("page", std::to_string(page));
    params.emplace_back("per_page", std::to_string(PER_PAGE));
    if (!query.empty()) {
        params.emplace_back("query", query);
    }
    auto json = payload(co_await net::get(fmt::format("{}/mods", API), std::move(params)));
    if (!json) {
        co_return Err(json.unwrapErr());
    }
    auto const& body = json.unwrap();
    Page out{.count = static_cast<uint32_t>(body["count"].asUInt().unwrapOr(0))};
    auto mods = body["data"].asArray();
    if (!mods) {
        co_return Ok(std::move(out));
    }
    for (auto const& mod : mods.unwrap()) {
        auto versions = mod["versions"].asArray();
        if (!versions || versions.unwrap().empty()) {
            continue;
        }
        std::vector<std::string> developers;
        if (auto devs = mod["developers"].asArray()) {
            for (auto const& dev : devs.unwrap()) {
                developers.push_back(str(dev, "display_name"));
            }
        }
        out.mods.push_back({
            .latest = parseVersion(versions.unwrap().front()),
            .developers = utils::string::join(developers, ", "),
            .downloads = mod["download_count"].asUInt().unwrapOr(0),
        });
    }
    co_return Ok(std::move(out));
}

arc::Future<Result<std::vector<std::string>>> catalog::install(std::string id) {
    auto latest = co_await fetchVersion(id, std::nullopt);
    if (!latest) {
        co_return Err(latest.unwrapErr());
    }
    std::set<std::string> seen;
    std::vector<std::string> names;
    auto installed = co_await installWithDeps(latest.unwrap(), seen, names);
    if (!installed) {
        co_return Err(installed.unwrapErr());
    }
    co_return Ok(std::move(names));
}

bool catalog::isInstalled(std::string const& id) {
    return asp::fs::exists(modFile(id));
}

bool catalog::isOutdated(Version const& latest) {
    auto hash = sha256File(modFile(latest.id));
    return !hash || !utils::string::equalsIgnoreCase(hash.unwrap().toString(), latest.hash);
}
