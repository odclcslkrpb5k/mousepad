#!/bin/bash
# End-to-end check of the git gutter in a real Mousepad, fully isolated: own X
# display (Xvfb), own D-Bus session, keyfile GSettings in a temp
# XDG_CONFIG_HOME. Your real settings, session bus and display are not touched.
#
#   tests/git-gutter-e2e/run.sh [MOUSEPAD]     (default: ~/.local/bin/mousepad-dev)
#
# Needs: Xvfb, ImageMagick (import), gcc + libxtst-dev, git, dbus-daemon.
# Screenshots and the log are kept in the work directory it prints.
set -u
E2E=$(cd "$(dirname "$0")" && pwd)
MOUSEPAD=${1:-$HOME/.local/bin/mousepad-dev}
W=$(mktemp -d "${TMPDIR:-/tmp}/git-gutter-e2e-XXXXXX")
mkdir -p "$W/config/glib-2.0/settings" "$W/shots"
LOG="$W/mousepad.log"
: > "$LOG"
echo "work dir: $W"

gcc -O1 -o "$W/click" "$E2E/click.c" -lX11 -lXtst || { echo "FAIL cannot build click tool"; exit 1; }

cat > "$W/config/glib-2.0/settings/keyfile" <<'EOF'
[org/xfce/mousepad/state/application]
enabled-plugins=['mousepad-plugin-git-gutter']

[org/xfce/mousepad/preferences/file]
auto-reload=true
session-restore='never'
EOF

# --- scratch repo ---
R="$W/repo"; mkdir -p "$R/sub"; cd "$R"
git init -q -b main
git config user.name e2e; git config user.email e2e@example.invalid; git config core.autocrlf false
seq 1 10 | sed 's/^/line /' > a.txt
printf 'one\r\ntwo\r\nthree\r\n' > crlf.txt
printf 'no final newline' > nonl.txt
echo '*.log' > .gitignore
echo 'ignored' > debug.log
ln -s ../a.txt sub/link.txt
git add -A && git commit -qm init
echo 'brand new' > new.txt
cd "$W"

# first free display number from :77
DNUM=77; while [ -e "/tmp/.X11-unix/X$DNUM" ] || [ -e "/tmp/.X$DNUM-lock" ]; do DNUM=$((DNUM + 1)); done
export DISPLAY=":$DNUM"
Xvfb "$DISPLAY" -screen 0 1400x900x24 -nolisten tcp >/dev/null 2>&1 &
XPID=$!
sleep 1

shot() { import -display "$DISPLAY" -window root "$W/shots/$1.png"; }
step() { echo "== $*" >> "$LOG"; }
wait_log() { # wait up to 6s for a pattern to appear after the last step marker
  local i; for i in $(seq 100); do
    awk '/^== /{buf=""} {buf=buf"\n"$0} END{print buf}' "$LOG" | grep -q -- "$1" && return 0
    sleep 0.1; done; return 1; }
check() { if wait_log "$2"; then echo "PASS $1"; else echo "FAIL $1 (wanted: $2)"; FAILED=1; fi; }
FAILED=0

eval "$(dbus-daemon --session --fork --print-address=1 --print-pid=1 | { read -r a; read -r p; echo "export DBUS_SESSION_BUS_ADDRESS='$a'; DBUS_PID=$p"; })"
md() { env XDG_CONFIG_HOME="$W/config" GSETTINGS_BACKEND=keyfile \
  G_MESSAGES_DEBUG=mousepad-plugin-git-gutter NO_AT_BRIDGE=1 "$MOUSEPAD" "$@"; }
md "$R/a.txt" "$R/crlf.txt" "$R/nonl.txt" "$R/new.txt" "$R/debug.log" "$R/sub/link.txt" >> "$LOG" 2>&1 &
MPID=$!

step "open"
check "unmodified tracked file has no markers"       'a.txt: tracked \[\.\.\.\.\.\.\.\.\.\.\.\?\]'
check "CRLF file unmodified: no markers"             'crlf.txt: tracked \[\.\.\.\.\?\]'
check "no-final-newline file unmodified: no markers" 'nonl.txt: tracked \[\.\]'
check "untracked file: all added"                    'new.txt: all-added \[A'
check "ignored file: no markers"                     'debug.log: none \[\]'
# a.txt is open twice (directly and via sub/link.txt): both must report "a.txt"
if [ "$(grep -c '^\(Mousepad-\)\?.*a.txt: tracked' "$LOG")" -ge 2 ] && ! grep -q 'link.txt' "$LOG"; then
  echo "PASS symlink resolves to the real tracked path"; else echo "FAIL symlink"; FAILED=1; fi
sleep 1; shot 01-open

# agent edits a.txt on disk: modify line 2, delete line 5, append a line
step "external edit"
sed -i 's/^line 2$/line two/; /^line 5$/d' "$R/a.txt"; echo 'line 11' >> "$R/a.txt"
check "external edit: modified, deleted, added" 'a.txt: tracked \[\.M\.\.v\.\^\.\.\.\.A'
sleep 1; shot 02-edited

# peek: click the blue marker on "line two" (2nd text row), then the red wedge
# below "line 4" (coordinates for the default font at 1400x900, no window manager)
step "peek modified"
"$W/click" 3 92; check "peek on a modified line shows the old text" 'peek line 2: modified, 1 old line(s) from HEAD line 2'
sleep 0.5; shot 02b-peek-modified
"$W/click" 600 400; sleep 0.5   # click outside closes the popover
step "peek deleted"
"$W/click" 3 141; check "peek on a deletion wedge shows the deleted text" 'peek line [45]: deleted, 1 old line(s) from HEAD line 5'
sleep 0.5; shot 02c-peek-deleted
"$W/click" 600 400; sleep 0.5

# agent commits while the window stays focused: markers must clear by themselves
step "external commit"
git -C "$R" commit -qam 'agent commit'
check "commit clears markers without focus change" 'a.txt: tracked \[\.\.\.\.\.\.\.\.\.\.\.\?\]'
sleep 1; shot 03-committed

# CRLF edit keeps CRLF on disk: only the edited line is marked
step "crlf edit"
md "$R/crlf.txt"; sleep 1   # auto-reload only reloads the active tab
printf 'one\r\nTWO\r\nthree\r\n' > "$R/crlf.txt"
check "CRLF edit marks only the changed line" 'crlf.txt: tracked \[\.M\.'

# new.txt gets committed: switches from all-added to tracked
step "commit new file"
git -C "$R" add new.txt && git -C "$R" commit -qm 'add new'
check "newly committed file becomes tracked and clean" 'new.txt: tracked \[\.\.\?\]'

kill $MPID 2>/dev/null; sleep 0.5; kill $XPID $DBUS_PID 2>/dev/null
# any warning or critical from Mousepad itself fails the run (portal noise is not ours)
if grep -E '(Mousepad|mousepad-plugin|Gtk|GLib|GtkSourceView)[^ ]*-(WARNING|CRITICAL)' "$LOG"; then
  echo "FAIL warnings or criticals in the log"; FAILED=1
else
  echo "PASS no warnings or criticals"
fi
exit $FAILED
