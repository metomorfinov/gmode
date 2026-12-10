#pragma once

#include <Geode/utils/web.hpp>
#include <arc/future/Future.hpp>

#include <string>
#include <utility>
#include <vector>

namespace net {
    using Params = std::vector<std::pair<std::string, std::string>>;

    // Human-readable route, e.g. "прокси 127.0.0.1:12334" or "напрямую".
    std::string route();

    // GET through the detected proxy over HTTP/1.1, retrying dropped connections.
    arc::Future<geode::utils::web::WebResponse> get(std::string url, Params params = {});
}
