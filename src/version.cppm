// SPDX-License-Identifier: MIT
//
// square.version: a workspace's version and stage, read and changed in one
// place, SQ-INF/manifest.json (squared's docs/plans/versions.md, Sprint B).
// Every build reads them from there (squared's build/version.lua) and puts
// them where they are found: the app's launch lines, the Console's version
// command, Android's versionCode and versionName.
//
//   square version                    the version, the stage, and what Android is told
//   square version set 1.4.2          a version of its own
//   square version bump minor         MAJOR, MINOR or PATCH up one, the parts after it 0
//   square version stage alpha        prototype, pre-alpha, alpha, beta or release
//
// The stage means what the developer says it means: square keeps it, and the
// build shows it, and neither reads anything into it. The manifest is edited
// as text, the one value changed, so its layout and every other field stay as
// they were; it is read back before it replaces the old one.

export module square.version;

import std;
import sq.data;
import square.workspace;

export namespace square {

/// The stages, in order (Jesse, 2026-12-27: "Prototype, pre- alpha , alpha,
/// beta, release. These are for the dev and have no meaning beyond what the
/// dev adds to them").
inline constexpr std::array<std::string_view, 5> stages{"prototype", "pre-alpha", "alpha", "beta", "release"};

/// What `version` changes: nothing (it answers), or one of these.
struct VersionChange {
    std::optional<std::string> set{};    ///< a version: 1.4.2
    std::optional<std::string> bump{};   ///< major, minor or patch
    std::optional<std::string> stage{};  ///< one of `stages`
};

namespace detail {

struct Semver {
    std::uint32_t major = 0;
    std::uint32_t minor = 0;
    std::uint32_t patch = 0;
};

/// MAJOR.MINOR.PATCH, whole numbers, each part 0 to 999 and MAJOR at most
/// 2099, so Android's versionCode (below) stays under Google Play's largest.
inline std::optional<Semver> parse_semver(std::string_view text) {
    Semver v;
    std::array<std::uint32_t*, 3> parts{&v.major, &v.minor, &v.patch};
    std::size_t at = 0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::size_t end = i + 1 < parts.size() ? text.find('.', at) : text.size();
        if (end == std::string_view::npos || end == at || end - at > 4) return std::nullopt;
        const std::string_view digits = text.substr(at, end - at);
        if (!std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        std::from_chars(digits.data(), digits.data() + digits.size(), *parts[i]);
        at = end + 1;
    }
    if (v.major > 2099 || v.minor > 999 || v.patch > 999) return std::nullopt;
    return v;
}

inline std::string to_text(const Semver& v) { return std::format("{}.{}.{}", v.major, v.minor, v.patch); }

/// Android's versionCode, as squared's build/version.lua makes it: MAJOR *
/// 1000000 + MINOR * 1000 + PATCH (Jesse, 2026-12-28: "From the version
/// number"); 1 for a version that is not three such numbers.
inline std::int64_t version_code(std::string_view version) {
    const auto v = parse_semver(version);
    if (!v) return 1;
    const std::int64_t code = std::int64_t{v->major} * 1000000 + std::int64_t{v->minor} * 1000 + v->patch;
    return code > 0 ? code : 1;
}

/// The text of a top-level string member's value in the manifest's text:
/// [begin, end) of what is between its quotes, found after `"key"`. The
/// manifest is read back after any change, so a key found elsewhere (in a
/// nested object) is caught there, never written unseen.
inline std::optional<std::pair<std::size_t, std::size_t>> string_member(std::string_view text, std::string_view key) {
    const std::string quoted = std::format("\"{}\"", key);
    std::size_t at = text.find(quoted);
    if (at == std::string_view::npos) return std::nullopt;
    at += quoted.size();
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
    if (at >= text.size() || text[at] != ':') return std::nullopt;
    ++at;
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
    if (at >= text.size() || text[at] != '"') return std::nullopt;
    const std::size_t begin = at + 1;
    const std::size_t end = text.find('"', begin);
    if (end == std::string_view::npos) return std::nullopt;
    return std::pair{begin, end};
}

inline JsonValue answer(const std::string& version, const std::string& stage, bool changed) {
    JsonValue::Array names;
    for (std::string_view s : stages) names.emplace_back(std::string(s));
    return JsonValue(JsonValue::Object{
        {"version", JsonValue(version)},
        {"stage", stage.empty() ? JsonValue(nullptr) : JsonValue(stage)},
        {"version_code", JsonValue(version_code(version))},
        {"stages", JsonValue(std::move(names))},
        {"changed", JsonValue(changed)},
    });
}

}  // namespace detail

/// The workspace's version and stage, and what Android is told
/// (`version_code`); with a change, the manifest written first.
inline Answer version(const Workspace& ws, const VersionChange& change = {}) {
    const std::string old_version = detail::text_of(ws.manifest.find("version"));
    const std::string old_stage = detail::text_of(ws.manifest.find("stage"));
    if (!change.set && !change.bump && !change.stage) return detail::answer(old_version, old_stage, false);

    std::string new_version = old_version;
    std::string new_stage = old_stage;
    if (change.set) {
        const auto v = detail::parse_semver(*change.set);
        if (!v) {
            return std::unexpected(Failure{"version.invalid",
                                           std::format("{} is not MAJOR.MINOR.PATCH (whole numbers; MINOR and PATCH "
                                                       "at most 999, MAJOR at most 2099)",
                                                       *change.set)});
        }
        new_version = detail::to_text(*v);
    }
    if (change.bump) {
        auto v = detail::parse_semver(old_version);
        if (!v) {
            return std::unexpected(Failure{"version.invalid",
                                           std::format("the version {} is not MAJOR.MINOR.PATCH: set one first "
                                                       "(square version set 0.1.0)",
                                                       old_version)});
        }
        if (*change.bump == "major") {
            *v = {v->major + 1, 0, 0};
        } else if (*change.bump == "minor") {
            *v = {v->major, v->minor + 1, 0};
        } else if (*change.bump == "patch") {
            *v = {v->major, v->minor, v->patch + 1};
        } else {
            return std::unexpected(Failure{"request.args", "version: bump major, minor or patch"});
        }
        if (!detail::parse_semver(detail::to_text(*v))) {
            return std::unexpected(Failure{"version.invalid", std::format("{} is past the largest version", detail::to_text(*v))});
        }
        new_version = detail::to_text(*v);
    }
    if (change.stage) {
        if (std::ranges::find(stages, *change.stage) == stages.end()) {
            return std::unexpected(Failure{"version.stage.unknown",
                                           std::format("{} is not a stage: prototype, pre-alpha, alpha, beta or release",
                                                       *change.stage)});
        }
        new_stage = *change.stage;
    }
    if (new_version == old_version && new_stage == old_stage) return detail::answer(old_version, old_stage, false);

    const std::filesystem::path path = ws.root / "SQ-INF" / "manifest.json";
    const auto read = detail::read_text(path);
    if (!read) return std::unexpected(Failure{"workspace.manifest.read", std::format("{}: could not be read", path.string())});
    std::string text = *read;
    const auto version_at = detail::string_member(text, "version");
    if (!version_at) {
        return std::unexpected(Failure{"workspace.manifest.version", std::format("{}: no \"version\" to change", path.string())});
    }
    if (new_stage != old_stage) {
        if (const auto stage_at = detail::string_member(text, "stage")) {
            text.replace(stage_at->first, stage_at->second - stage_at->first, new_stage);
        } else {
            // Beside the version, on its line: "version": "0.1.0", "stage": "alpha".
            text.insert(version_at->second + 1, std::format(", \"stage\": \"{}\"", new_stage));
        }
    }
    if (new_version != old_version) {
        const auto at = detail::string_member(text, "version");  // the stage may have moved it
        text.replace(at->first, at->second - at->first, new_version);
    }
    // Read back: the change is the one asked for, at the top, and nothing else moved.
    const auto parsed = sq::data::parse_json(text);
    JsonValue expected = ws.manifest;
    if (JsonValue::Object* top = expected.object_if()) {
        (*top)["version"] = JsonValue(new_version);
        if (!new_stage.empty()) (*top)["stage"] = JsonValue(new_stage);
    }
    // JsonValue has no ==: the two compared as JSON written alike (an object's
    // members sorted, as sq.data keeps them).
    const auto same = [](const JsonValue& a, const JsonValue& b) {
        const auto wa = sq::data::write_json(a, {});
        const auto wb = sq::data::write_json(b, {});
        return wa && wb && wa.text == wb.text;
    };
    if (!parsed || !same(parsed.value, expected)) {
        return std::unexpected(Failure{"workspace.manifest.version",
                                       std::format("{}: the version could not be changed in place (is \"version\" the "
                                                   "first such key?); nothing was written",
                                                   path.string())});
    }
    const std::filesystem::path temp = path.string() + ".new";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return std::unexpected(Failure{"workspace.manifest.write", std::format("{}: could not be written", temp.string())});
    }
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    if (ec) return std::unexpected(Failure{"workspace.manifest.write", std::format("{}: {}", path.string(), ec.message())});
    return detail::answer(new_version, new_stage, true);
}

}  // namespace square
