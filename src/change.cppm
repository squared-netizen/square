// SPDX-License-Identifier: MIT
//
// square.change: a kit or a package added to a workspace (docs/spec.md §6,
// phase 4), in three steps, nothing written until the third:
//
// 1. Plan. squared-pg's engine writes the files (instantiation and
//    parameters exist once, there): sqpg makes the workspace twice, outside
//    it, as it is (its template and kits) and with the one added. A path
//    the second has that the first has not, or has with other bytes, is in
//    the plan: the added one's own files, and the template's files it
//    changes (an integration area: app.include, the README's kits). One the
//    workspace has not is new; one it has as the second has it, the same;
//    one it has as it was made (its sha256 in SQ-INF/files.json, or as the
//    first has it), an update; any other, edited here, a conflict.
// 2. Decide. A conflict is refused unless the call says what to do with
//    every one: keep mine, take theirs, or write theirs beside as .new.
// 3. Apply, as a transaction. The plan is recorded in
//    .squared/journal/<txn>.json with .squared/lock held; each file is
//    renamed into place (what it replaces kept in the staging folder), the
//    manifest and the table last. recover() (every write runs it first)
//    undoes a journal a crash left: the workspace as it was.

module;

#include <stdio.h>  // popen, pclose

export module square.change;

import std;
import sq.data;
import square.workspace;

export namespace square {

/// What to do with a conflict: refuse (the default), keep the workspace's
/// file, take the added one's, or write the added one's beside it as .new.
enum class OnConflict : std::uint8_t { refuse, mine, theirs, beside };

struct AddOptions {
    bool plan_only = false;
    OnConflict on_conflict = OnConflict::refuse;
    std::string sqpg = "sqpg";  ///< the program: args.sqpg, else $SQPG, else sqpg on PATH
};

namespace detail {

namespace fs = std::filesystem;

inline std::string shell_quoted(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    return out + "'";
}

/// A command's output and exit status.
inline std::pair<int, std::string> run_program(const std::string& command) {
    std::string out;
    FILE* pipe = ::popen((command + " 2>&1").c_str(), "r");
    if (pipe == nullptr) return {-1, out};
    std::array<char, 4096> buffer{};
    while (const std::size_t n = std::fread(buffer.data(), 1, buffer.size(), pipe)) out.append(buffer.data(), n);
    const int status = ::pclose(pipe);
    return {status == 0 ? 0 : 1, out};
}

inline std::string write_text_json(const JsonValue& value) {
    const auto written = sq::data::write_json(value, {.pretty = true, .newline_at_end = true});
    return written ? written.text : std::string();
}

inline bool write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    return static_cast<bool>(out);
}

/// "id@version" into its id.
inline std::string id_of(std::string_view ref) { return std::string(ref.substr(0, ref.find('@'))); }

/// A move the journal records: `from` (staged) to `to`, what `to` held kept at `backup`.
struct Move {
    std::string from;
    std::string to;
    std::string backup;  ///< empty when `to` was not there
};

inline JsonValue journal_json(std::string_view txn, std::string_view state, const std::vector<Move>& moves) {
    JsonValue::Array list;
    for (const Move& m : moves) {
        list.emplace_back(JsonValue::Object{
            {"from", JsonValue(m.from)}, {"to", JsonValue(m.to)}, {"backup", JsonValue(m.backup)}});
    }
    return JsonValue(JsonValue::Object{
        {"txn", JsonValue(txn)}, {"state", JsonValue(state)}, {"moves", JsonValue(std::move(list))}});
}

/// Undo `moves` (in reverse): each `to` back to what it was. Idempotent: a
/// move not made yet (its `from` still staged) is left.
inline void undo(const fs::path& root, const std::vector<Move>& moves) {
    std::error_code ec;
    for (auto m = moves.rbegin(); m != moves.rend(); ++m) {
        const fs::path from = root / m->from;
        const fs::path to = root / m->to;
        const bool kept = !m->backup.empty() && fs::exists(root / m->backup, ec);
        if (fs::exists(from, ec)) {
            // Not moved in: only what `to` held, if it was moved aside already.
            if (kept) fs::rename(root / m->backup, to, ec);
            continue;
        }
        if (kept) {
            fs::rename(root / m->backup, to, ec);  // over the one moved in
        } else {
            fs::remove(to, ec);
        }
    }
}

}  // namespace detail

/// A transaction a crash left in `root`'s .squared: undone (the workspace
/// as it was before it), and its staging, journal and lock removed; one
/// recorded as done is only cleaned up. What it did, or nothing.
inline std::optional<std::string> recover(const std::filesystem::path& root) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path journals = root / ".squared" / "journal";
    if (!fs::is_directory(journals, ec)) return std::nullopt;
    std::optional<std::string> said;
    for (const auto& entry : fs::directory_iterator(journals, ec)) {
        const auto text = detail::read_text(entry.path());
        const auto parsed = text ? sq::data::parse_json(*text) : sq::data::JsonParseResult{};
        const std::string txn = entry.path().stem().string();
        if (parsed) {
            std::vector<detail::Move> moves;
            if (const JsonValue* list = parsed.value.find("moves"); list != nullptr && list->array_if() != nullptr) {
                for (const auto& m : *list->array_if()) {
                    moves.push_back({detail::text_of(m.find("from")), detail::text_of(m.find("to")),
                                     detail::text_of(m.find("backup"))});
                }
            }
            if (detail::text_of(parsed.value.find("state")) != "done") {
                detail::undo(root, moves);
                said = std::format("square: an interrupted change ({}) was undone", txn);
            }
        }
        fs::remove_all(root / ".squared" / "staging" / txn, ec);
        fs::remove(entry.path(), ec);
    }
    fs::remove(root / ".squared" / "lock", ec);
    return said;
}

/// Add the kit or package `id` to the workspace: the plan (`plan_only`), or
/// the plan applied (§6).
inline Answer add(const Workspace& ws, std::string_view id, const AddOptions& options) {
    namespace fs = std::filesystem;
    using detail::shell_quoted;
    const bool kit = id.starts_with("kit.");
    if (!kit && !id.starts_with("package.")) {
        return std::unexpected(Failure{"add.kind", std::format("{} is not a kit or a package (kit.*, package.*)", id)});
    }
    const JsonValue* sq = detail::square_section(ws.manifest);
    const JsonValue* made = sq != nullptr ? sq->find("made_from") : nullptr;
    const std::string template_ref = detail::text_of(made != nullptr ? made->find("template") : nullptr);
    if (template_ref.empty()) {
        return std::unexpected(Failure{"add.made_from", "the manifest says no template it was made from"});
    }
    std::vector<std::string> kits;
    std::vector<std::string> packages;
    for (const auto& [list, into] : {std::pair{"kits", &kits}, std::pair{"packages", &packages}}) {
        const JsonValue* refs = made->find(list);
        if (refs == nullptr || refs->array_if() == nullptr) continue;
        for (const auto& r : *refs->array_if()) into->push_back(detail::text_of(&r));
    }
    for (const auto& ref : kit ? kits : packages) {
        if (detail::id_of(ref) == id) {
            return std::unexpected(Failure{"add.already", std::format("the workspace has {} already ({})", id, ref)});
        }
    }

    // 1. Plan: the workspace made again, as it is and with it.
    const std::string txn = std::format("{:x}", std::chrono::system_clock::now().time_since_epoch().count());
    // sqpg makes it outside the workspace (it makes no workspace inside
    // one); what is taken is copied into the staging folder, beside the
    // workspace's files, so each move in is a rename.
    const fs::path staging = ws.root / ".squared" / "staging" / txn;
    std::error_code ec;
    const fs::path regen = fs::temp_directory_path(ec) / ("square-add-" + txn);
    const fs::path before = fs::temp_directory_path(ec) / ("square-add-" + txn + "-before");
    fs::create_directories(staging, ec);
    const auto cleanup = [&] {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        fs::remove_all(regen, ignored);
        fs::remove_all(before, ignored);
        for (const fs::path& dir : {ws.root / ".squared" / "staging", ws.root / ".squared" / "journal", ws.root / ".squared"}) {
            fs::remove(dir, ignored);  // only when empty
        }
    };
    const JsonValue* pg = ws.manifest.find("consumers") != nullptr ? ws.manifest.find("consumers")->find("squared_pg")
                                                                    : nullptr;
    const JsonValue* params = pg != nullptr ? pg->find("parameters") : nullptr;
    std::string name = detail::text_of(params != nullptr ? params->find("project_name") : nullptr);
    if (name.empty()) name = ws.root.filename().string();
    std::string args = "new " + shell_quoted(name) + " -t " + shell_quoted(detail::id_of(template_ref));
    for (const auto& k : kits) args += " -k " + shell_quoted(detail::id_of(k));
    for (const auto& p : packages) args += " --package " + shell_quoted(detail::id_of(p));
    const std::string added = kit ? " -k " + shell_quoted(id) : " --package " + shell_quoted(id);
    // The template's own parameters, as they were (sqpg's derived ones left out).
    if (const auto [shown, text] = detail::run_program(options.sqpg + " show " + shell_quoted(detail::id_of(template_ref)) + " --json");
        shown == 0) {
        const auto described = sq::data::parse_json(text);
        const JsonValue* declared = described ? described.value.find("parameters") : nullptr;
        if (declared != nullptr && declared->array_if() != nullptr && params != nullptr) {
            for (const auto& p : *declared->array_if()) {
                const std::string key = detail::text_of(p.find("name"));
                const std::string value = detail::text_of(params->find(key));
                if (!key.empty() && key != "project_name" && !value.empty()) {
                    args += " -p " + shell_quoted(key + "=" + value);
                }
            }
        }
    }
    // As it is (what the added one changes is what differs from it), then with it.
    const std::string as_is = args + " -o " + shell_quoted(before.string()) + " --json";
    args += added + " -o " + shell_quoted(regen.string()) + " --json";
    if (const auto [made_status, out] = detail::run_program(options.sqpg + " " + args); made_status != 0) {
        cleanup();
        // sqpg's own words, when it answered in JSON.
        std::string why = out;
        if (const auto answer = sq::data::parse_json(out); answer) {
            const JsonValue* error = answer.value.find("error");
            if (const std::string message = detail::text_of(error != nullptr ? error->find("message") : nullptr);
                !message.empty()) {
                why = message;
            }
        }
        return std::unexpected(Failure{"add.generate", std::format("sqpg could not make it with {}: {}", id, why),
                                       JsonValue(JsonValue::Object{{"ran", JsonValue("sqpg " + args)}})});
    }
    // Made as it is: when sqpg cannot (a template or kit it no longer has),
    // only the added one's own files are taken.
    const auto [as_is_status, as_is_out] = detail::run_program(options.sqpg + " " + as_is);
    const auto before_text = as_is_status == 0 ? detail::read_text(before / "SQ-INF" / "files.json") : std::nullopt;
    const auto before_files = before_text ? sq::data::parse_json(*before_text) : sq::data::JsonParseResult{};
    const JsonValue::Object* was = before_files ? before_files.value.object_if() : nullptr;
    const auto made_files_text = detail::read_text(regen / "SQ-INF" / "files.json");
    const auto made_files = made_files_text ? sq::data::parse_json(*made_files_text) : sq::data::JsonParseResult{};
    const auto made_manifest_text = detail::read_text(regen / "SQ-INF" / "manifest.json");
    const auto made_manifest = made_manifest_text ? sq::data::parse_json(*made_manifest_text) : sq::data::JsonParseResult{};
    if (!made_files || made_files.value.object_if() == nullptr || !made_manifest) {
        cleanup();
        return std::unexpected(Failure{"add.generate", "sqpg made no SQ-INF/files.json and manifest.json"});
    }
    // Its version, as sqpg recorded it.
    std::string ref(id);
    if (const JsonValue* m = detail::square_section(made_manifest.value); m != nullptr) {
        if (const JsonValue* from = m->find("made_from"); from != nullptr) {
            if (const JsonValue* refs = from->find(kit ? "kits" : "packages"); refs != nullptr && refs->array_if() != nullptr) {
                for (const auto& r : *refs->array_if()) {
                    if (detail::id_of(detail::text_of(&r)) == id) ref = detail::text_of(&r);
                }
            }
        }
    }

    JsonValue::Array adds, same, updates, conflicts;
    std::vector<std::pair<std::string, JsonValue>> entries;  // the table's new rows
    const JsonValue::Object* recorded = ws.files.object_if();
    const auto sha_in = [](const JsonValue::Object* table, const std::string& path) {
        if (table == nullptr) return std::string();
        const auto row = table->find(path);
        return row != table->end() ? detail::text_of(row->second.find("sha256")) : std::string();
    };
    for (const auto& [path, entry] : *made_files.value.object_if()) {
        const std::string theirs = detail::text_of(entry.find("sha256"));
        const std::string first = sha_in(was, path);
        // Not the added one's, and as the workspace made without it has it:
        // not this change's (or, unmade, only the added one's own are taken).
        if (detail::text_of(entry.find("origin")) != id && (was == nullptr || (!first.empty() && first == theirs))) {
            continue;
        }
        const fs::path here = ws.root / path;
        if (!fs::exists(here, ec)) {
            adds.emplace_back(path);
        } else if (const auto mine = detail::file_sha256(here); mine == detail::file_sha256(regen / path)) {
            same.emplace_back(path);
        } else if (mine == sha_in(recorded, path) || (!first.empty() && mine == first)) {
            updates.emplace_back(path);  // as it was made: not edited here
        } else {
            conflicts.emplace_back(path);
        }
        entries.emplace_back(path, entry);
    }
    JsonValue plan(JsonValue::Object{{"id", JsonValue(ref)},
                                     {"add", JsonValue(adds)},
                                     {"update", JsonValue(updates)},
                                     {"same", JsonValue(same)},
                                     {"conflicts", JsonValue(conflicts)}});
    if (options.plan_only) {
        cleanup();
        return plan;
    }
    // 2. Decide.
    if (!conflicts.empty() && options.on_conflict == OnConflict::refuse) {
        cleanup();
        return std::unexpected(Failure{"add.conflicts",
                                       std::format("{} path(s) the workspace has with other bytes: say what to do with "
                                                   "them (--mine, --theirs, or --beside for .new)",
                                                   conflicts.size()),
                                       plan});
    }

    // 3. Apply: the lock, the journal, each move, the manifest and the table last.
    if (!fs::create_directory(ws.root / ".squared" / "lock", ec)) {
        cleanup();
        return std::unexpected(Failure{"workspace.busy", "another change holds .squared/lock (or one was interrupted: "
                                                         "run square again to recover it)"});
    }
    const auto in_root = [&](const fs::path& p) { return fs::relative(p, ws.root, ec).generic_string(); };
    const auto is_in = [](const JsonValue::Array& list, std::string_view path) {
        return std::ranges::any_of(list, [&](const JsonValue& v) { return detail::text_of(&v) == path; });
    };
    std::vector<detail::Move> moves;
    JsonValue table = ws.files;
    for (const auto& [path, entry] : entries) {
        if (is_in(same, path)) {
            table.object_if()->insert_or_assign(path, entry);
            continue;
        }
        const bool conflict = is_in(conflicts, path);
        if (conflict && options.on_conflict == OnConflict::mine) continue;
        std::string to = path;
        if (conflict && options.on_conflict == OnConflict::beside) {
            to += ".new";
        } else {
            table.object_if()->insert_or_assign(path, entry);
        }
        const bool replaces = fs::exists(ws.root / to, ec);
        const fs::path staged = staging / "files" / path;
        fs::create_directories(staged.parent_path(), ec);
        fs::copy_file(regen / path, staged, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            fs::remove(ws.root / ".squared" / "lock", ec);
            cleanup();
            return std::unexpected(Failure{"add.write", std::format("{} could not be staged", path)});
        }
        moves.push_back({in_root(staged), to, replaces ? in_root(staging / "backup" / to) : std::string()});
    }
    // The manifest: made_from names it; the table: its files.
    JsonValue manifest = ws.manifest;
    if (JsonValue* consumers = manifest.find("consumers"); consumers != nullptr) {
        if (JsonValue* s = consumers->find("square"); s != nullptr) {
            if (JsonValue* from = s->find("made_from"); from != nullptr) {
                JsonValue* refs = from->find(kit ? "kits" : "packages");
                if (refs == nullptr || refs->array_if() == nullptr) {
                    from->object_if()->insert_or_assign(kit ? "kits" : "packages", JsonValue(JsonValue::Array{}));
                    refs = from->find(kit ? "kits" : "packages");
                }
                refs->array_if()->emplace_back(ref);
            }
        }
    }
    // sqpg's own record (its parameters, derived ones such as kit_list) as it made it.
    if (const JsonValue* made_pg = made_manifest.value.find("consumers") != nullptr
                                       ? made_manifest.value.find("consumers")->find("squared_pg")
                                       : nullptr;
        made_pg != nullptr) {
        if (JsonValue* consumers = manifest.find("consumers"); consumers != nullptr && consumers->object_if() != nullptr) {
            consumers->object_if()->insert_or_assign("squared_pg", *made_pg);
        }
    }
    if (!detail::write_file(staging / "SQ-INF" / "manifest.json", detail::write_text_json(manifest)) ||
        !detail::write_file(staging / "SQ-INF" / "files.json", detail::write_text_json(table))) {
        fs::remove(ws.root / ".squared" / "lock", ec);
        cleanup();
        return std::unexpected(Failure{"add.write", "the new manifest could not be staged"});
    }
    for (const char* file : {"manifest.json", "files.json"}) {
        const fs::path to = ws.root / "SQ-INF" / file;
        moves.push_back({in_root(staging / "SQ-INF" / file), in_root(to),
                         fs::exists(to, ec) ? in_root(staging / "backup" / "SQ-INF" / file) : std::string()});
    }
    const fs::path journal = ws.root / ".squared" / "journal" / (txn + ".json");
    if (!detail::write_file(journal, detail::write_text_json(detail::journal_json(txn, "applying", moves)))) {
        fs::remove(ws.root / ".squared" / "lock", ec);
        cleanup();
        return std::unexpected(Failure{"add.write", "the journal could not be written"});
    }
    for (const detail::Move& m : moves) {
        std::error_code step;
        const fs::path to = ws.root / m.to;
        fs::create_directories(to.parent_path(), step);
        if (!m.backup.empty()) {
            fs::create_directories((ws.root / m.backup).parent_path(), step);
            fs::rename(to, ws.root / m.backup, step);
        }
        if (!step) fs::rename(ws.root / m.from, to, step);
        if (step) {
            detail::undo(ws.root, moves);
            fs::remove(journal, ec);
            fs::remove(ws.root / ".squared" / "lock", ec);
            cleanup();
            return std::unexpected(Failure{"add.write", std::format("{} could not be written ({}): the workspace is as "
                                                                    "it was",
                                                                    m.to, step.message())});
        }
    }
    static_cast<void>(detail::write_file(journal, detail::write_text_json(detail::journal_json(txn, "done", moves))));
    fs::remove(journal, ec);
    fs::remove(ws.root / ".squared" / "lock", ec);
    cleanup();
    plan.object_if()->insert_or_assign("applied", JsonValue(true));
    return plan;
}

}  // namespace square
