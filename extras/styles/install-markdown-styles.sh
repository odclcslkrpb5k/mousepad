#!/bin/sh
# Generate user overrides of the Xubuntu GtkSourceView schemes with Markdown
# styles added. The override is rebuilt from the *current* system scheme each
# run, so xubuntu-artwork updates are picked up by re-running this script.
#
#   install-markdown-styles.sh            show the diff and install
#   install-markdown-styles.sh --check    exit 1 if an override is missing or stale
#   install-markdown-styles.sh --remove   delete the overrides
set -eu

here=$(cd "$(dirname "$0")" && pwd)
fragment="$here/markdown-styles.xml"
system_dir=/usr/share/gtksourceview-4/styles
user_dir="${XDG_DATA_HOME:-$HOME/.local/share}/gtksourceview-4/styles"
marker='added by mousepad-dev extras/styles/install-markdown-styles.sh'
mode=${1:-install}
status=0

for scheme in xubuntu-dark xubuntu-light; do
  src="$system_dir/$scheme.xml"
  dest="$user_dir/$scheme.xml"

  if [ "$mode" = --remove ]; then
    if [ -f "$dest" ] && grep -q "$marker" "$dest"; then
      rm -- "$dest" && echo "removed $dest"
    fi
    continue
  fi

  if [ ! -f "$src" ]; then
    echo "skip $scheme: $src not found" >&2
    continue
  fi

  # never overwrite an override someone else wrote
  if [ -f "$dest" ] && ! grep -q "$marker" "$dest"; then
    echo "skip $scheme: $dest exists and was not made by this script" >&2
    status=1
    continue
  fi

  # fixed upstream: the override is no longer needed
  if grep -q '"def:heading"' "$src"; then
    echo "$scheme: system scheme already styles Markdown"
    if [ -f "$dest" ]; then
      if [ "$mode" = --check ]; then status=1; else rm -- "$dest" && echo "removed $dest"; fi
    fi
    continue
  fi

  tmp=$(mktemp)
  awk -v frag="$fragment" '
    /<\/style-scheme>/ && !done {
      print ""
      while ((getline line < frag) > 0) print line
      print ""
      done = 1
    }
    { print }
    END { if (!done) exit 1 }
  ' "$src" > "$tmp"

  if [ "$mode" = --check ]; then
    if ! cmp -s "$tmp" "$dest" 2>/dev/null; then
      echo "$scheme: override missing or stale"
      status=1
    fi
    rm -f -- "$tmp"
    continue
  fi

  if cmp -s "$tmp" "$dest" 2>/dev/null; then
    echo "$scheme: up to date"
    rm -f -- "$tmp"
    continue
  fi

  echo "== $dest (diff against the system scheme)"
  diff -u "$src" "$tmp" || true
  mkdir -p "$user_dir"
  mv -- "$tmp" "$dest"
  chmod 644 "$dest"
done

exit $status
