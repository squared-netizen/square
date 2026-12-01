// SPDX-License-Identifier: MIT
//
// square.modules: squared's modules (sq.data, sq.term, ...), listed and
// added to a workspace, so no one edits a build by hand to import one.
//
//   square modules             what squared has: name, what it is, whether
//                              the workspace here uses it
//   square use sq.data         the workspace uses sq.data: `import sq.data;`
//   square use --remove sq.data
//
// What squared has is its build/modules.json (squared-core 1.6.0 and
// later), from the squared a workspace builds with: --squared (a version
// installed, or a folder), else the workspace's own squared/ folder, else the
// newest installed ($PREFIX/share/squared/<version>/squared: pkg install
// squared), as the templates' sq/build/app.lua finds it.
//
// What a workspace uses is sq/build/uses.lua, which square keeps and every
// template's build reads (sq/build/app.lua adds it to build.lua's app.uses):
// build.lua is the developer's, and square never writes it.

export module square.modules;

import std;
import sq.data;
import square.workspace;

export namespace square {

/// Where square keeps a workspace's modules, from its root.
inline constexpr std::string_view uses_file = "sq/build/uses.lua";

namespace detail {

inline bool version_less(std::string_view x, std::string_view y) {
    const auto numbers = [](std::string_view v) {
        std::vector<long> out;
        long n = -1;
        for (const char c : v) {
            if (c >= '0' && c <= '9') {
                n = (n < 0 ? 0 : n * 10) + (c - '0');
            } else if (n >= 0) {
                out.push_back(n);
                n = -1;
            }
        }
        if (n >= 0) out.push_back(n);
        return out;
    };
    const auto a = numbers(x);
    const auto b = numbers(y);
    for (std::size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        const long l = i < a.size() ? a[i] : 0;
        const long r = i < b.size() ? b[i] : 0;
        if (l != r) return l < r;
    }
    return false;
}

inline std::filesystem::path squared_base() {
    const char* prefix = std::getenv("PREFIX");
    return std::filesystem::path(prefix != nullptr ? prefix : "") / "share" / "squared";
}

/// The squared to read: as sq/build/app.lua chooses it.
inline std::expected<std::filesystem::path, Failure> find_squared(const std::optional<std::string>& wanted,
                                                                  const std::optional<std::filesystem::path>& workspace,
                                                                  const std::filesystem::path& from) {
    std::error_code ec;
    const auto has_build = [&](const std::filesystem::path& root) {
        return std::filesystem::exists(root / "build" / "squared.lua", ec);
    };
    std::filesystem::path root;
    if (wanted && !wanted->empty() && !((*wanted)[0] >= '0' && (*wanted)[0] <= '9')) {
        const std::filesystem::path p(*wanted);
        root = p.is_relative() ? (workspace ? *workspace : from) / p : p;
    } else if (!wanted && workspace && has_build(*workspace / "squared")) {
        root = *workspace / "squared";
    } else {
        const std::filesystem::path base = squared_base();
        if (wanted) {
            root = base / *wanted / "squared";
            if (!has_build(root)) {
                return std::unexpected(Failure{"squared.not_installed",
                                               std::format("squared {} is not installed ({}): pkg install squared", *wanted,
                                                           root.string()),
                                               JsonValue(JsonValue::Object{{"path", JsonValue(root.string())}})});
            }
        } else {
            std::string newest;
            for (const auto& entry : std::filesystem::directory_iterator(base, ec)) {
                const std::string v = entry.path().filename().string();
                if (has_build(entry.path() / "squared") && (newest.empty() || version_less(newest, v))) newest = v;
            }
            if (newest.empty()) {
                return std::unexpected(Failure{"squared.not_found", "no squared installed: pkg install squared",
                                               JsonValue(JsonValue::Object{{"searched", JsonValue(base.string())}})});
            }
            root = base / newest / "squared";
        }
    }
    if (!has_build(root)) {
        return std::unexpected(Failure{"squared.not_found", std::format("{} is not a squared (no build/squared.lua)", root.string()),
                                       JsonValue(JsonValue::Object{{"path", JsonValue(root.string())}})});
    }
    return root;
}

/// squared's build/modules.json, read: its "modules" array.
inline std::expected<JsonValue, Failure> read_modules(const std::filesystem::path& squared) {
    const std::filesystem::path file = squared / "build" / "modules.json";
    const auto text = read_text(file);
    if (!text) {
        return std::unexpected(Failure{"squared.modules.missing",
                                       std::format("{} has no build/modules.json: squared-core 1.6.0 or later lists its modules",
                                                   squared.string()),
                                       JsonValue(JsonValue::Object{{"path", JsonValue(file.string())}})});
    }
    auto parsed = sq::data::parse_json(*text);
    const JsonValue* list = parsed ? parsed.value.find("modules") : nullptr;
    if (list == nullptr || list->array_if() == nullptr) {
        return std::unexpected(Failure{"squared.modules.invalid", std::format("{}: no modules array", file.string()),
                                       JsonValue(JsonValue::Object{{"path", JsonValue(file.string())}})});
    }
    return *list;
}

/// Whether `name` is a module's name: sq. and letters, digits or _.
inline bool module_name(std::string_view name) {
    if (!name.starts_with("sq.") || name.size() == 3) return false;
    return std::ranges::all_of(name.substr(3), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
}

/// The modules sq/build/uses.lua names, in order: every quoted module name
/// in it (square writes it as `return {"sq.data", ...}`).
inline std::vector<std::string> read_uses(const std::filesystem::path& root) {
    std::vector<std::string> out;
    const auto text = read_text(root / uses_file);
    if (!text) return out;
    std::size_t at = 0;
    while ((at = text->find('"', at)) != std::string::npos) {
        const std::size_t end = text->find('"', at + 1);
        if (end == std::string::npos) break;
        const std::string name = text->substr(at + 1, end - at - 1);
        if (module_name(name) && std::ranges::find(out, name) == out.end()) out.push_back(name);
        at = end + 1;
    }
    return out;
}

inline std::expected<void, Failure> write_uses(const std::filesystem::path& root, const std::vector<std::string>& uses) {
    std::string text =
        "-- sq/build/uses.lua: squared's modules this workspace uses. Kept by square:\n"
        "-- `square use sq.data` adds one, `square use --remove sq.data` takes it away,\n"
        "-- `square modules` lists what there is. Every template's build adds these to\n"
        "-- build.lua's app.uses (sq/build/app.lua).\n"
        "return {\n";
    for (const auto& u : uses) text += std::format("  \"{}\",\n", u);
    text += "}\n";
    const std::filesystem::path file = root / uses_file;
    const std::filesystem::path temp = root / (std::string(uses_file) + ".new");
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) {
            return std::unexpected(Failure{"workspace.write", std::format("could not write {}", temp.string()),
                                           JsonValue(JsonValue::Object{{"path", JsonValue(temp.string())}})});
        }
    }
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        return std::unexpected(Failure{"workspace.write", std::format("could not write {}", file.string()),
                                       JsonValue(JsonValue::Object{{"path", JsonValue(file.string())}})});
    }
    return {};
}

/// What kind of program the workspace makes, from its template: "screen"
/// (an Android app), "terminal", or "" (a template square does not know).
inline std::string workspace_kind(const Workspace& ws) {
    const JsonValue* section = square_section(ws.manifest);
    const JsonValue* made = section != nullptr ? section->find("made_from") : nullptr;
    const std::string id = text_of(made != nullptr ? made->find("template") : nullptr);
    const std::string_view bare = std::string_view(id).substr(0, id.find('@'));
    if (bare.starts_with("template.android")) return "screen";
    if (bare.starts_with("template.terminal") || bare.starts_with("template.term.") || bare.starts_with("template.sq_tui")) {
        return "terminal";
    }
    return "";
}

inline bool kind_fits(const JsonValue& module, std::string_view kind) {
    if (kind.empty()) return true;
    const JsonValue* kinds = module.find("kinds");
    if (kinds == nullptr || kinds->array_if() == nullptr) return true;
    return std::ranges::any_of(*kinds->array_if(), [&](const JsonValue& k) { return text_of(&k) == kind; });
}

inline JsonValue strings(const std::vector<std::string>& list) {
    JsonValue::Array out;
    for (const auto& s : list) out.emplace_back(s);
    return JsonValue(std::move(out));
}

}  // namespace detail

/// squared's modules, and (in a workspace) which it uses.
inline Answer modules(const std::optional<Workspace>& ws, const std::optional<std::string>& squared,
                      const std::filesystem::path& from) {
    const auto root = detail::find_squared(squared, ws ? std::optional(ws->root) : std::nullopt, from);
    if (!root) return std::unexpected(root.error());
    const auto list = detail::read_modules(*root);
    if (!list) return std::unexpected(list.error());
    const std::vector<std::string> uses = ws ? detail::read_uses(ws->root) : std::vector<std::string>{};
    const std::string kind = ws ? detail::workspace_kind(*ws) : std::string();
    JsonValue::Array out;
    for (const auto& m : *list->array_if()) {
        const std::string name = detail::text_of(m.find("name"));
        JsonValue::Object entry = m.object_if() != nullptr ? *m.object_if() : JsonValue::Object{};
        if (ws) {
            entry.insert_or_assign("used", JsonValue(std::ranges::find(uses, name) != uses.end()));
            entry.insert_or_assign("fits", JsonValue(detail::kind_fits(m, kind)));
        }
        out.emplace_back(std::move(entry));
    }
    JsonValue::Object result{{"squared", JsonValue(root->string())}, {"modules", JsonValue(std::move(out))}};
    if (ws) {
        result.emplace("workspace", JsonValue(ws->root.string()));
        result.emplace("kind", JsonValue(kind));
        result.emplace("uses", detail::strings(uses));
    }
    return JsonValue(std::move(result));
}

/// The workspace uses `names` too (or, with `remove`, no longer): its
/// sq/build/uses.lua, rewritten. Each added name must be one of squared's
/// modules, of the workspace's kind (sq.gui is not a terminal program's).
inline Answer use(const Workspace& ws, const std::vector<std::string>& names, bool remove,
                  const std::optional<std::string>& squared, const std::filesystem::path& from) {
    if (names.empty()) return std::unexpected(Failure{"request.args", "use: one module or more (sq.data)"});
    std::vector<std::string> uses = detail::read_uses(ws.root);
    std::vector<std::string> changed;
    std::vector<std::string> already;
    if (remove) {
        for (const auto& n : names) {
            const auto at = std::ranges::find(uses, n);
            if (at == uses.end()) {
                already.push_back(n);
            } else {
                uses.erase(at);
                changed.push_back(n);
            }
        }
    } else {
        const auto root = detail::find_squared(squared, ws.root, from);
        if (!root) return std::unexpected(root.error());
        const auto list = detail::read_modules(*root);
        if (!list) return std::unexpected(list.error());
        const std::string kind = detail::workspace_kind(ws);
        for (const auto& n : names) {
            const JsonValue* found = nullptr;
            for (const auto& m : *list->array_if()) {
                if (detail::text_of(m.find("name")) == n) found = &m;
            }
            if (found == nullptr) {
                JsonValue::Array known;
                for (const auto& m : *list->array_if()) known.emplace_back(detail::text_of(m.find("name")));
                return std::unexpected(Failure{"squared.module.unknown",
                                               std::format("{} is not one of squared's modules (square modules lists them)", n),
                                               JsonValue(JsonValue::Object{{"module", JsonValue(n)},
                                                                           {"modules", JsonValue(std::move(known))}})});
            }
            if (!detail::kind_fits(*found, kind)) {
                return std::unexpected(Failure{"squared.module.kind",
                                               std::format("{} is for an app with a screen, and this workspace makes a {} program",
                                                           n, kind),
                                               JsonValue(JsonValue::Object{{"module", JsonValue(n)}, {"kind", JsonValue(kind)}})});
            }
            if (std::ranges::find(uses, n) != uses.end()) {
                already.push_back(n);
            } else {
                uses.push_back(n);
                changed.push_back(n);
            }
        }
    }
    if (!changed.empty()) {
        if (auto written = detail::write_uses(ws.root, uses); !written) return std::unexpected(written.error());
    }
    return JsonValue(JsonValue::Object{
        {"workspace", JsonValue(ws.root.string())},
        {"file", JsonValue(std::string(uses_file))},
        {remove ? "removed" : "added", detail::strings(changed)},
        {remove ? "not_used" : "already", detail::strings(already)},
        {"uses", detail::strings(uses)},
    });
}

}  // namespace square
