# square: specification

**Status: draft 0.1, 2026-11-20;** phase 1 is being built (§8). It carries the
design of 2026-11-17 ("square: design", decided 2026-11-18) forward and
brings it into line with the SDK's decisions since: the tool protocol and
the people/tools split (squared's `docs/developer/sdk-tools.md`), and
sqmake's independence (sqmake's spec §1). What is decided is marked; the open
questions are listed at the end.

## 1. What square is

square is the one tool that knows what a workspace is. sqpg creates a
workspace once; from then on square answers every question about it and makes
every change to its shape: adding a kit or a package, updating one, and
extracting templates, kits and packages from a workspace that has grown.

What a workspace is, square defines (§2). What a cartridge is, sqcart defines
(the Squared Cartridge Specification): square reads and writes cartridges
only through sqcart. How a project builds, the project's `build.lua` says
(§4); sqmake builds it and asks square nothing.

## 2. A workspace (decided)

A workspace is a folder that is an **exploded cartridge** of kind
`workspace`: it holds `SQ-INF/manifest.json` in sqcart's envelope (decided
2026-11-18, with cartridge spec 3.0). Packed, the same workspace is one `.sq`
file: to back it up, share it, or keep it in a drive.

### 2.1 What is in it, and who writes it

| Path | Written by | Class | What it is |
| --- | --- | --- | --- |
| `SQ-INF/manifest.json` | square (sqpg, the first time, through libsquare) | metadata | what the workspace is (§2.2) |
| `SQ-INF/files.json` | square | metadata | the provenance table: each generated path's class, origin and sha256 (§2.2) |
| `.squared/` | square | metadata | its journal, staging and lock while a change runs (§6), nothing else |
| `build.lua` | the template, once; then the developer | seeded | how the project builds (§4) |
| `sq/build/*.lua` | the template and each kit; replaced on update | generated | the build's conventions, which `build.lua` includes (§4) |
| `squared/` | the framework package | generated | squared, vendored |
| the template's layers (`sq_app/`, `sq_android/`, ...) | the template, then the developer | seeded, user | the project's own code and resources |

The **classes** are squared-pg's (§2.7.10): `generated` is rewritten by an
update when unchanged since it was written; `seeded` and `user` are the
developer's and never touched; `metadata` is square's own.

The rule of the SDK holds here: **people write Lua, tools write JSON**. The
developer edits `build.lua` and the code; they never edit the manifest, which
changes only through square's commands (§5), each one a plan they see first.

### 2.2 The manifest

sqcart's envelope (identity, `kind: "workspace"`, version), and one member
of `consumers` for each tool that gives the workspace a meaning. sqcart
knows none of it: a kind, and what a workspace is, are square's (sqcart's
spec §7).
Only that tool reads or changes its member; sqcart keeps them all without
reading them.

```json
{"format": "squared-cartridge", "format_version": 3,
 "kind": "workspace", "id": "dev.squared.sqterm", "version": "0.1.0", "title": "sqterm",
 "consumers": {
   "square": {
     "made_from": {"generator": "squared-pg@0.1.0-alpha.1", "template": "template.android.cpp@0.1.0",
                   "kits": [], "packages": ["package.squared-core@1.0.0"], "framework": "1.0.0"},
     "roles": {"app": "sq_app", "android": "sq_android", "assets": "sq_android/assets",
               "layouts": "sq_app/layouts", "build": "build", "docs": "docs"},
     "files": {"squared/data/json.cppm": {"class": "generated", "origin": "package.squared-core",
                                          "sha256": "..."}}
   },
   "squared_pg": {"parameters": {"project_name": "sqterm", "package_name": "dev.squared.sqterm"}}
 }}
```

- **`consumers.square.made_from`**: the generator, template, kits and
  packages the workspace came from, with versions. square's, not the
  envelope's: the cartridge format records no provenance (its §7).
- **`consumers.square.roles`**: a path for each role. This is how a tool
  finds the app, its layouts or its assets without guessing from folder
  names (squared-pg §2.7.3 allows any layout).
- **The provenance table** (in `SQ-INF/files.json`, beside the manifest,
  §9; shown here inside it for brevity): One entry per path
  that a template, kit or package wrote: its class, its origin, and its
  sha256 as written. A file that is not listed is the developer's.
- **`consumers.squared_pg`**: what sqpg needs to generate again, such as the
  template's parameter values. square carries it and does not read it.

### 2.3 Finding the workspace (decided)

The nearest folder above the current one whose `SQ-INF/manifest.json` has
`kind: "workspace"`, as git finds `.git`. `--workspace DIR` (or the call's
`args.workspace`) says which instead. Paths in every answer are relative to
the workspace, so an answer stays right on another machine.

### 2.4 Workspaces a workspace holds (decided 2026-12-25)

A workspace may hold others in its folder, such as sqgame's `player/`, an
app built beside the engine. Each must be a workspace itself (its own
`SQ-INF/manifest.json` of kind `workspace`), and the one holding it lists
it, relative to itself:

```json
"consumers": {"square": {"holds": ["player"], "...": "..."}}
```

They are **listed, never searched for**, so tools know where to look and
spend no time looking (Jesse, 2026-12-25: "inner workspaces must be listed
in the outters manifest", "that way the tools know where to look and dont
spend too much time looking"). They are **one level deep**: a held
workspace's own `holds` is not followed, and `find` reports it. `find`
lists each held workspace right after the one holding it, its card saying
`inside` (the holder's path); `info` says what a workspace `holds` (each
path, whether it is a workspace, its title) and what it is `inside`. A
listed folder that is missing, not a workspace, absolute or outside the
holder is reported in `find`'s `problems`. Everything else about a held
workspace is its own: its roles, its build, `--workspace` or the nearest
manifest above the current folder (§2.3).

## 3. Questions and changes (decided)

| Command | Answers or does | Reads |
| --- | --- | --- |
| `info` | name, id, template, kits, packages, versions, framework version; what it holds and what it is inside (§2.4) | the manifest, and the holder's |
| `where` (`role`) | a role's path: app, android, assets, layouts, build, docs | `roles` |
| `owner` (`path`) | a path's class and origin, and whether it changed since it was written | `files`, the file's sha256 |
| `verify` | every generated or seeded path that changed, and what an update would overwrite | `files`, the tree |
| `roles` | each role: its path, whether it is there, the files under it and each one's class (unlisted: `user`) | `roles`, `files`, the tree |
| `pack` (`out`) | the workspace into a new `.sq` (beside it as ID-VERSION.sq by default): sqcart's exploded form, `build/` and the build role's folder left out, dot folders too (`.git/`, `.squared/`); no file held whole. Through sqdrive (`sq::drive::pack`), never sqcart directly | the tree, through sqdrive |
| `explode` (`cartridge`, `into`) | a `.sq` of kind workspace written out as a folder, `into`/NAME (NAME: the id's last part), every byte verified; refuses another kind, and a folder that is there | the cartridge, through sqdrive |
| `find` (`dir`) | the workspaces under a folder, exploded or `.sq`, newest first, as cards (path, form, id, title, version, template, modified); hidden folders, `build/` and a workspace's inside are not looked in, nor deeper than 4; the workspaces each one holds follow it, with `inside` (§2.4) | the folders, each `SQ-INF/manifest.json`; `.sq` files through sqcart |
| `resources` | the templates, kits and packages that can be added, with versions | installed cartridges, through sqcart |
| `show` (`id`) | one resource's manifest: description, version, dependencies, files | that cartridge, through sqcart |
| `modules` (`squared`) | squared's modules: name, summary, kinds (terminal, screen); in a workspace, which it uses and which fit its kind | squared's `build/modules.json` (squared-core 1.6.0): `squared` (a version installed, or a folder), else the workspace's `squared/`, else the newest in `$PREFIX/share/squared` |
| `use` (`names`, `remove`, `squared`) | the workspace uses these modules too (or no longer): `sq/build/uses.lua`, rewritten. An unknown module, or a screen's in a terminal program, is refused (§4) | as `modules`; `sq/build/uses.lua` |
| `version` (`set`, `bump`, `stage`) | the workspace's version and stage, and Android's versionCode (MAJOR * 1000000 + MINOR * 1000 + PATCH); `set` a version (1.4.2), `bump` major, minor or patch, `stage` prototype, pre-alpha, alpha, beta or release, written into the manifest in place, every other byte kept (squared's docs/plans/versions.md). The build reads them from there into the app's launch lines, its Console's `version` and the APK's manifest. `square --version` is square's own | the manifest; it writes the manifest |
| `explain` (`shim`) | a dex shim's description, bytecode, spec references, its Java equivalent | dexgen's description file |
| `add` (`id`) | adds a kit or a package (§6) | as §6 |
| `update` (`id`) | moves the template, a kit or a package to a newer version (§6) | as §6 |
| `extract` (`what`, `paths`) | turns parts of the workspace into a template, kit or package (§7) | as §7 |
| `backup` (`file`) | the workspace packed into one `.sq` file **with its `.git/`** (`sqcart pack --keep .git`); restored with `sqcart unpack --executable` so its hooks run | the tree |

A plain `sqcart pack` of a workspace (to share it) leaves `.git/` and
`.squared/` out, as every top-level dot folder (sqcart's spec §6); only
`backup` keeps `.git/`. `.squared/` is never kept.

**`build-inputs` is gone** (2026-11-20). sqmake asks square nothing (§4).

## 4. Building: conventions in Lua, in the workspace (decided)

sqmake builds what `build.lua` describes, and nothing else tells it what to
build. So the conventions a template or a kit brings are Lua files in the
workspace, not knowledge inside sqmake or square:

```lua
-- build.lua: seeded, the developer's. The template wrote it once.
app = {name = "hello"}              -- what is the app's own
include("sq/build/template.lua")   -- the template's conventions, and every kit's

-- The developer's own additions, if any (after the include, theirs win):
-- verb("run", {...})
```

- **`sq/build/template.lua`** (generated) is the template's build: for
  template.android.cpp, `toolchain.sdk(...)`, squared's modules, the app's
  sources, the native library, and the APK through apkpack; for the
  terminal templates, the program, `run` and `test`. An update of the
  template replaces it; the developer's `build.lua` is untouched.
- **Kits: `sq/build/kit_<name>.lua`** (generated), one per kit, each
  returning what the kit adds, `{id, flags, link, srcs}`. The template's
  file includes every `sq/build/kit_*.lua` (in the order of their names)
  and adds them. `square add` and `update` write and replace the kit's own
  file, and `remove` deletes it: never `build.lua` or the template's.
  (Decided 2026-11-24, in place of a `sq/build/kits.lua` square kept: one
  file per kit is one file to add, replace or delete, and nothing to keep
  in step.) A kit says it writes one through the integration area
  `build.lua.fragments`, which each template declares (multi).
- **Every template reads `app` the same way: `sq/build/app.lua`**
  (generated, one file every template carries): the settings by name (a
  setting no template knows is refused, so a misspelt one never does
  nothing), `optimize` (or `optimise`), `std`, which squared, and **`uses`**,
  squared's modules the app imports (`uses = {"sq.data"}`, then `import
  sq.data;`), linked from the squared installed with nothing vendored.
  **`sq/build/uses.lua`** is square's list of the same: `square use sq.data`
  writes it, and `app.lua` adds it to `build.lua`'s `uses` (decided
  2026-12-01: square never writes `build.lua`, so the list it keeps is a
  file of its own, as a kit's is).
- **sqmake's `include(path)`** runs another Lua file of the workspace in
  the same sandboxed environment and returns what it returns (sqmake 0.8).
  With it, sqmake needs no `project{...}` built in: the convention is the
  template's Lua file.

This keeps sqmake knowing nothing of workspaces, square knowing nothing of how
a build runs, and the developer able to read and change every rule that
builds their project.

## 5. Calls (decided)

square speaks the SDK's tool protocol (squared's
`docs/developer/sdk-tools.md`), instead of the envelope of its own that the
2026-11-17 design had:

```sh
echo '{"sq": 1, "command": "where", "args": {"role": "layouts"}}' | square call
# {"sq": 1, "ok": true, "result": {"role": "layouts", "path": "sq_app/layouts"}}
square describe
```

- **Commands** as §3, each with `args.workspace` (optional, §2.3).
- **Error codes** in squared-pg's dotted form (§2.15), with `detail` a tool
  can act on: `{"code": "workspace.role.unknown", "message": "no role named
  layouts", "detail": {"roles": ["app", "android", "assets"]}}`.
- **People** get the same commands as words: `square where layouts` prints
  `sq_app/layouts`. `call` is for programs.
- **libsquare**: the same calls in process, as `sq::data::JsonValue`, for
  sqgui and for sqpg.
- **Calls go one way.** square calls sqcart (cartridges) and squared-pg's
  engine (writing files, §6). sqpg and sqgui call square. square never calls
  sqmake, and sqmake never calls square (§9).

## 6. Changing a workspace (decided)

`add` and `update` run in three steps, and nothing is written until the third:

1. **Plan.** Through sqcart, square gets the resource's files and their
   classes. It compares them with `files`, and writes a plan: each path, what
   happens to it (add, replace, leave), and every conflict. A conflict is a
   generated file that has changed since it was written. `--plan` prints the
   plan and stops.
2. **Decide.** Each conflict needs an answer: keep mine, take theirs, or write
   theirs beside mine as `<name>.new`. Nothing is overwritten silently. A
   `--force` would still report every path.
3. **Apply, as a transaction.** New content is staged under
   `.squared/staging/<txn>/` and the plan recorded in
   `.squared/journal/<txn>.json`, with `.squared/lock` held. Then each path
   is renamed into place, and the manifest updated last. After a crash, the
   next square run finishes the journal or undoes it before doing anything
   else.

squared-pg's engine writes the files (instantiation and parameters exist once,
there); square decides. A kit that changes the build adds its
`sq/build/kit_<name>.lua`, generated, which the template's build includes
with every other (§4). It never edits `build.lua`.

## 7. Extraction (decided)

`extract template` (or `kit` / `package` with paths) sorts every path:
- unchanged since generation: carried as is;
- seeded and since edited: the candidates, the developer's improvements;
- the developer's own: asked about one by one;
- build output: left out.

It also proposes turning the project's own values back into parameters.
The plan is a file the developer edits. `extract --apply` writes the result
as a cartridge through sqcart's writer: a manifest with each path's class
declared.

## 8. Phases

1. **Read**: `info`, `where`, `owner`, `verify`, `resources`, `show`, as
   `call`, `describe`, words and libsquare. (Built in 0.3.0, but for
   the sqterm gate; libsquare is `build/libsquare.a` and the module `square`. `resources` searches `--resources PATH`,
   else `$SQUARE_RESOURCES`, else `$PREFIX/share/squared-pg/resources` and
   `/usr/local/share/squared-pg/resources`, each folder and its
   `templates/`, `kits/`, `packages/` and `assets/`.) Before it, cartridge spec 3.0 and
   sqterm's workspace converted to an exploded cartridge. Gate: sqterm's
   workspace answers every question correctly, and `verify` reports a file
   edited on purpose.
2. **Build conventions**: `sq/build/template.lua` for template.android.cpp,
   with sqmake's `include()`. Gate: sqterm builds and installs with
   `sqmake`, and with no make. (Met, 2026-11-24: sqterm and the apps sqpg
   makes build and install with sqmake on the phone; every template has its
   `sq/build/template.lua` and each kit its `sq/build/kit_<name>.lua`,
   squared #37.)
3. **Explain**: once dexgen's description file exists.
4. **Change**: `add`, `update`, the journal. Gate: a kit added to a copy of
   sqterm, a crash forced mid-apply, and the next run rolls it back cleanly.
   (`add`, 0.7.0: a kit or a package, its own files, as sqpg makes them;
   conflicts refused unless `--mine`, `--theirs` or `--beside`; the journal,
   and every run undoing one a crash left (tests/run_check.sh forces one).
   0.8.0: any kit, the template's files it changes too: sqpg makes the
   workspace as it is and with the kit, and what differs is the plan; a
   file the workspace has as it was made is updated, one edited here is a
   conflict; sqpg's own record in the manifest is taken as it made it.
   Added to a terminal workspace, kit.termux leaves it as `sqpg new` with
   it makes it. 0.9.0: the workspaces a workspace holds (§2.4), for find
   and info. 0.10.0: `version`, the workspace's version and stage. `update`
   still to come.)
5. **Extract**: templates, then kits and packages. Gate: a template
   extracted from sqterm generates a new workspace that builds and runs.

## 9. Decided 2026-11-20 (the open questions of draft 0.1)

- [x] **`sq/build/`** holds the generated build files; `sq/` is where any
  other generated tool file of a workspace goes.
- [x] **The provenance table is a file of its own**, `SQ-INF/files.json`
  (tool-written JSON, in the cartridge), not a member of the manifest: the
  manifest stays small, and it is read on every question. §2.2's
  `consumers.square.files` moves there: `{"<path>": {"class", "origin",
  "sha256"}}`.
- [x] **square never runs a build.** `verify` says what changed; building is
  sqmake's, asked by the developer or by sqpg, never by square.
