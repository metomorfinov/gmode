#include "net.hpp"

#include <Geode/Geode.hpp>
#include <arc/time/Sleep.hpp>

#include <Windows.h>

#include <optional>

using namespace geode::prelude;
using web::ProxyOpts;
using web::ProxyType;

namespace {
    constexpr int ATTEMPTS = 3;

    std::optional<ProxyOpts> parseAddress(std::string_view addr, ProxyType type) {
        if (auto scheme = addr.find("://"); scheme != std::string_view::npos) {
            if (addr.starts_with("socks5")) {
                type = ProxyType::SOCKS5H;
            } else if (addr.starts_with("socks4")) {
                type = ProxyType::SOCKS4A;
            }
            addr.remove_prefix(scheme + 3);
        }
        while (addr.ends_with('/')) {
            addr.remove_suffix(1);
        }
        auto colon = addr.rfind(':');
        if (addr.empty() || colon == std::string_view::npos) {
            return std::nullopt;
        }
        auto port = numFromString<uint16_t>(addr.substr(colon + 1));
        if (!port) {
            return std::nullopt;
        }
        ProxyOpts opts;
        opts.address = std::string(addr.substr(0, colon));
        opts.port = port.unwrap();
        opts.type = type;
        return opts;
    }

    // WinINET format: `host:port` or `http=host:port;https=host:port;socks=host:port`.
    std::optional<ProxyOpts> parseSystemProxy(std::string_view server) {
        if (server.find('=') == std::string_view::npos) {
            return parseAddress(server, ProxyType::HTTP);
        }
        for (auto [key, type] : {std::pair{"https=", ProxyType::HTTP}, {"http=", ProxyType::HTTP}, {"socks=", ProxyType::SOCKS5H}}) {
            auto start = server.find(key);
            if (start == std::string_view::npos) {
                continue;
            }
            auto value = server.substr(start + std::string_view(key).size());
            return parseAddress(value.substr(0, value.find(';')), type);
        }
        return std::nullopt;
    }

    std::optional<std::string> systemProxyServer() {
        constexpr auto key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
        DWORD enabled = 0;
        DWORD size = sizeof(enabled);
        if (RegGetValueW(HKEY_CURRENT_USER, key, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &enabled, &size) != ERROR_SUCCESS || !enabled) {
            return std::nullopt;
        }
        wchar_t server[512];
        size = sizeof(server);
        if (RegGetValueW(HKEY_CURRENT_USER, key, L"ProxyServer", RRF_RT_REG_SZ, nullptr, server, &size) != ERROR_SUCCESS) {
            return std::nullopt;
        }
        return utils::string::wideToUtf8(server);
    }

    std::optional<std::string> envVar(wchar_t const* name) {
        wchar_t value[512];
        auto len = GetEnvironmentVariableW(name, value, std::size(value));
        if (len == 0 || len >= std::size(value)) {
            return std::nullopt;
        }
        return utils::string::wideToUtf8({value, len});
    }

    // Re-detected on every request so switching the VPN on or off needs no restart.
    std::optional<ProxyOpts> detectProxy() {
        for (auto name : {L"HTTPS_PROXY", L"ALL_PROXY"}) {
            if (auto value = envVar(name)) {
                return parseAddress(*value, ProxyType::HTTP);
            }
        }
        if (auto server = systemProxyServer()) {
            return parseSystemProxy(*server);
        }
        return std::nullopt;
    }

    bool isTransient(web::WebResponse const& res) {
        return !res.cancelled() && (res.code() <= 0 || res.code() >= 500 || res.code() == 429);
    }
}

std::string net::route() {
    auto proxy = detectProxy();
    if (!proxy) {
        return "напрямую";
    }
    return fmt::format("прокси {}:{}", proxy->address, proxy->port.value_or(0));
}

arc::Future<web::WebResponse> net::get(std::string url, Params params) {
    for (int attempt = 1;; ++attempt) {
        web::WebRequest req;
        req.userAgent(fmt::format("gmode/{}", Mod::get()->getVersion().toNonVString()))
            .version(web::HttpVersion::VERSION_1_1)
            .timeout(asp::Duration::fromMillis(120'000))
            .followRedirects(true);
        if (auto proxy = detectProxy()) {
            req.proxyOpts(*proxy);
        }
        for (auto const& [name, value] : params) {
            req.param(name, value);
        }
        auto res = co_await req.get(url);
        if (attempt == ATTEMPTS || !isTransient(res)) {
            co_return res;
        }
        log::warn("{}: {} (попытка {}), повторяю", url, res.errorMessage(), attempt);
        co_await arc::sleep(asp::Duration::fromMillis(2'000 * attempt));
    }
}
