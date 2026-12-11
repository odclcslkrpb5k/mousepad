#!/bin/sh
# Build, test and install this Mousepad side by side with the system one.
#
# - Own prefix (~/.local/opt/mousepad-dev): nothing shadows /usr/bin/mousepad,
#   even with ~/.local/bin first in PATH.
# - Own D-Bus application id: launching it never hands files to a running
#   system Mousepad (and vice versa).
# - Runtime files only: no GSettings schema (the system one is used; a copy
#   would shadow it for the system Mousepad too), no .desktop file.
# - Launcher: ~/.local/bin/mousepad-dev
set -eu

src=$(cd "$(dirname "$0")/.." && pwd)
build="$src/build"
prefix="${MOUSEPAD_DEV_PREFIX:-$HOME/.local/opt/mousepad-dev}"
launcher="$HOME/.local/bin/mousepad-dev"
app_id=org.xfce.mousepad.dev

options="--prefix=$prefix -Dinstall-rpath=true -Dapplication-id=$app_id"

if [ -d "$build" ]; then
  # shellcheck disable=SC2086
  meson configure "$build" $options
else
  # shellcheck disable=SC2086
  meson setup "$build" "$src" $options
fi

ninja -C "$build"
meson test -C "$build" --print-errorlogs
meson install -C "$build" --no-rebuild --tags runtime,i18n

fail() {
  echo "dev-install: $*" >&2
  exit 1
}

# the executable must load *our* libmousepad: the system one has the system
# plugin directory compiled in and would never load our plugins
lib=$(ldd "$prefix/bin/mousepad" | awk '/libmousepad\.so/ { print $3 }')
case "$lib" in
  "$prefix"/*) ;;
  *) fail "bin/mousepad resolves libmousepad to '$lib', not under $prefix" ;;
esac

# nothing that would shadow the system install
for path in "$prefix/share/glib-2.0" "$prefix/share/applications"; do
  [ ! -e "$path" ] || fail "$path was installed; it would shadow the system Mousepad"
done

[ -f "$prefix/lib/x86_64-linux-gnu/mousepad/plugins/libmousepad-plugin-git-gutter.so" ] \
  || [ -n "$(find "$prefix" -name 'libmousepad-plugin-git-gutter.so' -print -quit)" ] \
  || fail "git gutter plugin not installed"

mkdir -p "$(dirname "$launcher")"
ln -sfn "$prefix/bin/mousepad" "$launcher"

echo
echo "Installed. Run: mousepad-dev [FILE...]"
echo "Enable the plugin once: Edit > Preferences > Plugins > Git Gutter"
