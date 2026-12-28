// SPDX-License-Identifier: MIT
//
// square: the one tool that knows what a workspace is (docs/spec.md). Phase
// 1, read: the questions, as words for people and as one JSON call for
// programs (`square call`), the same answers either way (§5).
//
//   square info                       what this workspace is
//   square where ROLE                 a role's path: app, android, layouts, ...
//   square owner PATH                 a path's class, origin, and whether it changed
//   square verify                     what changed since it was written
//   square roles                      each role: its path, its files and their class
//   square find [DIR]                 the workspaces under DIR (here): exploded or .sq
//   square pack [OUT]                 this workspace into a new .sq (build/ left out)
//   square explode CART [DIR]         a .sq workspace out as a folder, DIR/<name>
//   square resources [KIND]           templates, kits, packages and assets found
//   square show ID[@VERSION]          one of them: what it is and needs
//   square modules                    squared's modules, and which this workspace uses
//   square use MODULE...              the workspace uses them too: import sq.data;
//   square use --remove MODULE...     and no longer
//   square add ID [--plan]            a kit or package added: its files, and the template's it
//                                     changes, as sqpg makes them
//     [--mine|--theirs|--beside]      a path it has already with other bytes: kept, replaced,
//                                     or theirs written beside as .new (else refused)
//   square version                    the version, the stage, and Android's versionCode
//   square version set 1.4.2          a version of its own
//   square version bump PART          major, minor or patch up one
//   square version stage STAGE        prototype, pre-alpha, alpha, beta or release
//   square call < REQUEST.json        one request, one response (the SDK's protocol)
//   square describe                   what it answers
//
//   --workspace DIR   that workspace, rather than the one here or above
//   --resources PATH  search PATH[:PATH...] for resources ($SQUARE_RESOURCES)
//   --squared V|DIR   modules, use: that squared (a version installed, or a folder)
//   --json            the answer as JSON (the call's result)

#include <stdio.h>  // stderr, stdout: macros, which import std does not bring

import std;
import sq.data;
import square.workspace;
import square.call;

namespace {

int usage(std::FILE* out = stderr, int status = 2) {
    std::println(out,
                 "usage: square [--workspace DIR] [--json] info\n"
                 "       square [--workspace DIR] [--json] where ROLE\n"
                 "       square [--workspace DIR] [--json] owner PATH\n"
                 "       square [--workspace DIR] [--json] verify\n"
                 "       square [--workspace DIR] [--json] roles\n"
                 "       square [--json] find [DIR]\n"
                 "       square [--workspace DIR] [--json] pack [OUT]\n"
                 "       square [--json] explode CART [DIR]\n"
                 "       square [--resources PATH] [--json] resources [KIND]\n"
                 "       square [--resources PATH] [--json] show ID[@VERSION]\n"
                 "       square [--workspace DIR] [--squared V|DIR] [--json] modules\n"
                 "       square [--workspace DIR] [--squared V|DIR] [--json] use [--remove] MODULE...\n"
                 "       square [--workspace DIR] [--json] add ID [--plan] [--mine|--theirs|--beside]\n"
                 "       square [--workspace DIR] [--json] version [set VERSION | bump PART | stage STAGE]\n"
                 "       square call < REQUEST.json\n"
                 "       square describe\n"
                 "       square --help | --version");
    return status;
}

std::string text(const sq::data::JsonValue* value) {
    const std::string* s = value != nullptr ? value->string_if() : nullptr;
    return s != nullptr ? *s : std::string();
}

std::string json(const sq::data::JsonValue& value, bool pretty) {
    auto written = sq::data::write_json(value, {.pretty = pretty});
    return written ? written.text : std::string("{}");
}

/// The answer as words: what a person asked for, and nothing a program needs.
void say(std::string_view command, const sq::data::JsonValue& r) {
    if (command == "where") {
        std::println("{}", text(r.find("path")));
    } else if (command == "owner") {
        const sq::data::JsonValue* changed = r.find("changed");
        const bool was_changed = changed != nullptr && changed->boolean_if() != nullptr && *changed->boolean_if();
        const std::string origin = text(r.find("origin"));
        std::println("{}  {}{}{}", text(r.find("path")), text(r.find("class")),
                     origin.empty() ? "" : "  from " + origin, was_changed ? "  (changed since written)" : "");
    } else if (command == "version") {
        const sq::data::JsonValue* stage = r.find("stage");
        const sq::data::JsonValue* code = r.find("version_code");
        const auto* n = code != nullptr ? code->signed_integer_if() : nullptr;
        const auto* u = code != nullptr ? code->unsigned_integer_if() : nullptr;
        const long long number = n != nullptr ? static_cast<long long>(*n) : u != nullptr ? static_cast<long long>(*u) : 0;
        const sq::data::JsonValue* changed = r.find("changed");
        const bool now = changed != nullptr && changed->boolean_if() != nullptr && *changed->boolean_if();
        std::println("{}{} {}", now ? "now " : "", text(r.find("version")),
                     stage != nullptr && stage->string_if() != nullptr ? *stage->string_if() : "(no stage)");
        std::println("  Android versionCode {}; the build adds the commit to versionName", number);
    } else if (command == "info") {
        std::println("{}  {} {}{}", text(r.find("title")), text(r.find("id")), text(r.find("version")),
                     r.find("stage") != nullptr && r.find("stage")->string_if() != nullptr
                         ? " " + *r.find("stage")->string_if()
                         : std::string());
        if (const sq::data::JsonValue* made = r.find("made_from")) {
            std::println("  template   {}", text(made->find("template")));
            for (const char* list : {"kits", "packages"}) {
                const sq::data::JsonValue* items = made->find(list);
                if (items == nullptr || items->array_if() == nullptr || items->array_if()->empty()) continue;
                std::string joined;
                for (const auto& item : *items->array_if()) joined += (joined.empty() ? "" : ", ") + text(&item);
                std::println("  {:<10} {}", list, joined);
            }
            std::println("  generator  {}", text(made->find("generator")));
        }
        if (const sq::data::JsonValue* roles = r.find("roles"); roles != nullptr && roles->object_if() != nullptr) {
            for (const auto& [role, path] : *roles->object_if()) std::println("  {:<10} {}", role, text(&path));
        }
        if (const sq::data::JsonValue* holds = r.find("holds"); holds != nullptr && holds->array_if() != nullptr) {
            for (const auto& h : *holds->array_if()) {
                const sq::data::JsonValue* found = h.find("found");
                const bool there = found != nullptr && found->boolean_if() != nullptr && *found->boolean_if();
                std::println("  holds      {}{}", text(h.find("path")), there ? "" : "  (not a workspace)");
            }
        }
        if (const std::string inside = text(r.find("inside")); !inside.empty()) {
            std::println("  inside     {}", inside);
        }
    } else if (command == "verify") {
        const sq::data::JsonValue* findings = r.find("findings");
        const auto* list = findings != nullptr ? findings->array_if() : nullptr;
        if (list == nullptr || list->empty()) {
            std::println("nothing changed since it was written");
            return;
        }
        for (const auto& f : *list) {
            const sq::data::JsonValue* overwrites = f.find("update_overwrites");
            const bool generated = overwrites != nullptr && overwrites->boolean_if() != nullptr && *overwrites->boolean_if();
            const std::string state = text(f.find("state"));
            const std::string cls = text(f.find("class"));
            if (generated) {
                std::println("{:<8} {}  ({}; an update would overwrite it)", state, text(f.find("path")), cls);
            } else {
                // The developer's: edited or removed on purpose, as seeded means.
                std::println("{:<8} {}  ({}: yours)", state == "changed" ? "edited" : state, text(f.find("path")), cls);
            }
        }
    } else if (command == "roles") {
        const sq::data::JsonValue* roles = r.find("roles");
        if (roles == nullptr || roles->object_if() == nullptr || roles->object_if()->empty()) {
            std::println("no roles (the workspace's manifest names none)");
            return;
        }
        for (const auto& [role, entry] : *roles->object_if()) {
            const sq::data::JsonValue* files = entry.find("files");
            const std::size_t count = files != nullptr && files->array_if() != nullptr ? files->array_if()->size() : 0;
            const std::string form = text(entry.find("form"));
            const sq::data::JsonValue* cut = entry.find("truncated");
            const bool truncated = cut != nullptr && cut->boolean_if() != nullptr && *cut->boolean_if();
            std::println("{:<10} {:<24} {}", role, text(entry.find("path")),
                         form == "missing" ? std::string("(not there)")
                                           : std::format("{} file{}{}", count, count == 1 ? "" : "s",
                                                         truncated ? " (and more)" : ""));
        }
    } else if (command == "pack") {
        std::println("{}  ({} bytes; left out: build)", text(r.find("cartridge")),
                     json(r.find("bytes") != nullptr ? *r.find("bytes") : sq::data::JsonValue(std::int64_t{0}), false));
    } else if (command == "explode") {
        std::println("{}  ({} files)", text(r.find("workspace")),
                     json(r.find("files") != nullptr ? *r.find("files") : sq::data::JsonValue(std::int64_t{0}), false));
    } else if (command == "find") {
        const sq::data::JsonValue* list = r.find("workspaces");
        if (list == nullptr || list->array_if() == nullptr || list->array_if()->empty()) {
            std::println("no workspaces under {}", text(r.find("folder")));
        } else {
            for (const auto& w : *list->array_if()) {
                // A held workspace (§2.4) is indented under the one holding it.
                const bool held = !text(w.find("inside")).empty();
                std::println("{}{:<10} {:<24} {:<9} {}", held ? "  " : "", text(w.find("form")), text(w.find("id")),
                             text(w.find("version")), text(w.find("path")));
            }
        }
        if (const sq::data::JsonValue* problems = r.find("problems"); problems != nullptr && problems->array_if() != nullptr) {
            for (const auto& p : *problems->array_if()) {
                std::println(stderr, "square: could not read {}: {}", text(p.find("path")), text(p.find("message")));
            }
        }
    } else if (command == "resources") {
        const sq::data::JsonValue* list = r.find("resources");
        if (list != nullptr && list->array_if() != nullptr) {
            for (const auto& c : *list->array_if()) {
                std::println("{:<9} {:<26} {:<9} {}", text(c.find("kind")), text(c.find("id")), text(c.find("version")),
                             text(c.find("title")));
            }
        }
        if (list == nullptr || list->array_if() == nullptr || list->array_if()->empty()) {
            std::println("no resources found (search: --resources PATH or $SQUARE_RESOURCES)");
        }
        if (const sq::data::JsonValue* problems = r.find("problems"); problems != nullptr && problems->array_if() != nullptr) {
            for (const auto& p : *problems->array_if()) {
                std::println(stderr, "square: refused {}: {}", text(p.find("path")), text(p.find("message")));
            }
        }
    } else if (command == "show") {
        std::println("{} {}  {}  {}", text(r.find("id")), text(r.find("version")), text(r.find("kind")), text(r.find("title")));
        if (const std::string d = text(r.find("description")); !d.empty()) std::println("  {}", d);
        for (const char* key : {"requires", "requires_features"}) {
            const sq::data::JsonValue* v = r.find(key);
            if (v == nullptr || v->is_null()) continue;
            if (v->array_if() != nullptr && v->array_if()->empty()) continue;
            if (v->object_if() != nullptr && v->object_if()->empty()) continue;
            std::println("  {:<9} {}", std::string_view(key) == "requires" ? "requires" : "features", json(*v, false));
        }
        const sq::data::JsonValue* files = r.find("files");
        std::println("  files     {}", files != nullptr ? json(*files, false) : "?");
        std::println("  path      {}", text(r.find("path")));
    } else if (command == "modules") {
        const sq::data::JsonValue* list = r.find("modules");
        const bool in_workspace = r.find("workspace") != nullptr;
        if (list != nullptr && list->array_if() != nullptr) {
            for (const auto& m : *list->array_if()) {
                const auto flag = [&](const char* key) {
                    const sq::data::JsonValue* v = m.find(key);
                    return v != nullptr && v->boolean_if() != nullptr && *v->boolean_if();
                };
                const std::string mark = !in_workspace ? "" : flag("used") ? "* " : flag("fits") ? "  " : "- ";
                std::println("{}{:<16} {}", mark, text(m.find("name")), text(m.find("summary")));
            }
        }
        std::println("{}squared: {}", in_workspace ? "\n* used here (square use --remove NAME), - not for a " +
                                                         text(r.find("kind")) + " program\n"
                                                   : "\n",
                     text(r.find("squared")));
    } else if (command == "use") {
        const auto joined = [&](const char* key) {
            std::string out;
            const sq::data::JsonValue* v = r.find(key);
            if (v != nullptr && v->array_if() != nullptr) {
                for (const auto& n : *v->array_if()) out += (out.empty() ? "" : ", ") + text(&n);
            }
            return out;
        };
        if (const sq::data::JsonValue* added = r.find("added"); added != nullptr && added->array_if() != nullptr) {
            for (const auto& n : *added->array_if()) std::println("uses {} now: import {};", text(&n), text(&n));
        }
        if (const std::string removed = joined("removed"); !removed.empty()) std::println("no longer uses {}", removed);
        if (const std::string already = joined("already"); !already.empty()) std::println("already uses {}", already);
        if (const std::string unused = joined("not_used"); !unused.empty()) {
            std::println("{} not in sq/build/uses.lua (one build.lua's app.uses names is yours to take out)", unused);
        }
        const std::string all = joined("uses");
        std::println("{}: {}", text(r.find("file")), all.empty() ? "none" : all);
    } else if (command == "add") {
        const auto each = [&](const char* key, std::string_view said) {
            const sq::data::JsonValue* list = r.find(key);
            if (list == nullptr || list->array_if() == nullptr) return;
            for (const auto& p : *list->array_if()) std::println("  {:9}{}", said, text(&p));
        };
        const sq::data::JsonValue* applied = r.find("applied");
        const bool done = applied != nullptr && applied->boolean_if() != nullptr && *applied->boolean_if();
        std::println("{} {}", done ? "added" : "would add", text(r.find("id")));
        each("add", "new");
        each("update", "update");
        each("same", "same");
        each("conflicts", "conflict");
    } else {
        std::println("{}", json(r, true));
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string_view> args(argv + 1, argv + argc);
    std::optional<std::string> workspace;
    std::optional<std::string> resource_path;
    std::optional<std::string> squared;
    bool as_json = false;
    bool remove = false;
    bool plan = false;
    std::optional<std::string> on_conflict;
    std::vector<std::string_view> words;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--help" || args[i] == "-h" || args[i] == "help") return usage(stdout, 0);
        // square's own version; `square version` is the workspace's (square.version).
        if (args[i] == "--version") {
            std::println("square {}", square::tool_version);
            return 0;
        }
        if (args[i] == "--json") {
            as_json = true;
        } else if (args[i] == "--workspace") {
            if (i + 1 >= args.size()) return usage();
            workspace = std::string(args[++i]);
        } else if (args[i] == "--remove") {
            remove = true;
        } else if (args[i] == "--plan") {
            plan = true;
        } else if (args[i] == "--mine" || args[i] == "--theirs" || args[i] == "--beside") {
            on_conflict = std::string(args[i].substr(2));
        } else if (args[i] == "--squared") {
            if (i + 1 >= args.size()) return usage();
            squared = std::string(args[++i]);
        } else if (args[i] == "--resources") {
            if (i + 1 >= args.size()) return usage();
            resource_path = std::string(args[++i]);
        } else if (args[i].starts_with("--")) {
            return usage();
        } else {
            words.push_back(args[i]);
        }
    }
    if (words.empty()) return usage();
    const std::filesystem::path here = std::filesystem::current_path();
    const std::string_view command = words[0];

    if (command == "call") {
        const std::string request((std::istreambuf_iterator<char>(std::cin)), {});
        const sq::data::JsonValue response = square::call(request, here);
        std::println("{}", json(response, false));
        const sq::data::JsonValue* ok = response.find("ok");
        return ok != nullptr && ok->boolean_if() != nullptr && *ok->boolean_if() ? 0 : 1;
    }

    sq::data::JsonValue::Object request_args;
    if (workspace) request_args.emplace("workspace", sq::data::JsonValue(*workspace));
    if (resource_path) request_args.emplace("search", sq::data::JsonValue(*resource_path));
    if (squared) request_args.emplace("squared", sq::data::JsonValue(*squared));
    if (remove && command != "use") return usage();
    if ((plan || on_conflict) && command != "add") return usage();
    if (command == "where" || command == "owner" || command == "show") {
        if (words.size() != 2) return usage();
        request_args.emplace(command == "where" ? "role" : command == "owner" ? "path" : "id", sq::data::JsonValue(words[1]));
    } else if (command == "pack") {
        if (words.size() > 2) return usage();
        if (words.size() == 2) request_args.emplace("out", sq::data::JsonValue(words[1]));
    } else if (command == "explode") {
        if (words.size() < 2 || words.size() > 3) return usage();
        request_args.emplace("cartridge", sq::data::JsonValue(words[1]));
        if (words.size() == 3) request_args.emplace("into", sq::data::JsonValue(words[2]));
    } else if (command == "use") {
        if (words.size() < 2) return usage();
        sq::data::JsonValue::Array names;
        for (std::size_t i = 1; i < words.size(); ++i) names.emplace_back(words[i]);
        request_args.emplace("names", sq::data::JsonValue(std::move(names)));
        if (remove) request_args.emplace("remove", sq::data::JsonValue(true));
    } else if (command == "add") {
        if (words.size() != 2) return usage();
        request_args.emplace("id", sq::data::JsonValue(words[1]));
        if (plan) request_args.emplace("plan", sq::data::JsonValue(true));
        if (on_conflict) request_args.emplace("on_conflict", sq::data::JsonValue(*on_conflict));
    } else if (command == "version") {
        if (words.size() == 3 && (words[1] == "set" || words[1] == "bump" || words[1] == "stage")) {
            request_args.emplace(std::string(words[1]), sq::data::JsonValue(words[2]));
        } else if (words.size() != 1) {
            return usage();
        }
    } else if (command == "resources" || command == "find") {
        if (words.size() > 2) return usage();
        if (words.size() == 2) request_args.emplace(command == "find" ? "dir" : "kind", sq::data::JsonValue(words[1]));
    } else if (words.size() != 1) {
        return usage();
    }
    const sq::data::JsonValue args_value(std::move(request_args));
    const square::Answer answer = square::run(command, &args_value, here);
    if (!answer) {
        std::println(stderr, "square: {}", answer.error().message);
        if (as_json) std::println(stderr, "{}", json(answer.error().detail, false));
        return 1;
    }
    if (as_json || command == "describe") {
        std::println("{}", json(*answer, true));
    } else {
        say(command, *answer);
    }
    // verify composes into a check: non-zero when a generated file changed
    // or went missing (what an update would undo), not for the developer's
    // own edits to seeded files.
    if (command == "verify") {
        const sq::data::JsonValue* conflicts = answer->find("conflicts");
        const auto* n = conflicts != nullptr ? conflicts->signed_integer_if() : nullptr;
        const auto* u = conflicts != nullptr ? conflicts->unsigned_integer_if() : nullptr;
        return (n != nullptr && *n > 0) || (u != nullptr && *u > 0) ? 1 : 0;
    }
    return 0;
}
