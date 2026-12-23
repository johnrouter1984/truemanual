#include "core/version.hpp"

#include <algorithm>
#include <charconv>
#include <vector>

namespace mt {
namespace {

// Takes a number off the front.
std::optional<std::uint32_t> number(std::string_view& s) {
    std::uint32_t v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{}) return std::nullopt;
    s.remove_prefix(static_cast<std::size_t>(end - s.data()));
    return v;
}

struct Release {
    std::string tag;
    Version version;
    bool finished = true;
};

}  // namespace

std::optional<Version> parse_version(std::string_view s) {
    if (!s.empty() && (s.front() == 'v' || s.front() == 'V')) s.remove_prefix(1);
    Version v;
    std::uint32_t* const parts[] = {&v.major, &v.minor, &v.patch};
    for (int i = 0; i < 3; ++i) {
        if (i > 0) {
            if (s.empty() || s.front() != '.') {
                if (i == 1) return std::nullopt;  // a lone number is no version
                break;
            }
            s.remove_prefix(1);
        }
        const auto n = number(s);
        if (!n) return std::nullopt;
        *parts[i] = *n;
    }
    if (s.empty()) return v;
    if (s.front() != '-') return std::nullopt;
    s.remove_prefix(1);
    const auto digit = s.find_first_of("0123456789");
    v.candidate = 1;
    if (digit != std::string_view::npos) {
        s.remove_prefix(digit);
        if (const auto n = number(s); n && *n > 0) v.candidate = *n;
    }
    return v;
}

std::optional<Update> find_update(std::string_view json, std::string_view installed, std::string_view sha256) {
    // In a release's own text its quotes are escaped, so these only match the real fields.
    constexpr std::string_view kTag = "\"tag_name\":";
    std::vector<Release> all;
    std::optional<Release> mine;
    for (auto at = json.find(kTag); at != std::string_view::npos;) {
        const auto next = json.find(kTag, at + kTag.size());
        const std::string_view r = json.substr(at, next == std::string_view::npos ? next : next - at);
        at = next;
        const auto open = r.find('"', kTag.size());
        const auto close = open == std::string_view::npos ? open : r.find('"', open + 1);
        if (close == std::string_view::npos) break;
        Release one;
        one.tag = std::string(r.substr(open + 1, close - open - 1));
        const auto v = parse_version(one.tag);
        if (!v) continue;
        one.version = *v;
        auto flag = r.find("\"prerelease\":");
        bool pre = false;
        if (flag != std::string_view::npos) {
            flag = r.find_first_not_of(' ', flag + 13);
            pre = flag != std::string_view::npos && r.substr(flag, 4) == "true";
        }
        one.finished = v->finished() && !pre;
        const std::string digest = "\"sha256:" + std::string(sha256) + "\"";
        if (!sha256.empty() && r.find(digest) != std::string_view::npos && (!mine || mine->version < one.version)) mine = one;
        all.push_back(std::move(one));
    }
    if (!mine) {
        const auto v = parse_version(installed);
        if (!v) return std::nullopt;
        mine = Release{std::string(installed), *v, v->finished()};
    }
    const Release* best = nullptr;
    for (const Release& r : all) {
        if (!(mine->version < r.version) || (mine->finished && !r.finished)) continue;
        if (best == nullptr || best->version < r.version) best = &r;
    }
    if (best == nullptr) return std::nullopt;
    return Update{best->tag, mine->tag};
}

std::optional<std::string> vise_version(std::string_view json) {
    // Its own comes before that of anything bundled with it.
    constexpr std::string_view kKey = "\"version\"";
    if (json.find("vise.bundle_manifest") == std::string_view::npos) return std::nullopt;
    auto at = json.find(kKey);
    if (at == std::string_view::npos) return std::nullopt;
    at = json.find_first_not_of(" \t\r\n:", at + kKey.size());
    if (at == std::string_view::npos || json[at] != '"') return std::nullopt;
    const auto end = json.find('"', ++at);
    if (end == std::string_view::npos || !parse_version(json.substr(at, end - at))) return std::nullopt;
    return std::string(json.substr(at, end - at));
}

}  // namespace mt
