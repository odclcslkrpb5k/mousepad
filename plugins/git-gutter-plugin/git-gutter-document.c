/*
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation; either version 2 of the License, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public License for
 * more details.
 */

/*
 * Per-document state machine:
 *
 *   location set ─▶ rev-parse (repo?) ─▶ rev-parse HEAD ─▶ cat-file --filters HEAD:path
 *                                            ▲                  │ fails: check-ignore
 *          HEAD/reflog monitor, poll, focus ─┘                  ▼
 *                         buffer changed ─(debounce)─▶ git diff --no-index ─▶ gutter
 *
 * The "current" side of the diff is the exact bytes a save would write
 * (mousepad_file_get_save_contents), and the base side is the blob as git
 * would check it out (--filters), so line endings, encodings, BOMs and
 * clean/smudge filters (e.g. Git LFS) compare like for like.
 */

#include "mousepad/mousepad-private.h"
#include "mousepad/mousepad-file.h"
#include "mousepad/mousepad-settings.h"
#include "mousepad/mousepad-view.h"

#include "git-gutter-diff.h"
#include "git-gutter-document.h"
#include "git-gutter-git.h"
#include "git-gutter-renderer.h"

#include <glib/gstdio.h>
#include <stdlib.h>
#include <unistd.h>



#define DATA_KEY "git-gutter-document"
#define DIFF_DELAY 250 /* ms after the last keystroke */
#define REFRESH_DELAY 200 /* ms after a HEAD/reflog change */
#define POLL_INTERVAL 3 /* s, fallback for missed monitor events */
#define MAX_SIZE (5 * 1024 * 1024) /* bytes, beyond which we don't diff */



typedef enum
{
  MODE_NONE, /* not in a repo, ignored, git missing, too big, ...: no markers */
  MODE_TRACKED, /* diff against the HEAD blob */
  MODE_ALL_ADDED, /* not in HEAD and not ignored: every line is new */
} GitGutterMode;



typedef struct
{
  MousepadDocument *document;
  GtkSourceGutterRenderer *renderer;

  /* repo location, NULL when unknown */
  gchar *toplevel, *gitdir, *relpath;

  /* base */
  GitGutterMode mode;
  gboolean base_known;
  gchar *head_oid;
  GBytes *base;
  gboolean base_written;

  /* temporary files for git diff --no-index */
  gchar *base_path, *current_path;

  /* async state */
  GCancellable *repo_cancel, *diff_cancel;
  guint diff_timeout, refresh_timeout, poll_timeout;
  guint64 generation, diff_generation;

  /* result */
  GPtrArray *hunks;
  guint8 *states;
  guint n_states;

  GFileMonitor *head_monitor, *reflog_monitor;
  GtkWidget *popover;
} GitGutterDocument;



static void
git_gutter_document_refresh_head (GitGutterDocument *gdoc);



static GitGutterDocument *
git_gutter_document_get (MousepadDocument *document)
{
  return g_object_get_data (G_OBJECT (document), DATA_KEY);
}



static GCancellable *
git_gutter_document_renew (GCancellable **cancellable)
{
  if (*cancellable != NULL)
    {
      g_cancellable_cancel (*cancellable);
      g_object_unref (*cancellable);
    }

  *cancellable = g_cancellable_new ();

  return *cancellable;
}



static void
git_gutter_document_clear_source (guint *source)
{
  if (*source != 0)
    {
      g_source_remove (*source);
      *source = 0;
    }
}



/*
 * Result
 */

/* G_MESSAGES_DEBUG=mousepad-plugin-git-gutter prints one line per result, e.g.
 * "README.md: tracked [..M.vA]" (A added, M modified, ^/v deleted above/below) */
static void
git_gutter_document_debug (GitGutterDocument *gdoc)
{
  static const gchar *modes[] = { "none", "tracked", "all-added" };
  GString *str;
  guint n;

  if (g_getenv ("G_MESSAGES_DEBUG") == NULL)
    return;

  str = g_string_new (NULL);
  for (n = 0; gdoc->states != NULL && n < gdoc->n_states && n < 200; n++)
    {
      guint8 flags = gdoc->states[n];

      g_string_append_c (str, (flags & GIT_GUTTER_LINE_ADDED) ? 'A'
                              : (flags & GIT_GUTTER_LINE_MODIFIED) ? 'M' : '.');
      if (flags & GIT_GUTTER_LINE_DELETED_ABOVE)
        g_string_append_c (str, '^');
      if (flags & GIT_GUTTER_LINE_DELETED_BELOW)
        g_string_append_c (str, 'v');
    }

  g_debug ("%s: %s [%s]", gdoc->relpath != NULL ? gdoc->relpath : "-", modes[gdoc->mode], str->str);
  g_string_free (str, TRUE);
}

static void
git_gutter_document_apply (GitGutterDocument *gdoc,
                           GPtrArray *hunks)
{
  GtkTextBuffer *buffer = gdoc->document->buffer;
  guint n_lines = gtk_text_buffer_get_line_count (buffer);

  if (gdoc->hunks != NULL)
    g_ptr_array_unref (gdoc->hunks);

  gdoc->hunks = hunks;

  if (hunks == NULL && gdoc->mode != MODE_ALL_ADDED)
    {
      g_clear_pointer (&gdoc->states, g_free);
      gdoc->n_states = 0;
      git_gutter_renderer_set_states (GIT_GUTTER_RENDERER (gdoc->renderer), NULL, 0);
      git_gutter_document_debug (gdoc);
      return;
    }

  gdoc->states = g_realloc (gdoc->states, n_lines);
  gdoc->n_states = n_lines;

  if (hunks != NULL)
    git_gutter_diff_fill_states (hunks, gdoc->states, n_lines);
  else
    memset (gdoc->states, GIT_GUTTER_LINE_ADDED, n_lines);

  git_gutter_renderer_set_states (GIT_GUTTER_RENDERER (gdoc->renderer), gdoc->states, n_lines);
  git_gutter_document_debug (gdoc);
}



static void
git_gutter_document_set_mode (GitGutterDocument *gdoc,
                              GitGutterMode mode,
                              GBytes *base)
{
  gdoc->mode = mode;
  gdoc->base_known = TRUE;
  gdoc->base_written = FALSE;

  g_clear_pointer (&gdoc->base, g_bytes_unref);
  if (base != NULL)
    gdoc->base = g_bytes_ref (base);
}



/*
 * Diff
 */

static void
git_gutter_document_diff_finished (gint status,
                                   GBytes *out,
                                   gpointer data)
{
  GitGutterDocument *gdoc = data;
  GPtrArray *hunks;

  /* the buffer changed meanwhile: a new diff is already scheduled */
  if (gdoc->diff_generation != gdoc->generation)
    return;

  /* 0: identical, 1: differences, anything else: failure */
  if ((status != 0 && status != 1) || out == NULL)
    {
      git_gutter_document_apply (gdoc, NULL);
      return;
    }

  hunks = git_gutter_diff_parse (g_bytes_get_data (out, NULL), g_bytes_get_size (out));

  /* NULL means binary: show nothing rather than something wrong */
  git_gutter_document_apply (gdoc, hunks);
}



static gboolean
git_gutter_document_write_temp (const gchar *path,
                                const gchar *contents,
                                gsize length)
{
  GError *error = NULL;

  if (!g_file_set_contents (path, contents, length, &error))
    {
      g_debug ("Could not write '%s': %s", path, error->message);
      g_error_free (error);
      return FALSE;
    }

  return TRUE;
}



static gboolean
git_gutter_document_diff (gpointer data)
{
  GitGutterDocument *gdoc = data;
  MousepadFile *file = gdoc->document->file;
  GtkTextBuffer *buffer = gdoc->document->buffer;
  gchar *contents = NULL;
  gsize length = 0;
  gboolean add_last_eol;

  gdoc->diff_timeout = 0;
  git_gutter_document_renew (&gdoc->diff_cancel);

  if (!gdoc->base_known || gdoc->mode == MODE_NONE)
    {
      git_gutter_document_apply (gdoc, NULL);
      return FALSE;
    }

  if (gdoc->mode == MODE_ALL_ADDED)
    {
      git_gutter_document_apply (gdoc, NULL);
      return FALSE;
    }

  /* a save adds the final end of line only if there is something to save */
  add_last_eol = MOUSEPAD_SETTING_GET_BOOLEAN (ADD_LAST_EOL) && gtk_text_buffer_get_modified (buffer);

  if (!mousepad_file_get_save_contents (file, add_last_eol, &contents, &length, NULL)
      || length > MAX_SIZE || g_bytes_get_size (gdoc->base) > MAX_SIZE)
    {
      g_free (contents);
      git_gutter_document_apply (gdoc, NULL);
      return FALSE;
    }

  /* fast path: unchanged file, no need to run git */
  if (length == g_bytes_get_size (gdoc->base)
      && memcmp (contents, g_bytes_get_data (gdoc->base, NULL), length) == 0)
    {
      g_free (contents);
      git_gutter_document_apply (gdoc, g_ptr_array_new ());
      return FALSE;
    }

  if (!gdoc->base_written)
    gdoc->base_written = git_gutter_document_write_temp (gdoc->base_path,
                                                         g_bytes_get_data (gdoc->base, NULL),
                                                         g_bytes_get_size (gdoc->base));

  if (!gdoc->base_written
      || !git_gutter_document_write_temp (gdoc->current_path, contents, length))
    {
      g_free (contents);
      git_gutter_document_apply (gdoc, NULL);
      return FALSE;
    }

  g_free (contents);

  gdoc->diff_generation = gdoc->generation;
  git_gutter_git_run_diff (gdoc->base_path, gdoc->current_path, gdoc->diff_cancel,
                           git_gutter_document_diff_finished, gdoc);

  return FALSE;
}



static void
git_gutter_document_schedule_diff (GitGutterDocument *gdoc,
                                   guint delay)
{
  git_gutter_document_clear_source (&gdoc->diff_timeout);
  gdoc->diff_timeout = g_timeout_add (delay, git_gutter_document_diff, gdoc);
}



/*
 * Base
 */

static void
git_gutter_document_ignore_finished (gint status,
                                     GBytes *out,
                                     gpointer data)
{
  GitGutterDocument *gdoc = data;

  /* 0: ignored, 1: not ignored, anything else: failure */
  git_gutter_document_set_mode (gdoc, status == 1 ? MODE_ALL_ADDED : MODE_NONE, NULL);
  git_gutter_document_schedule_diff (gdoc, 0);
}



static void
git_gutter_document_check_ignore (GitGutterDocument *gdoc)
{
  const gchar *args[] = { "check-ignore", "-q", "--", gdoc->relpath, NULL };

  git_gutter_git_run (gdoc->toplevel, args, gdoc->repo_cancel,
                      git_gutter_document_ignore_finished, gdoc);
}



static void
git_gutter_document_base_finished (gint status,
                                   GBytes *out,
                                   gpointer data)
{
  GitGutterDocument *gdoc = data;

  /* not in HEAD (new file, or renamed since): check whether it is ignored */
  if (status != 0 || out == NULL)
    {
      git_gutter_document_check_ignore (gdoc);
      return;
    }

  git_gutter_document_set_mode (gdoc, MODE_TRACKED, out);
  git_gutter_document_schedule_diff (gdoc, 0);
}



static void
git_gutter_document_head_finished (gint status,
                                   GBytes *out,
                                   gpointer data)
{
  GitGutterDocument *gdoc = data;
  const gchar *args[] = { "cat-file", "--filters", NULL, NULL };
  gchar *oid = NULL, *spec;

  if (status == 0 && out != NULL)
    oid = g_strstrip (g_strndup (g_bytes_get_data (out, NULL), g_bytes_get_size (out)));
  else if (status != 1)
    {
      /* git failure (not "unborn HEAD"): keep what we have */
      if (!gdoc->base_known)
        {
          git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
          git_gutter_document_schedule_diff (gdoc, 0);
        }

      return;
    }

  /* HEAD did not move: nothing to do */
  if (gdoc->base_known && g_strcmp0 (oid, gdoc->head_oid) == 0)
    {
      g_free (oid);
      return;
    }

  g_free (gdoc->head_oid);
  gdoc->head_oid = oid;

  /* unborn branch: no commit yet */
  if (oid == NULL)
    {
      git_gutter_document_check_ignore (gdoc);
      return;
    }

  spec = g_strconcat (oid, ":", gdoc->relpath, NULL);
  args[2] = spec;
  git_gutter_git_run (gdoc->toplevel, args, gdoc->repo_cancel,
                      git_gutter_document_base_finished, gdoc);
  g_free (spec);
}



static void
git_gutter_document_refresh_head (GitGutterDocument *gdoc)
{
  /* "rev-parse --verify -q" exits 1 without output on an unborn branch */
  const gchar *args[] = { "rev-parse", "--verify", "-q", "HEAD^{commit}", NULL };

  git_gutter_document_clear_source (&gdoc->refresh_timeout);

  if (gdoc->toplevel == NULL)
    return;

  git_gutter_git_run (gdoc->toplevel, args, git_gutter_document_renew (&gdoc->repo_cancel),
                      git_gutter_document_head_finished, gdoc);
}



static gboolean
git_gutter_document_refresh_timeout (gpointer data)
{
  GitGutterDocument *gdoc = data;

  gdoc->refresh_timeout = 0;
  git_gutter_document_refresh_head (gdoc);

  return FALSE;
}



static void
git_gutter_document_monitor_changed (GitGutterDocument *gdoc)
{
  /* a commit touches HEAD, the reflog and refs in quick succession */
  git_gutter_document_clear_source (&gdoc->refresh_timeout);
  gdoc->refresh_timeout = g_timeout_add (REFRESH_DELAY, git_gutter_document_refresh_timeout, gdoc);
}



static GFileMonitor *
git_gutter_document_monitor (GitGutterDocument *gdoc,
                             const gchar *path)
{
  GFileMonitor *monitor;
  GFile *file;

  file = g_file_new_for_path (path);
  monitor = g_file_monitor_file (file, G_FILE_MONITOR_NONE, NULL, NULL);
  g_object_unref (file);

  if (monitor != NULL)
    g_signal_connect_swapped (monitor, "changed",
                              G_CALLBACK (git_gutter_document_monitor_changed), gdoc);

  return monitor;
}



static gboolean
git_gutter_document_poll (gpointer data)
{
  GitGutterDocument *gdoc = data;

  /* only the visible tab: a background tab is refreshed when it is shown */
  if (gtk_widget_get_mapped (GTK_WIDGET (gdoc->document)))
    git_gutter_document_refresh_head (gdoc);

  return TRUE;
}



/*
 * Repo
 */

static void
git_gutter_document_reset (GitGutterDocument *gdoc)
{
  git_gutter_document_renew (&gdoc->repo_cancel);
  git_gutter_document_renew (&gdoc->diff_cancel);
  git_gutter_document_clear_source (&gdoc->refresh_timeout);

  g_clear_object (&gdoc->head_monitor);
  g_clear_object (&gdoc->reflog_monitor);

  g_clear_pointer (&gdoc->toplevel, g_free);
  g_clear_pointer (&gdoc->gitdir, g_free);
  g_clear_pointer (&gdoc->relpath, g_free);
  g_clear_pointer (&gdoc->head_oid, g_free);

  gdoc->base_known = FALSE;
  git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
  gdoc->base_known = FALSE;
}



static void
git_gutter_document_repo_finished (gint status,
                                   GBytes *out,
                                   gpointer data)
{
  GitGutterDocument *gdoc = data;
  GFile *location;
  gchar **lines = NULL, *path, *real, *dir, *real_dir, *base, *toplevel, *reflog;

  location = mousepad_file_get_location (gdoc->document->file);
  path = (location != NULL) ? g_file_get_path (location) : NULL;

  if (status == 0 && out != NULL && path != NULL)
    {
      /* GBytes data is not NUL-terminated */
      gchar *text = g_strndup (g_bytes_get_data (out, NULL), g_bytes_get_size (out));

      lines = g_strsplit (text, "\n", 3);
      g_free (text);
    }

  if (lines == NULL || g_strv_length (lines) < 2 || *lines[0] == '\0' || *lines[1] == '\0')
    {
      /* not in a work tree (or bare repo, or no git) */
      git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
      git_gutter_document_schedule_diff (gdoc, 0);
      g_strfreev (lines);
      g_free (path);
      return;
    }

  /* resolve symlinks the way git does, so the path is relative to the real top level */
  dir = g_path_get_dirname (path);
  base = g_path_get_basename (path);
  real_dir = realpath (dir, NULL);
  real = (real_dir != NULL) ? g_build_filename (real_dir, base, NULL) : NULL;
  if (real != NULL && g_file_test (real, G_FILE_TEST_IS_SYMLINK))
    {
      gchar *target = realpath (real, NULL);

      if (target != NULL)
        {
          g_free (real);
          real = g_strdup (target);
          free (target);
        }
    }

  toplevel = realpath (lines[0], NULL);

  if (real != NULL && toplevel != NULL && g_str_has_prefix (real, toplevel)
      && real[strlen (toplevel)] == G_DIR_SEPARATOR)
    {
      gdoc->toplevel = g_strdup (toplevel);
      gdoc->gitdir = g_strdup (lines[1]);
      gdoc->relpath = g_strdup (real + strlen (toplevel) + 1);

      /* HEAD moves on checkout; the reflog grows on commit, reset, rebase, ... */
      path = (g_free (path), g_build_filename (gdoc->gitdir, "HEAD", NULL));
      gdoc->head_monitor = git_gutter_document_monitor (gdoc, path);
      reflog = g_build_filename (gdoc->gitdir, "logs", "HEAD", NULL);
      gdoc->reflog_monitor = git_gutter_document_monitor (gdoc, reflog);
      g_free (reflog);

      git_gutter_document_refresh_head (gdoc);
    }
  else
    {
      git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
      git_gutter_document_schedule_diff (gdoc, 0);
    }

  free (toplevel);
  free (real_dir);
  g_free (real);
  g_free (base);
  g_free (dir);
  g_free (path);
  g_strfreev (lines);
}



static void
git_gutter_document_location_changed (GitGutterDocument *gdoc)
{
  const gchar *args[] = { "rev-parse", "--show-toplevel", "--absolute-git-dir", NULL };
  GFile *location;
  gchar *path, *dir;

  git_gutter_document_reset (gdoc);

  location = mousepad_file_location_is_set (gdoc->document->file)
               ? mousepad_file_get_location (gdoc->document->file)
               : NULL;

  /* local files only */
  path = (location != NULL) ? g_file_get_path (location) : NULL;
  if (path == NULL)
    {
      git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
      git_gutter_document_schedule_diff (gdoc, 0);
      return;
    }

  dir = g_path_get_dirname (path);
  if (g_file_test (dir, G_FILE_TEST_IS_DIR))
    git_gutter_git_run (dir, args, gdoc->repo_cancel, git_gutter_document_repo_finished, gdoc);
  else
    {
      git_gutter_document_set_mode (gdoc, MODE_NONE, NULL);
      git_gutter_document_schedule_diff (gdoc, 0);
    }

  g_free (dir);
  g_free (path);
}



/*
 * Buffer
 */

static void
git_gutter_document_buffer_changed (GitGutterDocument *gdoc)
{
  gdoc->generation++;

  /* keep the markers roughly in place while typing, until the diff lands */
  if (gdoc->states != NULL)
    {
      guint n_lines = gtk_text_buffer_get_line_count (gdoc->document->buffer);

      if (n_lines != gdoc->n_states)
        {
          gdoc->states = g_realloc (gdoc->states, n_lines);
          if (n_lines > gdoc->n_states)
            memset (gdoc->states + gdoc->n_states, GIT_GUTTER_LINE_NONE, n_lines - gdoc->n_states);

          gdoc->n_states = n_lines;
          git_gutter_renderer_set_states (GIT_GUTTER_RENDERER (gdoc->renderer), gdoc->states, n_lines);
        }
    }

  git_gutter_document_schedule_diff (gdoc, DIFF_DELAY);
}



static void
git_gutter_document_modified_changed (GitGutterDocument *gdoc)
{
  /* whether a save would add the final end of line depends on it */
  gdoc->generation++;
  git_gutter_document_schedule_diff (gdoc, DIFF_DELAY);
}



/*
 * Peek
 */

static gchar *
git_gutter_document_decode (GitGutterDocument *gdoc,
                            GByteArray *bytes)
{
  MousepadEncoding encoding = mousepad_file_get_encoding (gdoc->document->file);
  const gchar *charset = mousepad_encoding_get_charset (encoding);
  gchar *text = NULL, *valid, **lines;
  guint n;
  gsize len;

  if (encoding != MOUSEPAD_ENCODING_UTF_8 && charset != NULL)
    text = g_convert_with_fallback ((const gchar *) bytes->data, bytes->len,
                                    "UTF-8", charset, "?", NULL, NULL, NULL);

  if (text == NULL)
    text = g_strndup ((const gchar *) bytes->data, bytes->len);

  /* a BOM can only be on the first line of the file */
  if (g_str_has_prefix (text, "\xef\xbb\xbf"))
    memmove (text, text + 3, strlen (text + 3) + 1);

  /* DOS line endings: the '\r' stays at the end of each line in the diff */
  lines = g_strsplit (text, "\n", -1);
  for (n = 0; lines[n] != NULL; n++)
    {
      len = strlen (lines[n]);
      if (len > 0 && lines[n][len - 1] == '\r')
        lines[n][len - 1] = '\0';
    }

  g_free (text);
  text = g_strjoinv ("\n", lines);
  g_strfreev (lines);

  valid = g_utf8_make_valid (text, -1);
  g_free (text);

  return valid;
}



static void
git_gutter_document_peek (GitGutterDocument *gdoc,
                          guint line,
                          GdkRectangle *area)
{
  GtkTextView *view = GTK_TEXT_VIEW (gdoc->document->textview);
  GitGutterHunk *hunk;
  GtkWidget *box, *title, *label, *scrolled;
  GtkCssProvider *provider;
  PangoAttrList *attrs;
  GdkRectangle rect;
  gchar *text;
  gint bx, by, wx, wy;

  if (gdoc->hunks == NULL || (hunk = git_gutter_diff_find_hunk (gdoc->hunks, line)) == NULL
      || hunk->old_lines == NULL)
    return;

  if (gdoc->popover != NULL)
    gtk_widget_destroy (gdoc->popover);

  /* gutter window coordinates -> text view widget coordinates */
  gtk_text_view_window_to_buffer_coords (view, GTK_TEXT_WINDOW_LEFT, area->x, area->y, &bx, &by);
  gtk_text_view_buffer_to_window_coords (view, GTK_TEXT_WINDOW_WIDGET, bx, by, &wx, &wy);
  rect.x = wx + area->width;
  rect.y = wy;
  rect.width = 1;
  rect.height = area->height;

  gdoc->popover = gtk_popover_new (GTK_WIDGET (view));
  g_object_add_weak_pointer (G_OBJECT (gdoc->popover), (gpointer *) &gdoc->popover);
  gtk_popover_set_pointing_to (GTK_POPOVER (gdoc->popover), &rect);
  gtk_popover_set_position (GTK_POPOVER (gdoc->popover), GTK_POS_RIGHT);
  g_signal_connect (gdoc->popover, "closed", G_CALLBACK (gtk_widget_destroy), NULL);

  box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_container_set_border_width (GTK_CONTAINER (box), 6);
  gtk_container_add (GTK_CONTAINER (gdoc->popover), box);

  title = gtk_label_new (NULL);
  text = g_strdup_printf ("<b>%s</b>  <small>HEAD, line %u</small>",
                          hunk->kind == GIT_GUTTER_HUNK_DELETED ? _("Deleted lines") : _("Before"),
                          hunk->old_start);
  gtk_label_set_markup (GTK_LABEL (title), text);
  gtk_label_set_xalign (GTK_LABEL (title), 0.0);
  gtk_box_pack_start (GTK_BOX (box), title, FALSE, FALSE, 0);
  g_free (text);

  text = git_gutter_document_decode (gdoc, hunk->old_lines);
  label = gtk_label_new (text);
  g_free (text);

  gtk_label_set_selectable (GTK_LABEL (label), TRUE);
  gtk_label_set_xalign (GTK_LABEL (label), 0.0);
  gtk_label_set_yalign (GTK_LABEL (label), 0.0);
  attrs = pango_attr_list_new ();
  pango_attr_list_insert (attrs, pango_attr_family_new ("monospace"));
  gtk_label_set_attributes (GTK_LABEL (label), attrs);
  pango_attr_list_unref (attrs);

  /* a red tint that works on light and dark themes */
  provider = gtk_css_provider_new ();
  gtk_css_provider_load_from_data (provider,
                                   "label { background-color: alpha(#cc0000, 0.15); padding: 4px 6px; }",
                                   -1, NULL);
  gtk_style_context_add_provider (gtk_widget_get_style_context (label),
                                  GTK_STYLE_PROVIDER (provider),
                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  g_object_unref (provider);

  scrolled = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled),
                                  GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (scrolled), TRUE);
  gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scrolled), TRUE);
  gtk_scrolled_window_set_max_content_width (GTK_SCROLLED_WINDOW (scrolled), 900);
  gtk_scrolled_window_set_max_content_height (GTK_SCROLLED_WINDOW (scrolled), 400);
  gtk_container_add (GTK_CONTAINER (scrolled), label);
  gtk_box_pack_start (GTK_BOX (box), scrolled, TRUE, TRUE, 0);

  gtk_widget_show_all (box);
  gtk_popover_popup (GTK_POPOVER (gdoc->popover));

  /* a focused selectable label selects everything: keep it copyable, not highlighted */
  gtk_label_select_region (GTK_LABEL (label), 0, 0);

  g_debug ("%s: peek line %u: %s, %u old line(s) from HEAD line %u",
           gdoc->relpath != NULL ? gdoc->relpath : "-", line + 1,
           hunk->kind == GIT_GUTTER_HUNK_DELETED ? "deleted" : "modified",
           hunk->old_count, hunk->old_start);
}



/*
 * Attach / detach
 */

static gchar *
git_gutter_document_temp_path (const gchar *suffix)
{
  static guint counter = 0;
  gchar *dir, *name, *path;

  dir = g_build_filename (g_get_user_runtime_dir (), "mousepad-git-gutter", NULL);
  g_mkdir_with_parents (dir, 0700);

  name = g_strdup_printf ("%d-%u-%s", (gint) getpid (), counter++, suffix);
  path = g_build_filename (dir, name, NULL);

  g_free (name);
  g_free (dir);

  return path;
}



static void
git_gutter_document_destroyed (MousepadDocument *document)
{
  git_gutter_document_detach (document);
}



void
git_gutter_document_attach (MousepadDocument *document)
{
  GitGutterDocument *gdoc;

  g_return_if_fail (MOUSEPAD_IS_DOCUMENT (document));

  if (git_gutter_document_get (document) != NULL)
    return;

  gdoc = g_new0 (GitGutterDocument, 1);
  gdoc->document = document;
  gdoc->repo_cancel = g_cancellable_new ();
  gdoc->diff_cancel = g_cancellable_new ();
  gdoc->base_path = git_gutter_document_temp_path ("base");
  gdoc->current_path = git_gutter_document_temp_path ("current");
  g_object_set_data (G_OBJECT (document), DATA_KEY, gdoc);

  gdoc->renderer = g_object_ref_sink (git_gutter_renderer_new ());
  git_gutter_renderer_insert (GIT_GUTTER_RENDERER (gdoc->renderer), GTK_SOURCE_VIEW (document->textview));
  g_signal_connect_swapped (gdoc->renderer, "peek", G_CALLBACK (git_gutter_document_peek), gdoc);

  g_signal_connect_swapped (document->buffer, "changed",
                            G_CALLBACK (git_gutter_document_buffer_changed), gdoc);
  g_signal_connect_swapped (document->buffer, "modified-changed",
                            G_CALLBACK (git_gutter_document_modified_changed), gdoc);
  g_signal_connect_swapped (document->file, "location-changed",
                            G_CALLBACK (git_gutter_document_location_changed), gdoc);
  g_signal_connect (document, "destroy", G_CALLBACK (git_gutter_document_destroyed), NULL);

  gdoc->poll_timeout = g_timeout_add_seconds (POLL_INTERVAL, git_gutter_document_poll, gdoc);

  git_gutter_document_location_changed (gdoc);
}



void
git_gutter_document_detach (MousepadDocument *document)
{
  GitGutterDocument *gdoc;
  GtkSourceGutter *gutter;

  g_return_if_fail (MOUSEPAD_IS_DOCUMENT (document));

  if ((gdoc = git_gutter_document_get (document)) == NULL)
    return;

  g_object_set_data (G_OBJECT (document), DATA_KEY, NULL);

  /* cancel first: callbacks of cancelled operations never run */
  g_cancellable_cancel (gdoc->repo_cancel);
  g_cancellable_cancel (gdoc->diff_cancel);
  g_clear_object (&gdoc->repo_cancel);
  g_clear_object (&gdoc->diff_cancel);

  git_gutter_document_clear_source (&gdoc->diff_timeout);
  git_gutter_document_clear_source (&gdoc->refresh_timeout);
  git_gutter_document_clear_source (&gdoc->poll_timeout);

  g_clear_object (&gdoc->head_monitor);
  g_clear_object (&gdoc->reflog_monitor);

  g_signal_handlers_disconnect_by_data (document->buffer, gdoc);
  g_signal_handlers_disconnect_by_data (document->file, gdoc);
  mousepad_disconnect_by_func (document, git_gutter_document_destroyed, NULL);
  g_signal_handlers_disconnect_by_data (gdoc->renderer, gdoc);

  if (gdoc->popover != NULL)
    gtk_widget_destroy (gdoc->popover);

  gutter = gtk_source_view_get_gutter (GTK_SOURCE_VIEW (document->textview), GTK_TEXT_WINDOW_LEFT);
  gtk_source_gutter_remove (gutter, gdoc->renderer);
  g_object_unref (gdoc->renderer);

  g_remove (gdoc->base_path);
  g_remove (gdoc->current_path);
  g_free (gdoc->base_path);
  g_free (gdoc->current_path);

  if (gdoc->hunks != NULL)
    g_ptr_array_unref (gdoc->hunks);

  g_clear_pointer (&gdoc->base, g_bytes_unref);
  g_free (gdoc->states);
  g_free (gdoc->toplevel);
  g_free (gdoc->gitdir);
  g_free (gdoc->relpath);
  g_free (gdoc->head_oid);
  g_free (gdoc);
}



void
git_gutter_document_refresh (MousepadDocument *document)
{
  GitGutterDocument *gdoc;

  if ((gdoc = git_gutter_document_get (document)) != NULL)
    git_gutter_document_refresh_head (gdoc);
}
