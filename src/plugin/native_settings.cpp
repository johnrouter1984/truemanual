#include "plugin/native_settings.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <vise.h>

#include "plugin/host_log.hpp"
#include "plugin/plugin_state.hpp"

namespace mt::plugin {
namespace {

// VISE's settings pages: the part of its vise_gameui_api_v1 that came with 1.2.0
// (core/include/vise/game_ui.hpp, MIT, letilav0), after what the SDK of 0.9.8 has. Only ever added to.
struct RowDesc {
    std::uint32_t size = sizeof(RowDesc);
    std::uint32_t kind = 0;
    const char* label = nullptr;
    const char* help = nullptr;
    std::int32_t int_value = 0, int_min = 0, int_max = 0, int_step = 1, int_default = 0;
    float float_value = 0, float_min = 0, float_max = 0, float_step = 0.1f, float_default = 0;
    const char* const* options = nullptr;
    std::uint32_t option_count = 0;
    std::uint32_t flags = 0;
};
static_assert(sizeof(RowDesc) == 80 && offsetof(RowDesc, int_value) == 24 && offsetof(RowDesc, options) == 64);

struct Pages {
    vise_status_t(VISE_CALL* create)(void*, const char* title, std::uint32_t* page) = nullptr;
    vise_status_t(VISE_CALL* destroy)(void*, std::uint32_t page) = nullptr;
    vise_status_t(VISE_CALL* tab)(void*, std::uint32_t page, const char* label, std::uint32_t* tab) = nullptr;
    vise_status_t(VISE_CALL* section)(void*, std::uint32_t tab, const char* label, std::uint32_t* section) = nullptr;
    vise_status_t(VISE_CALL* row)(void*, std::uint32_t section, const RowDesc*, std::uint32_t* row) = nullptr;
    vise_status_t(VISE_CALL* set_int)(void*, std::uint32_t row, std::int32_t) = nullptr;
    vise_status_t(VISE_CALL* set_float)(void*, std::uint32_t row, float) = nullptr;
    void* set_range = nullptr;
    vise_status_t(VISE_CALL* poll)(void*, std::uint32_t row, std::int32_t*, float*, std::int32_t* changed) = nullptr;
    vise_status_t(VISE_CALL* open)(void*, std::uint32_t page) = nullptr;
    vise_status_t(VISE_CALL* is_open)(void*, std::uint32_t page, std::int32_t*) = nullptr;
    // Not in every version with the rest.
    vise_status_t(VISE_CALL* set_help)(void*, std::uint32_t row, const char*) = nullptr;
    vise_status_t(VISE_CALL* focused)(void*, std::uint32_t page, std::uint32_t* row) = nullptr;
};
constexpr std::size_t kCtxAt = 16, kPagesAt = 792;
constexpr std::size_t kNeeded = kPagesAt + offsetof(Pages, set_help);
static_assert(sizeof(void*) != 8 || (kNeeded == 880 && kPagesAt + offsetof(Pages, focused) == 888));

Pages g_pages;
void* g_ctx = nullptr;
std::uint32_t g_page = 0;
std::vector<std::uint32_t> g_rows;  // VISE's names for them
bool g_never = false;               // it doesn't work here
std::atomic<bool> g_active{false};
std::uint64_t g_asked_ms = 0, g_open_ms = 0;  // when it was asked for, and last seen open
int g_looks = 0;
bool g_seen = false;
// It takes a moment to come up, and VISE says "not open" after any frame longer than 250 ms.
constexpr std::uint64_t kComesUpMs = 1500, kGoneMs = 1200;

NativeSession& session() {
    static NativeSession s;
    return s;
}

class Vise final : public NativeBackend {
public:
    bool poll(std::size_t at, NativeValue& now) override {
        std::int32_t changed = 0;
        return g_pages.poll(g_ctx, g_rows[at], &now.i, &now.f, &changed) == VISE_OK && changed != 0;
    }
    void set(std::size_t at, NativeValue to) override {
        if (session().rows()[at].kind == NativeRow::Kind::Decimal) g_pages.set_float(g_ctx, g_rows[at], to.f);
        else g_pages.set_int(g_ctx, g_rows[at], to.i);
    }
    void help(std::size_t at, const std::string& text) override {
        if (g_pages.set_help != nullptr) g_pages.set_help(g_ctx, g_rows[at], text.c_str());
    }
    std::optional<std::size_t> focus() override {
        std::uint32_t id = 0;
        if (!can_tell_focus() || g_pages.focused(g_ctx, g_page, &id) != VISE_OK || id == 0) return std::nullopt;
        for (std::size_t i = 0; i < g_rows.size(); ++i)
            if (g_rows[i] == id) return i;
        return std::nullopt;
    }
    bool can_tell_focus() const override { return g_pages.focused != nullptr; }
} g_vise;

bool find_pages() {
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    using GetFn = int(VISE_CALL*)(void* out, std::uint32_t size);
    const auto get = core ? reinterpret_cast<GetFn>(reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_gameui_api"))) : nullptr;
    alignas(8) std::array<std::byte, kPagesAt + sizeof(Pages)> raw{};
    if (get == nullptr || get(raw.data(), static_cast<std::uint32_t>(raw.size())) == 0) return false;
    std::uint32_t size = 0;
    std::memcpy(&size, raw.data(), sizeof(size));
    if (size < kNeeded || size > raw.size()) return false;
    Pages p;
    std::memcpy(&p, raw.data() + kPagesAt, sizeof(p));  // what this version lacks stays null
    std::memcpy(&g_ctx, raw.data() + kCtxAt, sizeof(g_ctx));
    if (g_ctx == nullptr || p.create == nullptr || p.destroy == nullptr || p.tab == nullptr || p.section == nullptr || p.row == nullptr ||
        p.set_int == nullptr || p.set_float == nullptr || p.poll == nullptr || p.open == nullptr || p.is_open == nullptr)
        return false;
    g_pages = p;
    return true;
}

bool add_rows(std::uint32_t page, const PauseMenuState& st, NativeScreen screen, std::vector<std::uint32_t>& ids) {
    std::uint32_t tab = 0, section = 0;
    std::vector<std::string> helps;
    std::size_t last = static_cast<std::size_t>(-1);
    for (const NativeRow& r : session().rows()) {
        if (r.tab != last) {
            last = r.tab;
            if (g_pages.tab(g_ctx, page, std::string(kPauseTabNames[r.tab]).c_str(), &tab) != VISE_OK) return false;
            section = 0;
        }
        if (!r.heading.empty() || section == 0) {
            const std::string heading = r.heading.empty() ? std::string(kPauseTabNames[r.tab]) : r.heading;
            if (g_pages.section(g_ctx, tab, heading.c_str(), &section) != VISE_OK) return false;
        }
        const NativeValue now = native_value(st, r, screen);
        const std::string help = native_help(st, r, {});
        std::vector<const char*> options;
        for (const std::string& o : r.options) options.push_back(o.c_str());
        RowDesc d;
        d.kind = static_cast<std::uint32_t>(r.kind);
        d.label = r.label.c_str();
        d.help = help.empty() ? nullptr : help.c_str();
        d.int_value = now.i;
        d.int_min = r.low.i;
        d.int_max = r.high.i;
        d.int_step = r.step.i > 0 ? r.step.i : 1;
        d.int_default = r.fresh.i;
        d.float_value = now.f;
        d.float_min = r.low.f;
        d.float_max = r.high.f;
        d.float_step = r.step.f > 0.0f ? r.step.f : 0.1f;
        d.float_default = r.fresh.f;
        d.options = options.empty() ? nullptr : options.data();
        d.option_count = static_cast<std::uint32_t>(options.size());
        std::uint32_t id = 0;
        if (const vise_status_t s = g_pages.row(g_ctx, section, &d, &id); s != VISE_OK || id == 0) {
            MT_WARN("settings: the game's page won't take \"%s\" (%s)", r.label.c_str(), vise_status_name(s));
            return false;
        }
        ids.push_back(id);
        helps.push_back(help);
    }
    session().made(std::move(helps));
    return true;
}

bool build(const PauseMenuState& st, NativeScreen screen) {
    if (g_page != 0) return true;
    if (g_never) return false;
    std::uint32_t page = 0;
    if (!find_pages()) {  // looked for again next time: it may only not be up yet
        static bool said = false;
        if (!said) MT_INFO("settings: this VISE has no pages in the game's own settings (1.2.0 and newer do); drawing one");
        said = true;
        return false;
    }
    if (const vise_status_t s = g_pages.create(g_ctx, "Manual Transmission", &page); s != VISE_OK || page == 0) {
        MT_INFO("settings: no page in the game's own settings (%s); drawing one", vise_status_name(s));
        return false;
    }
    std::vector<std::uint32_t> ids;
    if (!add_rows(page, st, screen, ids)) {
        g_never = true;
        g_pages.destroy(g_ctx, page);
        return false;
    }
    g_page = page;
    g_rows = std::move(ids);
    MT_INFO("settings: a page of the game's own settings, %u rows", static_cast<unsigned>(g_rows.size()));
    return true;
}

}  // namespace

bool native_settings_active() { return g_active.load(std::memory_order_acquire); }

bool native_settings_open(PauseMenuState& st, NativeScreen screen) {
    if (g_never || !build(st, screen)) return false;
    session().open(st, g_vise, screen);
    if (const vise_status_t s = g_pages.open(g_ctx, g_page); s != VISE_OK) {
        MT_INFO("settings: the game's page didn't open (%s); drawing one", vise_status_name(s));
        return false;
    }
    g_asked_ms = now_ms();
    g_looks = 0;
    g_seen = false;
    g_active.store(true, std::memory_order_release);
    return true;
}

NativeFrame native_settings_step(PauseMenuState& st, NativeScreen screen, bool leave) {
    NativeFrame out;
    if (!native_settings_active()) return out;
    const std::uint64_t now = now_ms();
    std::int32_t open = 0;
    const bool is_open = g_pages.is_open(g_ctx, g_page, &open) == VISE_OK && open != 0;
    if (is_open) {
        g_seen = true;
        g_open_ms = now;
    }
    ++g_looks;
    out.closed = leave || (!is_open && (g_seen ? now - g_open_ms >= kGoneMs : now - g_asked_ms >= kComesUpMs));
    session().step(st, g_vise, screen, now, out.closed);
    if (!out.closed) {
        if (is_open) out.preview = session().preview(g_vise, now);
        return out;
    }
    g_active.store(false, std::memory_order_release);
    if (!g_seen && !leave && g_looks > 20) {
        g_never = true;
        MT_WARN("settings: the game's page never came up; drawing one from now on");
    }
    return out;
}

void native_settings_shutdown() {
    g_active.store(false, std::memory_order_release);
    if (g_page != 0) g_pages.destroy(g_ctx, g_page);
    g_page = 0;
    g_rows.clear();
    g_never = false;
}

}  // namespace mt::plugin
