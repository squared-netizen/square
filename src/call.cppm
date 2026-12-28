// SPDX-License-Identifier: MIT
//
// square.call: the SDK's tool protocol (squared's docs/developer/sdk-tools.md;
// square's spec §5). One JSON request, one JSON response:
//
//   {"sq": 1, "command": "where", "args": {"role": "layouts", "workspace": "..."}}
//   {"sq": 1, "ok": true, "result": {"role": "layouts", "path": "sq_app/layouts"}}
//   {"sq": 1, "ok": false, "error": {"code": "workspace.role.unknown", "message": "...", "detail": {...}}}
//
// The same answers people get as words (tools/square.cpp).

export module square.call;

import std;
import sq.data;
import square.workspace;
import square.resources;
import square.survey;
import square.cartridge;
import square.modules;
import square.change;
import square.version;

export namespace square {

inline constexpr std::string_view tool_version = "0.10.0";

/// What square answers: its commands and their arguments.
inline JsonValue describe() {
    const auto command = [](std::string_view name, std::string_view args, std::string_view does) {
        return JsonValue(JsonValue::Object{{"name", JsonValue(name)}, {"args", JsonValue(args)}, {"does", JsonValue(does)}});
    };
    return JsonValue(JsonValue::Object{
        {"tool", JsonValue("square")},
        {"version", JsonValue(tool_version)},
        {"protocol", JsonValue(std::int64_t{1})},
        {"commands", JsonValue(JsonValue::Array{
                         command("info", "{workspace?}", "the workspace: id, title, what it was made from, its roles"),
                         command("where", "{role, workspace?}", "a role's path, relative to the workspace"),
                         command("owner", "{path, workspace?}", "a path's class and origin, and whether it changed"),
                         command("verify", "{workspace?}", "every listed path that changed or went missing"),
                         command("roles", "{workspace?}", "each role: its path, whether it is there, its files and their class"),
                         command("find", "{dir?}", "the workspaces under a folder (here by default), exploded or .sq, newest first"),
                         command("pack", "{workspace?, out?}", "the workspace into a new .sq (build/ left out), through sqdrive"),
                         command("explode", "{cartridge, into?}", "a .sq workspace out as a folder, into/<name> (here by default)"),
                         command("resources", "{kind?, search?}", "the templates, kits, packages and assets on the search path"),
                         command("show", "{id, search?}", "one resource (id or id@version): what it is and needs"),
                         command("modules", "{workspace?, squared?}",
                                 "squared's modules (its build/modules.json): name, summary, kinds; in a workspace, which it uses"),
                         command("use", "{names, remove?, workspace?, squared?}",
                                 "the workspace uses these modules too (or, remove: true, no longer): sq/build/uses.lua"),
                         command("add", "{id, plan?, on_conflict?, sqpg?, workspace?}",
                                 "a kit or package added (§6): sqpg makes it, its files are planned, then moved in as one "
                                 "transaction; plan: true only plans; on_conflict: mine, theirs or beside (.new)"),
                         command("version", "{set?, bump?, stage?, workspace?}",
                                 "the version and stage (SQ-INF/manifest.json) and Android's versionCode; set: 1.4.2, "
                                 "bump: major, minor or patch, stage: prototype, pre-alpha, alpha, beta or release"),
                         command("describe", "{}", "this"),
                     })},
    });
}

namespace detail {

inline JsonValue response_ok(JsonValue result) {
    return JsonValue(JsonValue::Object{{"sq", JsonValue(std::int64_t{1})}, {"ok", JsonValue(true)}, {"result", std::move(result)}});
}

inline JsonValue response_error(const Failure& f) {
    return JsonValue(JsonValue::Object{
        {"sq", JsonValue(std::int64_t{1})},
        {"ok", JsonValue(false)},
        {"error", JsonValue(JsonValue::Object{{"code", JsonValue(f.code)}, {"message", JsonValue(f.message)}, {"detail", f.detail}})},
    });
}

/// sq: 1, as a signed or an unsigned number (sq.data keeps a positive one as unsigned).
inline bool is_one(const JsonValue* sq) {
    if (sq == nullptr) return false;
    if (const auto* u = sq->unsigned_integer_if()) return *u == 1;
    if (const auto* i = sq->signed_integer_if()) return *i == 1;
    return false;
}

inline std::optional<std::string> arg(const JsonValue* args, std::string_view name) {
    const JsonValue* value = args != nullptr ? args->find(name) : nullptr;
    const std::string* s = value != nullptr ? value->string_if() : nullptr;
    return s != nullptr ? std::optional<std::string>(*s) : std::nullopt;
}

}  // namespace detail

/// One command, by name, with its arguments: what both `call` and the words run.
inline Answer run(std::string_view command, const JsonValue* args, const std::filesystem::path& from) {
    if (command == "describe") return describe();
    if (command == "resources") return resources(detail::arg(args, "search"), detail::arg(args, "kind"));
    if (command == "explode") {
        const auto cart = detail::arg(args, "cartridge");
        if (!cart) return std::unexpected(Failure{"request.args", "explode: args.cartridge, a .sq file"});
        const auto into = detail::arg(args, "into");
        const auto at = [&](const std::string& p) { return std::filesystem::path(p).is_relative() ? from / p : std::filesystem::path(p); };
        return explode(at(*cart), into ? at(*into) : from);
    }
    if (command == "find") {
        const auto dir = detail::arg(args, "dir");
        return find(dir ? std::filesystem::path(*dir).is_relative() ? from / *dir : std::filesystem::path(*dir) : from);
    }
    if (command == "show") {
        const auto id = detail::arg(args, "id");
        if (!id) return std::unexpected(Failure{"request.args", "show: args.id, a resource's id"});
        return show(detail::arg(args, "search"), *id);
    }
    const auto given = detail::arg(args, "workspace");
    auto ws = open_workspace(given ? std::optional<std::filesystem::path>(*given) : std::nullopt, from);
    // A change a crash interrupted is undone before anything else (§6), and
    // the workspace read again as it is now.
    if (ws && recover(ws->root)) ws = open_workspace(ws->root, from);
    if (command == "modules") {
        // Outside a workspace too: what squared has (unless one was named).
        if (!ws && given) return std::unexpected(ws.error());
        return modules(ws ? std::optional<Workspace>(*ws) : std::nullopt, detail::arg(args, "squared"), from);
    }
    if (!ws) return std::unexpected(ws.error());
    if (command == "add") {
        const auto id = detail::arg(args, "id");
        if (!id) return std::unexpected(Failure{"request.args", "add: args.id, a kit's or package's id"});
        AddOptions options;
        const JsonValue* plan = args->find("plan");
        options.plan_only = plan != nullptr && plan->boolean_if() != nullptr && *plan->boolean_if();
        if (const auto on = detail::arg(args, "on_conflict")) {
            if (*on == "mine") {
                options.on_conflict = OnConflict::mine;
            } else if (*on == "theirs") {
                options.on_conflict = OnConflict::theirs;
            } else if (*on == "beside") {
                options.on_conflict = OnConflict::beside;
            } else {
                return std::unexpected(Failure{"request.args", "add: on_conflict is mine, theirs or beside"});
            }
        }
        if (const auto program = detail::arg(args, "sqpg")) {
            options.sqpg = *program;
        } else if (const char* env = std::getenv("SQPG"); env != nullptr && *env != '\0') {
            options.sqpg = env;
        }
        return add(*ws, *id, options);
    }
    if (command == "use") {
        std::vector<std::string> names;
        const JsonValue* list = args != nullptr ? args->find("names") : nullptr;
        if (list == nullptr || list->array_if() == nullptr) {
            return std::unexpected(Failure{"request.args", "use: args.names, a list of modules ([\"sq.data\"])"});
        }
        for (const auto& n : *list->array_if()) {
            const std::string* name = n.string_if();
            if (name == nullptr) return std::unexpected(Failure{"request.args", "use: args.names holds module names"});
            names.push_back(*name);
        }
        const JsonValue* remove = args->find("remove");
        const bool removing = remove != nullptr && remove->boolean_if() != nullptr && *remove->boolean_if();
        return use(*ws, names, removing, detail::arg(args, "squared"), from);
    }
    if (command == "version") {
        return version(*ws, VersionChange{.set = detail::arg(args, "set"),
                                          .bump = detail::arg(args, "bump"),
                                          .stage = detail::arg(args, "stage")});
    }
    if (command == "info") return info(*ws);
    if (command == "verify") return verify(*ws);
    if (command == "roles") return roles(*ws);
    if (command == "pack") {
        const auto out = detail::arg(args, "out");
        return pack(*ws, out ? std::optional<std::filesystem::path>(std::filesystem::path(*out).is_relative() ? from / *out
                                                                                                             : std::filesystem::path(*out))
                             : std::nullopt);
    }
    if (command == "where") {
        const auto role = detail::arg(args, "role");
        if (!role) return std::unexpected(Failure{"request.args", "where: args.role, a role's name"});
        return where(*ws, *role);
    }
    if (command == "owner") {
        const auto path = detail::arg(args, "path");
        if (!path) return std::unexpected(Failure{"request.args", "owner: args.path, a path in the workspace"});
        return owner(*ws, *path, from);
    }
    JsonValue::Array known;
    for (const char* name : {"info", "where", "owner", "verify", "roles", "find", "pack", "explode", "resources", "show", "modules", "use", "add", "version", "describe"}) {
        known.emplace_back(name);
    }
    return std::unexpected(Failure{"request.command.unknown", std::format("square answers no command {}", command),
                                   JsonValue(JsonValue::Object{{"commands", JsonValue(std::move(known))}})});
}

/// A request, as a JsonValue, into its response: libsquare's call, in
/// process, for sqpg and sqgui. `from` is the folder a relative path or the
/// search for the workspace starts from.
inline JsonValue call(const JsonValue& request, const std::filesystem::path& from) {
    if (!detail::is_one(request.find("sq"))) {
        return detail::response_error({"request.protocol", "not an SDK request (sq: 1)"});
    }
    const JsonValue* command = request.find("command");
    if (command == nullptr || command->string_if() == nullptr) {
        return detail::response_error({"request.command", "no command"});
    }
    const Answer answer = run(*command->string_if(), request.find("args"), from);
    return answer ? detail::response_ok(*answer) : detail::response_error(answer.error());
}

/// A whole request, as text, into its response (`square call`).
inline JsonValue call(std::string_view request, const std::filesystem::path& from) {
    const auto parsed = sq::data::parse_json(request);
    if (!parsed) return detail::response_error({"request.json", "the request is not JSON"});
    return call(parsed.value, from);
}
/// The same, from a std::string (which would convert to either of the two).
inline JsonValue call(const std::string& request, const std::filesystem::path& from) {
    return call(std::string_view(request), from);
}

}  // namespace square
