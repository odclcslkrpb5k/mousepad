# Git Gutter plugin

Marks lines that differ from `HEAD` in the left gutter, like VS Code:

| Marker | Meaning |
| --- | --- |
| green bar | added line |
| blue bar | modified line; click it to see the old text |
| red wedge | lines deleted here; click it to see them |

Files that are not in `HEAD` show as all added, unless git ignores them.
Ignored files, files outside a work tree and files over 5 MB show no markers.

## How it stays accurate

- **Like-for-like bytes.** The current side is what a save would write
  (`mousepad_file_get_save_contents()`: line endings, encoding and BOM
  applied). The base side is `git cat-file --filters HEAD:<path>`, the blob as
  git checks it out (autocrlf, `.gitattributes` eol, smudge filters such as
  Git LFS). The final newline is added only if the buffer is modified, so an
  untouched file never shows a stray marker on its last line.
- **Git's own diff.** `git diff --no-index -U0`, with the user's diff, color
  and prefix config overridden, so the markers match `git diff`.
- **HEAD moves are noticed without a focus change.** The plugin watches
  `<gitdir>/HEAD` and `<gitdir>/logs/HEAD`. It also polls `rev-parse HEAD`
  every 3 s for the visible tab, and re-checks when the window gets focus.
  A commit made by an agent while you watch the editor clears the markers.

Known limits: UTF-16/32 files (git splits lines on single bytes) and
CR-only "Mac" line endings (git sees a single line).

## Build, install, test

```sh
build-aux/dev-install.sh        # builds, runs unit tests, installs side by side
mousepad-dev FILE...            # then Edit > Preferences > Plugins > Git Gutter
meson test -C build             # unit tests (parser + the real git command line)
tests/git-gutter-e2e/run.sh     # end-to-end in Xvfb, isolated from your settings
```

`dev-install.sh` installs to `~/.local/opt/mousepad-dev` with its own D-Bus
application id (`org.xfce.mousepad.dev`). It never shadows `/usr/bin/mousepad`,
never hands files to a running system Mousepad, and installs no GSettings
schema or `.desktop` file. It fails if the binary would load the system
`libmousepad`.

Debug output: `G_MESSAGES_DEBUG=mousepad-plugin-git-gutter mousepad-dev FILE`
prints one line per result, e.g. `a.txt: tracked [.M..v.^....A]`.
