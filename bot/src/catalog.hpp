#pragma once

#include <Geode/Result.hpp>
#include <arc/future/Future.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace catalog {
    struct Dependency {
        std::string id;
        std::string version;
        bool required = false;
    };

    struct Version {
        std::string id;
        std::string name;
        std::string version;
        std::string description;
        std::string downloadLink;
        std::string hash;
        std::vector<Dependency> dependencies;
    };

    struct Entry {
        Version latest;
        std::string developers;
        uint64_t downloads = 0;
    };

    struct Page {
        std::vector<Entry> mods;
        uint32_t count = 0;
    };

    enum class Sort { Downloads, RecentlyUpdated, RecentlyPublished };

    constexpr uint32_t PER_PAGE = 20;

    arc::Future<geode::Result<Page>> search(std::string query, Sort sort, uint32_t page);

    // Installs the latest version plus required dependencies; returns "name version" of each installed mod.
    arc::Future<geode::Result<std::vector<std::string>>> install(std::string id);

    bool isInstalled(std::string const& id);

    // Compares the file on disk with the index hash.
    bool isOutdated(Version const& latest);
}
