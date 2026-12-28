#!/usr/bin/env bash
# tests/run_check.sh SQUARE [TEST_LIBSQUARE]: square's commands on a workspace made here, as
# sqpg makes one (SQ-INF/manifest.json of kind workspace, SQ-INF/files.json),
# and on resources (cartridges on a search path): the words, the JSON
# answers, `call` and its errors, and the exit statuses.
set -euo pipefail

square=$(realpath "$1")
work=$(mktemp -d "${TMPDIR:-/tmp}/square-check.XXXXXX")
trap 'rm -rf "$work"' EXIT
ok() { printf '  ok   %s\n' "$1"; }
die() { printf '  FAIL %s\n' "$1" >&2; exit 1; }

ws=$work/demo
mkdir -p "$ws/SQ-INF" "$ws/sq_app/src" "$ws/mk"
printf 'generated\n' > "$ws/mk/gen.mk"
printf 'seeded\n' > "$ws/build.lua"
printf 'mine\n' > "$ws/sq_app/src/main.cpp"
sum() { sha256sum "$1" | cut -d ' ' -f 1; }
cat > "$ws/SQ-INF/manifest.json" <<EOF
{"format": "squared-cartridge", "format_version": 3, "kind": "workspace",
 "id": "dev.me.demo", "version": "0.1.0", "title": "demo",
 "consumers": {"square": {
   "made_from": {"generator": "squared-pg@0.1.0-alpha.2", "template": "template.android.cpp@0.1.0",
                 "kits": [], "packages": [], "framework": "1.0.0"},
   "roles": {"app": "sq_app", "layouts": "sq_app/layouts", "build": "build"}},
  "squared_pg": {"parameters": {"project_name": "demo"}}}}
EOF
cat > "$ws/SQ-INF/files.json" <<EOF
{"mk/gen.mk": {"class": "generated", "origin": "template.android.cpp", "sha256": "$(sum "$ws/mk/gen.mk")"},
 "build.lua": {"class": "seeded", "origin": "template.android.cpp", "sha256": "$(sum "$ws/build.lua")"}}
EOF

# Found from inside, as git finds .git; and not found outside one.
(cd "$ws/sq_app/src" && "$square" info) | grep -q 'demo  dev.me.demo 0.1.0' || die "info from a subfolder"
(cd "$work" && ! "$square" info 2> err.txt) && grep -q 'no workspace here or above' "$work/err.txt" ||
    die "info outside a workspace did not say so"
"$square" --workspace "$ws" info | grep -q 'template   template.android.cpp@0.1.0' || die "info --workspace"
ok "finding the workspace: here or above, --workspace, and none"

[ "$(cd "$ws" && "$square" where layouts)" = sq_app/layouts ] || die "where layouts"
(cd "$ws" && ! "$square" where nothing 2> "$work/err.txt") && grep -q 'no role named nothing' "$work/err.txt" ||
    die "where an unknown role"
(cd "$ws" && "$square" --json where app) | grep -q '"path": "sq_app"' || die "where --json"
ok "where: a role's path, an unknown role refused"

(cd "$ws/sq_app" && "$square" owner ../build.lua) | grep -q 'build.lua  seeded  from template.android.cpp' ||
    die "owner of a seeded file, by a relative path"
(cd "$ws" && "$square" owner sq_app/src/main.cpp) | grep -q 'sq_app/src/main.cpp  user' || die "owner of a user file"
(cd "$ws" && ! "$square" owner /etc/hostname 2>/dev/null) || die "owner outside the workspace"
ok "owner: class and origin from the table; the developer's own; outside refused"

(cd "$ws" && "$square" verify) | grep -q 'nothing changed' || die "verify, unchanged"
# A seeded file the developer edits is theirs: reported, and no failure.
printf 'mine\n' >> "$ws/build.lua"
out=$(cd "$ws" && "$square" verify) || die "verify failed on a seeded file edited"
grep -q 'edited   build.lua  (seeded: yours)' <<< "$out" || die "verify: a seeded edit: $out"
printf 'edited\n' >> "$ws/mk/gen.mk"
rm "$ws/build.lua"
out=$(cd "$ws" && "$square" verify) && die "verify with changes exited 0"
grep -q 'changed  mk/gen.mk  (generated; an update would overwrite it)' <<< "$out" || die "verify: a changed generated file"
grep -q 'missing  build.lua  (seeded: yours)' <<< "$out" || die "verify: a missing seeded file"
(cd "$ws" && "$square" owner mk/gen.mk) | grep -q '(changed since written)' || die "owner: changed"
ok "verify: a seeded edit is yours (exit 0); a generated change fails, with what an update would overwrite"

resp=$(cd "$ws" && printf '{"sq": 1, "command": "where", "args": {"role": "app"}}' | "$square" call)
[ "$resp" = '{"ok":true,"result":{"path":"sq_app","role":"app"},"sq":1}' ] || die "call where: $resp"
resp=$(cd "$ws" && printf '{"sq": 1, "command": "where", "args": {"role": "x"}}' | "$square" call) && die "call error exited 0"
grep -q '"code":"workspace.role.unknown"' <<< "$resp" && grep -q '"roles":\["app","build","layouts"\]' <<< "$resp" ||
    die "call where, unknown: $resp"
resp=$(printf '{"sq": 2, "command": "info"}' | "$square" call) || true
grep -q '"code":"request.protocol"' <<< "$resp" || die "call, not sq 1: $resp"
resp=$(printf 'not json' | "$square" call) || true
grep -q '"code":"request.json"' <<< "$resp" || die "call, not JSON: $resp"
resp=$(cd "$ws" && printf '{"sq": 1, "command": "frob"}' | "$square" call) || true
grep -q '"code":"request.command.unknown"' <<< "$resp" || die "call, unknown command: $resp"
"$square" describe | grep -q '"tool": "square"' || die "describe"
ok "call: the SDK's protocol, its answers and its error codes; describe"

# roles: each role's path, whether it is there, its files and their class.
mkdir -p "$ws/sq_app/layouts"
printf '{}\n' > "$ws/sq_app/layouts/main.json"
out=$(cd "$ws" && "$square" roles)
grep -q '^app  *sq_app  *2 files$' <<< "$out" && grep -q '^layouts  *sq_app/layouts  *1 file$' <<< "$out" &&
    grep -q '^build  *build  *(not there)$' <<< "$out" || die "roles: $out"
out=$(cd "$ws" && "$square" --json roles)
grep -q '"path": "sq_app/src/main.cpp"' <<< "$out" && grep -q '"class": "user"' <<< "$out" &&
    grep -q '"form": "missing"' <<< "$out" || die "roles --json: $out"
ok "roles: each role's files and their class; a role not there says so"

# find: the workspaces under a folder, newest first; not inside one; a .sq
# that is not a cartridge reported, not fatal.
mkdir -p "$work/all/older" "$work/all/.hidden/ws" "$work/all/deep/a/b/c/d"
cp -r "$ws" "$work/all/older/one"
cp -r "$ws" "$work/all/two"
cp -r "$ws" "$work/all/.hidden/ws/three"
cp -r "$ws" "$work/all/deep/a/b/c/d/four"
cp -r "$ws" "$work/all/two/sq_app/nested"   # inside a workspace: the workspace's
touch -d '2020-01-01' "$work/all/older/one/SQ-INF/manifest.json"
printf 'not a cartridge' > "$work/all/broken.sq"
out=$("$square" find "$work/all" 2> "$work/err.txt")
[ "$(grep -c '^exploded' <<< "$out")" = 2 ] || die "find: two workspaces (not hidden, not too deep, not nested): $out"
[ "$(head -n 1 <<< "$out" | grep -c '/all/two$')" = 1 ] || die "find: newest first: $out"
grep -q 'could not read .*broken.sq' "$work/err.txt" || die "find: a broken .sq not reported"
[ "$(cd "$ws" && "$square" find | grep -c '^exploded')" = 1 ] || die "find in a workspace: itself"
"$square" --json find "$work/all" 2> /dev/null | grep -q '"template": "template.android.cpp@0.1.0"' || die "find --json"
! "$square" find "$work/none" 2> /dev/null || die "find: not a folder"
ok "find: newest first; hidden, too deep and nested left out; a broken .sq reported"

# Held workspaces (§2.4): listed in the holder's consumers.square.holds,
# never searched for; each card after its holder's, with "inside"; one
# level deep; a listed folder that is not a workspace reported.
held_manifest() {  # FOLDER ID HOLDS-JSON
    mkdir -p "$1/SQ-INF"
    cat > "$1/SQ-INF/manifest.json" <<EOF
{"format": "squared-cartridge", "format_version": 3, "kind": "workspace",
 "id": "$2", "version": "0.1.0", "title": "${2##*.}",
 "consumers": {"square": {"made_from": {"template": "template.android.cpp@0.1.0"},
   "roles": {"app": "sq_app"}, "holds": $3}}}
EOF
}
mkdir -p "$work/held"
held_manifest "$work/held/game" dev.me.game '["player", "editor", "gone", "../escape"]'
held_manifest "$work/held/game/player" dev.me.player '[]'
held_manifest "$work/held/game/editor" dev.me.editor '["deeper"]'
held_manifest "$work/held/game/editor/deeper" dev.me.deeper '[]'
held_manifest "$work/held/game/unlisted" dev.me.unlisted '[]'
out=$("$square" find "$work/held" 2> "$work/err.txt")
[ "$(sed -n 1p <<< "$out" | grep -c 'dev.me.game ')" = 1 ] || die "find held: the holder first: $out"
[ "$(sed -n 2p <<< "$out" | grep -c '^  exploded  *dev.me.player .*game/player$')" = 1 ] ||
    die "find held: player indented after its holder: $out"
[ "$(sed -n 3p <<< "$out" | grep -c '^  exploded  *dev.me.editor ')" = 1 ] || die "find held: editor, as listed: $out"
! grep -q 'dev.me.unlisted' <<< "$out" || die "find held: an unlisted workspace was searched for: $out"
! grep -q 'dev.me.deeper' <<< "$out" || die "find held: two levels deep shown: $out"
grep -q 'game/gone: held by game but not a workspace' "$work/err.txt" || die "find held: a missing folder not reported"
grep -q 'holds "../escape": a path outside the workspace' "$work/err.txt" || die "find held: .. not refused"
grep -q 'editor: holds workspaces of its own' "$work/err.txt" || die "find held: one level deep not reported"
"$square" --json find "$work/held" 2> /dev/null | grep -q '"inside": "'"$(realpath "$work/held/game")"'"' ||
    die "find held --json: inside"
out=$("$square" --workspace "$work/held/game" info)
grep -q '  holds      player$' <<< "$out" && grep -q '  holds      gone  (not a workspace)' <<< "$out" ||
    die "info: holds: $out"
(cd "$work/held/game/player" && "$square" info) | grep -q "  inside     $(realpath "$work/held/game")" ||
    die "info: inside, from the held workspace's own folder"
! "$square" --workspace "$work/held/game/unlisted" info | grep -q 'inside' || die "info: unlisted is inside nothing"
ok "held workspaces: listed, not searched; after their holder, one level; info's holds and inside"

# pack and explode, through sqdrive: build/ and .git/ left out; a .sq found
# by find; exploded back into a folder of its own, the same files.
mkdir -p "$ws/build" "$ws/.git"
printf 'made\n' > "$ws/build/app.o"
printf 'ref\n' > "$ws/.git/HEAD"
mkdir -p "$work/shelf"
out=$(cd "$ws" && "$square" pack "$work/shelf/demo.sq")
grep -q "shelf/demo.sq" <<< "$out" || die "pack: $out"
(cd "$ws" && ! "$square" pack "$work/shelf/demo.sq" 2> "$work/err.txt") && grep -q 'there already' "$work/err.txt" ||
    die "pack: refuses a file that is there"
out=$("$square" find "$work/shelf")
grep -q '^compressed  *dev.me.demo  *0.1.0 .*shelf/demo.sq$' <<< "$out" || die "find: the .sq: $out"
out=$("$square" explode "$work/shelf/demo.sq" "$work/back")
grep -q 'back/demo  (' <<< "$out" || die "explode: $out"
[ -f "$work/back/demo/sq_app/src/main.cpp" ] && [ -f "$work/back/demo/SQ-INF/files.json" ] || die "explode: the files"
[ ! -e "$work/back/demo/build" ] && [ ! -e "$work/back/demo/.git" ] || die "explode: build/ or .git/ came back"
cmp -s "$ws/sq_app/src/main.cpp" "$work/back/demo/sq_app/src/main.cpp" || die "explode: not the same bytes"
(cd "$work/back/demo" && "$square" info) | grep -q 'demo  dev.me.demo 0.1.0' || die "explode: not a workspace again"
! "$square" explode "$work/shelf/demo.sq" "$work/back" 2> /dev/null || die "explode: over a folder that is there"
mkdir -p "$work/notws/SQ-INF"
printf '{"format":"squared-cartridge","format_version":3,"kind":"kit","id":"kit.x","version":"1.0.0"}' > "$work/notws/SQ-INF/manifest.json"
! "$square" --workspace "$work/notws" pack "$work/shelf/kit.sq" 2> /dev/null || die "pack: a kit is not a workspace"
resp=$(printf '{"sq": 1, "command": "explode", "args": {"cartridge": "%s", "into": "%s"}}' "$work/shelf/demo.sq" "$work/again" | "$square" call)
grep -q '"files":' <<< "$resp" || die "call explode: $resp"
ok "pack and explode (sqdrive): build/ and .git/ left out; find sees the .sq; back the same; refusals"

# Resources: cartridges on a search path, in it or in templates/, kits/ ...
res=$work/resources
cart() {  # cart DIR KIND ID VERSION TITLE [EXTRA-JSON]
    mkdir -p "$1/SQ-INF" "$1/tree"
    printf 'x\n' > "$1/tree/a.txt"
    printf '{"format": "squared-cartridge", "format_version": 3, "kind": "%s", "id": "%s", "version": "%s", "title": "%s"%s}\n' \
        "$2" "$3" "$4" "$5" "${6:-}" > "$1/SQ-INF/manifest.json"
}
cart "$res/templates/template.demo" template template.demo 0.1.0 "A demo" \
    ', "description": "Made for the check.", "requires": {"packages": ["package.core"]}'
cart "$res/kits/kit.demo" kit kit.demo 0.2.0 "Demo kit"
mkdir -p "$res/kits/kit.broken/SQ-INF"
printf '{"format": "squared-cartridge", "format_version": 2}\n' > "$res/kits/kit.broken/SQ-INF/manifest.json"
out=$("$square" --resources "$res" resources 2> "$work/err.txt")
grep -q '^template  template.demo .* 0.1.0 .* A demo$' <<< "$out" || die "resources: the template: $out"
grep -q '^kit .* kit.demo .* 0.2.0' <<< "$out" || die "resources: the kit"
grep -q 'refused .*kit.broken' "$work/err.txt" || die "resources: a refused cartridge not reported"
SQUARE_RESOURCES=$res "$square" resources kit 2>/dev/null | grep -q template && die "resources KIND did not filter"
SQUARE_RESOURCES=$res "$square" --json resources 2>/dev/null | grep -q '"id": "kit.demo"' || die "resources from \$SQUARE_RESOURCES"
ok "resources: found on the search path, by kind; one sq.cart refuses is reported, not fatal"

# Your own resources: $XDG_DATA_HOME/squared-pg/resources (else
# ~/.local/share), where `sqmake install` puts what an authoring workspace makes.
cart "$work/data/squared-pg/resources/templates/template.mine" template template.mine 0.1.0 "Mine"
cart "$work/home/.local/share/squared-pg/resources/kits/kit.mine" kit kit.mine 0.1.0 "My kit"
env -u SQUARE_RESOURCES XDG_DATA_HOME="$work/data" "$square" resources 2>/dev/null | grep -q 'template.mine' ||
    die "resources: \$XDG_DATA_HOME/squared-pg/resources not searched"
env -u SQUARE_RESOURCES -u XDG_DATA_HOME HOME="$work/home" "$square" resources 2>/dev/null | grep -q 'kit.mine' ||
    die "resources: ~/.local/share/squared-pg/resources not searched"
ok "resources: your own, in \$XDG_DATA_HOME (or ~/.local/share)/squared-pg/resources"

out=$("$square" --resources "$res" show template.demo)
grep -q 'Made for the check.' <<< "$out" && grep -q 'package.core' <<< "$out" && grep -q 'files     2' <<< "$out" ||
    die "show: $out"
"$square" --resources "$res" show kit.demo@0.2.0 > /dev/null || die "show id@version"
! "$square" --resources "$res" show kit.demo@9 2> "$work/err.txt" && grep -q 'no resource kit.demo@9' "$work/err.txt" ||
    die "show an absent version"
resp=$(printf '{"sq": 1, "command": "show", "args": {"id": "kit.demo", "search": "%s"}}' "$res" | "$square" call)
grep -q '"version":"0.2.0"' <<< "$resp" || die "call show: $resp"
ok "show: description, requires, files; id@version; absent refused; as a call"

# modules and use: squared's build/modules.json, from --squared, the
# workspace's own squared/, or the newest installed under $PREFIX/share/squared.
fake_squared() {  # DIR MODULE...: a squared with build/squared.lua and these modules
    local dir=$1; shift
    mkdir -p "$dir/build"
    printf -- '-- squared\n' > "$dir/build/squared.lua"
    local list="" m
    for m in "$@"; do
        [ -n "$list" ] && list="$list,"
        case $m in
            sq.gui) list="$list{\"name\": \"$m\", \"summary\": \"widgets\", \"kinds\": [\"screen\"]}" ;;
            *) list="$list{\"name\": \"$m\", \"summary\": \"about $m\", \"kinds\": [\"terminal\", \"screen\"]}" ;;
        esac
    done
    printf '{"format": "squared-modules", "format_version": 1, "modules": [%s]}\n' "$list" > "$dir/build/modules.json"
}
fake_squared "$work/prefix/share/squared/1.5.0/squared" sq.data
fake_squared "$work/prefix/share/squared/1.10.0/squared" sq.data sq.term sq.gui
tws=$work/term
mkdir -p "$tws/SQ-INF"
cat > "$tws/SQ-INF/manifest.json" <<EOF
{"format": "squared-cartridge", "format_version": 3, "kind": "workspace",
 "id": "dev.me.term", "version": "0.1.0", "title": "term",
 "consumers": {"square": {"made_from": {"template": "template.term.edu.cpp@0.4.0", "kits": [], "packages": []},
                          "roles": {"app": "sq_app"}}}}
EOF
out=$(cd "$tws" && PREFIX=$work/prefix "$square" modules)
grep -q 'sq.term' <<< "$out" && grep -q '^- sq.gui' <<< "$out" && grep -q '1.10.0' <<< "$out" ||
    die "modules: the newest installed (1.10.0, not 1.5.0), sq.gui not a terminal's: $out"
out=$(cd "$tws" && PREFIX=$work/prefix "$square" --squared 1.5.0 modules)
grep -q 'sq.data' <<< "$out" && ! grep -q 'sq.term' <<< "$out" || die "modules --squared VERSION: $out"
(cd "$tws" && ! PREFIX=$work/nothing "$square" modules 2> "$work/err.txt") && grep -q 'pkg install squared' "$work/err.txt" ||
    die "modules with no squared installed"
(cd "$work" && PREFIX=$work/prefix "$square" modules) | grep -q '^sq.data' || die "modules outside a workspace"
ok "modules: the newest squared installed or --squared; marked for the workspace's kind; outside one too"

(cd "$tws" && PREFIX=$work/prefix "$square" use sq.data sq.term) | grep -q 'uses sq.term now: import sq.term;' || die "use"
grep -q '"sq.data",' "$tws/sq/build/uses.lua" && grep -q '"sq.term",' "$tws/sq/build/uses.lua" || die "use: uses.lua"
(cd "$tws" && PREFIX=$work/prefix "$square" use sq.data) | grep -q 'already uses sq.data' || die "use twice"
(cd "$tws" && PREFIX=$work/prefix "$square" modules) | grep -q '^\* sq.term' || die "modules: used marked"
(cd "$tws" && ! PREFIX=$work/prefix "$square" use sq.gui 2> "$work/err.txt") &&
    grep -q 'for an app with a screen' "$work/err.txt" || die "use: a screen's module in a terminal program"
(cd "$tws" && ! PREFIX=$work/prefix "$square" use sq.nope 2> "$work/err.txt") &&
    grep -q 'not one of squared' "$work/err.txt" || die "use: an unknown module"
(cd "$tws" && "$square" use --remove sq.term) | grep -q 'sq/build/uses.lua: sq.data' || die "use --remove"
fake_squared "$tws/squared" sq.data sq.time
(cd "$tws" && PREFIX=$work/prefix "$square" use sq.time) | grep -q 'uses sq.time now' || die "use: the workspace's own squared/"
resp=$(printf '{"sq": 1, "command": "use", "args": {"names": ["sq.time"], "remove": true, "workspace": "%s"}}' "$tws" | "$square" call)
grep -q '"removed":\["sq.time"\]' <<< "$resp" || die "call use: $resp"
ok "use: added once, refused when unknown or a screen's, removed; the workspace's squared/ first; as a call"

# add: a kit's files, and the template's it changes, as sqpg makes them (a
# stand-in here: SQPG), planned, then moved in as one transaction;
# conflicts decided; a crash undone.
fake=$work/fake-sqpg
cat > "$fake" <<'SH'
#!/bin/sh
# show ID --json, or new NAME ... [-k kit.x] ... -o OUT --json: the
# template's files (build.lua, mk/gen.mk), and with kit.x its own and a line
# in build.lua (what an integration area changes). kit.none: none.
if [ "$1" = show ]; then
    echo '{"parameters": [{"name": "project_name"}, {"name": "package_name"}]}'
    exit 0
fi
out=; kits=; while [ $# -gt 0 ]; do
    [ "$1" = -o ] && out=$2
    [ "$1" = -k ] && kits="$kits $2"
    shift
done
case "$kits" in *kit.none*) echo '{"ok": false, "error": {"message": "no kit kit.none"}}'; exit 1 ;; esac
mkdir -p "$out/SQ-INF" "$out/mk"
sum() { sha256sum "$1" | cut -d ' ' -f 1; }
printf 'generated\n' > "$out/mk/gen.mk"
printf 'seeded\n' > "$out/build.lua"
rows='"mk/gen.mk": {"class": "generated", "origin": "template.android.cpp", "sha256": "'$(sum "$out/mk/gen.mk")'"}'
refs=
case "$kits" in *kit.x*)
    mkdir -p "$out/sq/build" "$out/sq_app/lua"
    printf 'require "kit_x"\n' >> "$out/build.lua"
    printf 'return {id = "kit.x"}\n' > "$out/sq/build/kit_x.lua"
    printf 'print("x")\n' > "$out/sq_app/lua/main.lua"
    rows="$rows"', "sq/build/kit_x.lua": {"class": "generated", "origin": "kit.x", "sha256": "'$(sum "$out/sq/build/kit_x.lua")'"},
 "sq_app/lua/main.lua": {"class": "user", "origin": "kit.x", "sha256": "'$(sum "$out/sq_app/lua/main.lua")'"}'
    refs='"kit.x@1.2.0"' ;;
esac
rows="$rows"', "build.lua": {"class": "seeded", "origin": "template.android.cpp", "sha256": "'$(sum "$out/build.lua")'"}'
printf '{%s}\n' "$rows" > "$out/SQ-INF/files.json"
printf '{"format": "squared-cartridge", "format_version": 3, "kind": "workspace", "id": "x", "version": "0.1.0",
 "consumers": {"square": {"made_from": {"template": "template.android.cpp@0.1.0", "kits": [%s]}}}}\n' "$refs" \
    > "$out/SQ-INF/manifest.json"
SH
chmod +x "$fake"
# The workspace as it was made again (verify, above, edited and removed).
printf 'seeded\n' > "$ws/build.lua"; printf 'generated\n' > "$ws/mk/gen.mk"
aws=$work/added
cp -r "$ws" "$aws"
cp "$aws/SQ-INF/manifest.json" "$work/manifest.before"
(cd "$aws" && SQPG=$fake "$square" add kit.x --plan) > "$work/plan.txt" || die "add --plan"
grep -q 'would add kit.x@1.2.0' "$work/plan.txt" && grep -q 'new      sq_app/lua/main.lua' "$work/plan.txt" &&
    grep -q 'update   build.lua' "$work/plan.txt" && ! grep -q 'gen.mk' "$work/plan.txt" ||
    die "add --plan: $(cat "$work/plan.txt")"
[ ! -e "$aws/sq/build/kit_x.lua" ] && [ ! -e "$aws/.squared" ] || die "add --plan wrote something"
(cd "$aws" && SQPG=$fake "$square" add kit.x) | grep -q 'added kit.x@1.2.0' || die "add"
[ -f "$aws/sq/build/kit_x.lua" ] && [ -f "$aws/sq_app/lua/main.lua" ] || die "add: the files"
grep -q 'require "kit_x"' "$aws/build.lua" || die "add: the template's file it changes, updated"
"$square" --workspace "$aws" info | grep -q 'kits       kit.x@1.2.0' || die "add: made_from"
(cd "$aws" && "$square" owner sq/build/kit_x.lua) | grep -q 'generated  from kit.x' || die "add: the table"
! (cd "$aws" && "$square" verify || true) | grep -q 'kit_x\|lua/main\|build.lua' ||
    die "add: verify reports the files it wrote"
[ ! -e "$aws/.squared" ] || die "add: .squared left behind"
(cd "$aws" && ! SQPG=$fake "$square" add kit.x 2> "$work/err.txt") && grep -q 'has kit.x already' "$work/err.txt" ||
    die "add twice"
(cd "$aws" && ! SQPG=$fake "$square" add kit.none 2> "$work/err.txt") && grep -q 'no kit kit.none' "$work/err.txt" ||
    die "add: a kit sqpg has not"
ok "add: planned, then the kit's files and the template's it changes moved in, the manifest and the table last; twice refused"

cws=$work/conflicted
cp -r "$ws" "$cws"
mkdir -p "$cws/sq_app/lua" && printf 'mine\n' > "$cws/sq_app/lua/main.lua"
(cd "$cws" && ! SQPG=$fake "$square" add kit.x 2> "$work/err.txt") && grep -q '1 path(s)' "$work/err.txt" ||
    die "add: a conflict refused"
[ ! -e "$cws/sq/build/kit_x.lua" ] || die "add: refused, yet written"
(cd "$cws" && SQPG=$fake "$square" add kit.x --beside) > /dev/null || die "add --beside"
[ "$(cat "$cws/sq_app/lua/main.lua")" = mine ] && grep -q 'print' "$cws/sq_app/lua/main.lua.new" || die "add --beside: .new"
cp -r "$ws" "$cws.2"; mkdir -p "$cws.2/sq_app/lua" && printf 'mine\n' > "$cws.2/sq_app/lua/main.lua"
(cd "$cws.2" && SQPG=$fake "$square" add kit.x --theirs) > /dev/null || die "add --theirs"
grep -q 'print' "$cws.2/sq_app/lua/main.lua" || die "add --theirs: replaced"
# A template file it changes, edited here: a conflict; --mine keeps it, and its row.
ews=$work/edited
cp -r "$ws" "$ews"; printf 'my build\n' > "$ews/build.lua"
(cd "$ews" && ! SQPG=$fake "$square" add kit.x 2> "$work/err.txt") && grep -q '1 path(s)' "$work/err.txt" ||
    die "add: an edited template file refused"
(cd "$ews" && SQPG=$fake "$square" add kit.x --mine) > /dev/null || die "add --mine"
[ "$(cat "$ews/build.lua")" = "my build" ] && [ -f "$ews/sq/build/kit_x.lua" ] || die "add --mine: kept, the rest added"
(cd "$ews" && "$square" verify || true) | grep -q 'build.lua' || die "add --mine: its row as it was made"
ok "add: a conflict refused; --beside writes .new, --theirs replaces, --mine keeps an edited template file"

# A crash mid-apply: a journal still applying, one file moved in over one
# kept aside, the other not yet: the next square run undoes it.
rws=$work/crashed
cp -r "$ws" "$rws"
mkdir -p "$rws/.squared/journal" "$rws/.squared/staging/t1/files" "$rws/.squared/staging/t1/backup" "$rws/.squared/lock"
printf 'theirs\n' > "$rws/build.lua"                                # moved in
printf 'seeded\n' > "$rws/.squared/staging/t1/backup/build.lua"     # what it held
printf 'new\n' > "$rws/.squared/staging/t1/files/later.txt"         # not yet moved
cat > "$rws/.squared/journal/t1.json" <<'JSON'
{"txn": "t1", "state": "applying", "moves": [
 {"from": ".squared/staging/t1/files/build.lua", "to": "build.lua", "backup": ".squared/staging/t1/backup/build.lua"},
 {"from": ".squared/staging/t1/files/later.txt", "to": "later.txt", "backup": ""}]}
JSON
"$square" --workspace "$rws" info > /dev/null || die "recover: info"
[ "$(cat "$rws/build.lua")" = seeded ] && [ ! -e "$rws/later.txt" ] || die "recover: not undone"
[ ! -e "$rws/.squared/journal/t1.json" ] && [ ! -e "$rws/.squared/lock" ] || die "recover: journal or lock left"
ok "add: an interrupted change undone by the next run, the journal and lock gone"

# version: read, set, bumped, staged, in SQ-INF/manifest.json and nowhere else
# (squared's docs/plans/versions.md); every other byte of the manifest kept.
vws=$work/versioned
mkdir -p "$vws/SQ-INF"
cat > "$vws/SQ-INF/manifest.json" <<'JSON'
{"format": "squared-cartridge", "format_version": 3, "kind": "workspace",
 "id": "dev.me.versioned", "version": "0.1.0", "title": "versioned",
 "consumers": {"square": {"made_from": {"template": "template.android.cpp@0.14.0"}}}}
JSON
before=$(cat "$vws/SQ-INF/manifest.json")
"$square" --workspace "$vws" version | grep -q '^0.1.0 (no stage)$' || die "version: read"
"$square" --workspace "$vws" --json version | grep -q '"version_code": 1000' || die "version: versionCode of 0.1.0"
[ "$(cat "$vws/SQ-INF/manifest.json")" = "$before" ] || die "version: reading wrote"
"$square" --workspace "$vws" version stage alpha | grep -q '^now 0.1.0 alpha$' || die "version: stage"
grep -q '"version": "0.1.0", "stage": "alpha", "title"' "$vws/SQ-INF/manifest.json" || die "version: stage beside version"
"$square" --workspace "$vws" version bump minor | grep -q '^now 0.2.0 alpha$' || die "version: bump minor"
"$square" --workspace "$vws" version bump patch > /dev/null || die "version: bump patch"
"$square" --workspace "$vws" version set 1.4.2 > /dev/null || die "version: set"
"$square" --workspace "$vws" --json version | grep -q '"version_code": 1004002' || die "version: versionCode of 1.4.2"
"$square" --workspace "$vws" version stage beta > /dev/null || die "version: stage again"
expected=${before/'"version": "0.1.0"'/'"version": "1.4.2", "stage": "beta"'}
[ "$(cat "$vws/SQ-INF/manifest.json")" = "$expected" ] || die "version: the manifest changed beyond version and stage"
"$square" --workspace "$vws" info | head -1 | grep -q '1.4.2 beta$' || die "version: info shows the stage"
if "$square" --workspace "$vws" version stage gold 2> "$work/err"; then die "version: an unknown stage taken"; fi
grep -q 'not a stage' "$work/err" || die "version: the unknown stage's message"
if "$square" --workspace "$vws" version set 1.2 2> "$work/err"; then die "version: 1.2 taken"; fi
if "$square" --workspace "$vws" version set 1.1000.0 2> "$work/err"; then die "version: MINOR 1000 taken"; fi
if "$square" --workspace "$vws" version bump huge 2> "$work/err"; then die "version: bump huge taken"; fi
[ "$(cat "$vws/SQ-INF/manifest.json")" = "$expected" ] || die "version: a refused change wrote"
[ ! -e "$vws/SQ-INF/manifest.json.new" ] || die "version: the temporary file left"
echo '{"sq": 1, "command": "version", "args": {"workspace": "'"$vws"'", "bump": "major"}}' | "$square" call |
    grep -q '"version":"2.0.0"' || die "version: call"
ok "version: read, stage, bump, set; the manifest's other bytes kept; bad versions and stages refused"

# libsquare: the same calls in process (tests/test_libsquare.cpp), when built.
if [ -n "${2:-}" ]; then
    "$2" "$ws" "$res" > "$work/lib.txt" || { cat "$work/lib.txt"; die "libsquare"; }
    ok "libsquare: square::call in process, and a question called directly"
fi

echo "run check passed"
