#include "plugin/plugin_state.hpp"

#include <windows.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/electric.hpp"

namespace mt::plugin {
namespace {
SharedState g_shared;
const Config g_defaults, g_electric_defaults = electric_version(Config{});
std::atomic<const Config*> g_config{&g_defaults}, g_electric{&g_electric_defaults};

std::int64_t qpc_frequency() {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
}
const std::int64_t g_frequency = qpc_frequency();
}  // namespace

SharedState& shared() { return g_shared; }

const Config& config() { return *g_config.load(std::memory_order_acquire); }
const Config& car_config() { return shared().one_speed.load(std::memory_order_relaxed) ? *g_electric.load(std::memory_order_acquire) : config(); }
// The old settings are never freed: another thread may be reading them. They change only when
// a person changes one, so that is a few hundred bytes each.
void set_config(const Config& c) {
    g_electric.store(new Config(electric_version(c)), std::memory_order_release);
    g_config.store(new Config(c), std::memory_order_release);
    g_shared.set_selector(c.real_auto_mode);
}

std::uint64_t now_ms() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<std::uint64_t>(t.QuadPart / (g_frequency / 1000));
}

std::optional<std::string> read_text_file(const std::wstring& path) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary);
    if (!file) return std::nullopt;
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

}  // namespace mt::plugin
