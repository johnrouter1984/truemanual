#include <doctest/doctest.h>

#include "core/version.hpp"

using namespace mt;

TEST_CASE("versions: candidates come before their release") {
    const auto v = [](const char* s) { return parse_version(s).value(); };
    CHECK(v("v0.1-rc1") < v("v0.1-rc2"));
    CHECK(v("v0.1-rc2") < v("v0.1-rc10"));
    CHECK(v("v0.1-rc10") < v("v0.1"));
    CHECK(v("v0.1") < v("v0.2-rc1"));
    CHECK(v("0.2.0") == v("v0.2"));
    CHECK(v("0.2") < v("0.2.1"));
    CHECK(v("0.9") < v("0.10"));
    CHECK_FALSE(parse_version("latest"));
    CHECK_FALSE(parse_version("v2"));
    CHECK_FALSE(parse_version(""));
}

TEST_CASE("updates: finished releases for who has one, candidates for who has one of those") {
    const std::string json =
        R"([{"tag_name":"v0.2-rc2","prerelease":true,"assets":[{"digest":"sha256:cc"}],"body":"\"tag_name\":\"v9.9\""},)"
        R"({"tag_name":"v0.2-rc1","prerelease":true,"assets":[{"digest":"sha256:bb"}]},)"
        R"({"tag_name":"v0.1","prerelease": false,"assets":[{"digest":"sha256:aa"}]},)"
        R"({"tag_name":"v0.1-rc2","prerelease":true,"assets":[]}])";
    CHECK_FALSE(find_update(json, "0.1", ""));
    CHECK(find_update(json, "0.1-rc2", "") == Update{"v0.2-rc2", "0.1-rc2"});
    CHECK(find_update(json, "0.2-rc1", "bb") == Update{"v0.2-rc2", "v0.2-rc1"});
    CHECK_FALSE(find_update(json, "0.2-rc2", "cc"));
    CHECK_FALSE(find_update("", "0.1", ""));
    CHECK_FALSE(find_update("{\"message\":\"rate limit\"}", "0.1", ""));
}

TEST_CASE("updates: a candidate released again as it is counts as the release") {
    const std::string json =
        R"([{"tag_name":"v0.2","prerelease":false,"assets":[{"digest":"sha256:cc"}]},)"
        R"({"tag_name":"v0.2-rc2","prerelease":true,"assets":[{"digest":"sha256:cc"}]}])";
    CHECK_FALSE(find_update(json, "0.2-rc2", "cc"));
    CHECK(find_update(json, "0.2-rc2", "dd").has_value());
}

TEST_CASE("VISE's version, from its manifest") {
    const std::string json = "{\n  \"schema\": \"vise.bundle_manifest.v1\",\n  \"version\": \"0.9.8\",\n  \"abi\": \"1.1\",\n"
                             "  \"bundled_kerosene\": {\n    \"version\": \"3.1.0\"\n  }\n}\n";
    REQUIRE(vise_version(json));
    CHECK(*vise_version(json) == "0.9.8");
    CHECK_FALSE(vise_version(""));
    CHECK_FALSE(vise_version("{\"version\": \"1.2\"}"));
    CHECK_FALSE(vise_version("vise.bundle_manifest \"version\": 3"));
    CHECK_FALSE(vise_version("vise.bundle_manifest \"version\": \"dev\""));
    const std::string list = R"([{"tag_name":"v0.9.9","prerelease":false},{"tag_name":"v0.9.8","prerelease":false}])";
    CHECK(find_update(list, "0.9.8", "") == Update{"v0.9.9", "0.9.8"});
    CHECK_FALSE(find_update(list, "0.9.9", ""));
}
