// Release versions as this project tags them (v0.1-rc2, v0.1, v0.2.1), and picking the
// newest out of GitHub's list of releases.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mt {

struct Version {
    std::uint32_t major = 0, minor = 0, patch = 0;
    std::uint32_t candidate = 0;  // the N of -rcN; 0 = a finished release

    bool finished() const { return candidate == 0; }
    // A release candidate comes before the release it is for.
    bool operator<(const Version& o) const {
        if (major != o.major) return major < o.major;
        if (minor != o.minor) return minor < o.minor;
        if (patch != o.patch) return patch < o.patch;
        if (finished() || o.finished()) return !finished() && o.finished();
        return candidate < o.candidate;
    }
    bool operator==(const Version&) const = default;
};

// "v0.1", "0.2.3", "v0.1-rc2". Any other suffix counts as a first candidate.
std::optional<Version> parse_version(std::string_view text);

struct Update {
    std::string tag;        // the newer release
    std::string installed;  // what is installed
    bool operator==(const Update&) const = default;
};

// From GitHub's list of releases (JSON): the newest one newer than what is installed. Who
// has a finished release only hears of finished ones; who has a candidate, of both.
// `sha256` is that of the installed .asi, in lower-case hex: a release that has that very
// file is the installed one, whatever it is called (a candidate released again as final).
std::optional<Update> find_update(std::string_view releases_json, std::string_view installed, std::string_view sha256);

// The version in VISE's own manifest (vise-bundle.json, which it installs beside the runner).
std::optional<std::string> vise_version(std::string_view manifest);

}  // namespace mt
