#include "plugin/update_check.hpp"

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/version.hpp"
#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"
#include "plugin/vise_util.hpp"

namespace mt::plugin {
namespace {

constexpr wchar_t kHost[] = L"api.github.com";
constexpr wchar_t kVisePath[] = L"/repos/letilav0/VISE/releases?per_page=10";
constexpr wchar_t kPath[] = L"/repos/johnrouter1984/truemanual/releases?per_page=20";
constexpr std::size_t kMostBytes = 1024 * 1024;
constexpr float kShowSec = 15.0f, kFadeSec = 0.4f;

vise_handle_t g_hud{};
vise_handle_t g_tick{};
std::thread* g_thread = nullptr;  // a pointer: if the game just exits, nothing destroys a running thread
std::atomic<bool> g_stop{false}, g_found{false}, g_logged{false};
struct Card {
    std::string title, line, where;
};
std::vector<Card> g_cards;  // written by the thread before g_found
std::wstring g_plugins;     // the folder of the ini
std::uint64_t g_first_shown = 0;  // overlay thread; 0 = not yet
bool g_over = false;

struct Handle {
    HINTERNET h;
    explicit Handle(HINTERNET handle) : h(handle) {}
    ~Handle() {
        if (h != nullptr) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

std::optional<std::string> fetch(const wchar_t* path) {
    Handle session(WinHttpOpen(L"ManualTransmission", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0));
    if (session.h == nullptr) return std::nullopt;
    WinHttpSetTimeouts(session.h, 4000, 4000, 4000, 4000);
    Handle connection(WinHttpConnect(session.h, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (connection.h == nullptr) return std::nullopt;
    Handle request(WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                      WINHTTP_FLAG_SECURE));
    if (request.h == nullptr ||
        !WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return std::nullopt;
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                             &status, &size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200)
        return std::nullopt;
    std::string body;
    std::array<char, 8192> part{};
    for (DWORD got = 0; body.size() < kMostBytes && !g_stop.load(); body.append(part.data(), got))
        if (!WinHttpReadData(request.h, part.data(), static_cast<DWORD>(part.size()), &got)) return std::nullopt;
        else if (got == 0) return body;
    return std::nullopt;
}

// SHA-256 of this .asi, in hex; empty when it can't be had.
std::string own_sha256() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&own_sha256), &self);
    std::array<wchar_t, 1024> path{};
    const DWORD n = GetModuleFileNameW(self, path.data(), static_cast<DWORD>(path.size()));
    if (n == 0 || n >= path.size()) return {};
    auto file = read_text_file(std::wstring(path.data(), n));
    if (!file) return {};
    std::array<UCHAR, 32> hash{};
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0) == 0;
    ok = ok && BCryptHashData(h, reinterpret_cast<PUCHAR>(file->data()), static_cast<ULONG>(file->size()), 0) == 0 &&
         BCryptFinishHash(h, hash.data(), static_cast<ULONG>(hash.size()), 0) == 0;
    if (h != nullptr) BCryptDestroyHash(h);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    std::string hex;
    for (const UCHAR b : hash) {
        hex += "0123456789abcdef"[b >> 4];
        hex += "0123456789abcdef"[b & 15];
    }
    return hex;
}

// The installed VISE's version, from the manifest it puts beside the runner.
std::optional<std::string> installed_vise() {
    namespace fs = std::filesystem;
    const fs::path plugins(g_plugins);
    std::vector<fs::path> places{plugins.parent_path(), plugins};
    std::array<wchar_t, 1024> exe{};
    const DWORD n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (n > 0 && n < exe.size()) places.push_back(fs::path(std::wstring(exe.data(), n)).parent_path());
    for (const fs::path& p : places)
        if (const auto text = read_text_file((p / L"vise-bundle.json").wstring()))
            if (auto v = vise_version(*text)) return v;
    return std::nullopt;
}

void check(bool mod, bool vise) {
    const auto say = [](const std::optional<Update>& u, const char* title, const char* where) {
        const auto v = [](const std::string& tag) { return tag.starts_with('v') ? tag : "v" + tag; };
        if (u) g_cards.push_back({title, v(u->tag) + " is out (you have " + v(u->installed) + ")", where});
    };
    if (mod)
        if (const auto body = fetch(kPath); body && !g_stop.load())
            say(find_update(*body, MT_VERSION, own_sha256()), "Manual Transmission update", "Get it from the mod's GitHub releases page");
    if (vise && !g_stop.load())
        if (const auto have = installed_vise())
            if (const auto body = fetch(kVisePath); body && !g_stop.load())
                say(find_update(*body, *have, ""), "VISE is out of date", "Get it from VISE's GitHub releases page");
    if (!g_cards.empty()) g_found.store(true, std::memory_order_release);
}

void VISE_CALL tick(void* /*user*/, double /*dt*/) {
    if (g_found.load(std::memory_order_acquire) && !g_logged.exchange(true))
        for (const Card& c : g_cards) MT_INFO("update: %s: %s", c.title.c_str(), c.line.c_str());
}

void VISE_CALL draw(void* /*user*/, const vise_draw_api_v1* d) {
    if (!g_found.load(std::memory_order_acquire) || g_over) return;
    if (d == nullptr || d->size < offsetof(vise_draw_api_v1, measure_text_px) + sizeof(void*) || !d->draw_rect ||
        !d->draw_text_px || !d->measure_text_px || !(d->viewport_height > 0.0f))
        return;
    // In the game only. Once shown it goes for good after kShowSec, whatever hid it meanwhile.
    const SharedState& s = shared();
    const std::uint64_t now = now_ms();
    const float shown = g_first_shown == 0 ? 0.0f : static_cast<float>(now - g_first_shown) / 1000.0f;
    if (shown >= kShowSec) {
        g_over = true;
        return;
    }
    if (!s.game_loaded.load(std::memory_order_relaxed) || s.screen_hidden.load(std::memory_order_relaxed) || s.menu_open(now) || s.paused(now) || s.vehicle() == InVehicle::Unknown) return;
    if (g_first_shown == 0) g_first_shown = now;
    const float a = std::clamp(std::min(shown, kShowSec - shown) / kFadeSec, 0.0f, 1.0f);
    if (a <= 0.0f) return;

    const float u = std::clamp(d->viewport_height / 1080.0f, 0.6f, 3.0f);
    float w = 0.0f;
    const auto wide = [&](std::string_view text, float px, std::int32_t weight) {
        float tw = 0.0f, th = 0.0f;
        d->measure_text_px(d->ctx, sv(text), px * u, weight, &tw, &th);
        w = std::max(w, tw);
    };
    for (const Card& c : g_cards) {
        wide(c.title, 20, VISE_TEXT_WEIGHT_BOLD);
        wide(c.line, 17, VISE_TEXT_WEIGHT_REGULAR);
        wide(c.where, 15, VISE_TEXT_WEIGHT_REGULAR);
    }
    const float x = 34.0f * u, pad = 18.0f * u;
    float y = d->viewport_height * 0.30f;
    for (const Card& c : g_cards) {
        d->draw_rect(d->ctx, x, y, w + 2.0f * pad + 4.0f * u, 100.0f * u, 0.05f, 0.05f, 0.07f, 0.86f * a, 6.0f * u);
        d->draw_rect(d->ctx, x, y, 4.0f * u, 100.0f * u, 0.937f, 0.459f, 0.663f, a, 2.0f * u);
        const auto text = [&](std::string_view t, float dy, float px, std::int32_t weight, float grey) {
            d->draw_text_px(d->ctx, x + 4.0f * u + pad, y + dy * u, sv(t), px * u, weight, grey, grey, grey, a, VISE_TEXT_ALIGN_LEFT);
        };
        text(c.title, 13, 20, VISE_TEXT_WEIGHT_BOLD, 1.0f);
        text(c.line, 42, 17, VISE_TEXT_WEIGHT_REGULAR, 0.93f);
        text(c.where, 69, 15, VISE_TEXT_WEIGHT_REGULAR, 0.70f);
        y += 112.0f * u;
    }
}

}  // namespace

void update_check_install(const vise_host_api_v1* host, bool overlay_draw, const std::wstring& ini) {
    const bool mod = config().check_updates, vise = config().warn_outdated_vise;
    if ((!mod && !vise) || g_thread != nullptr) return;
    g_plugins = std::filesystem::path(ini).parent_path().wstring();
    if (host->register_tick(host->ctx, &tick, nullptr, &g_tick) != VISE_OK) g_tick = {};
    if (overlay_draw && host->register_hud != nullptr && host->register_hud(host->ctx, &draw, nullptr, &g_hud) != VISE_OK) g_hud = {};
    g_stop.store(false);
    g_thread = new std::thread(check, mod, vise);
}

void update_check_shutdown(const vise_host_api_v1* host) {
    g_stop.store(true);
    if (g_thread != nullptr) {
        g_thread->join();  // its waits are a few seconds at most
        delete g_thread;
        g_thread = nullptr;
    }
    if (vise_handle_valid(g_tick)) host->unregister_tick(host->ctx, g_tick);
    if (vise_handle_valid(g_hud) && host->unregister_hud != nullptr) host->unregister_hud(host->ctx, g_hud);
    g_tick = {};
    g_hud = {};
    g_found.store(false);
    g_cards.clear();
}

}  // namespace mt::plugin
