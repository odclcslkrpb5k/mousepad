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

#ifndef __GIT_GUTTER_DIFF_H__
#define __GIT_GUTTER_DIFF_H__

#include <glib.h>

G_BEGIN_DECLS

/* per-line state flags, one byte per buffer line */
typedef enum
{
  GIT_GUTTER_LINE_NONE = 0,
  GIT_GUTTER_LINE_ADDED = 1 << 0,
  GIT_GUTTER_LINE_MODIFIED = 1 << 1,
  GIT_GUTTER_LINE_DELETED_ABOVE = 1 << 2, /* lines were removed just above this line */
  GIT_GUTTER_LINE_DELETED_BELOW = 1 << 3, /* lines were removed just below this line */
} GitGutterLineState;

typedef enum
{
  GIT_GUTTER_HUNK_ADDED,
  GIT_GUTTER_HUNK_MODIFIED,
  GIT_GUTTER_HUNK_DELETED,
} GitGutterHunkKind;

typedef struct
{
  GitGutterHunkKind kind;

  /* as in the "@@ -old_start,old_count +new_start,new_count @@" header (1-based) */
  guint old_start, old_count;
  guint new_start, new_count;

  /* the removed lines, as raw bytes in the file encoding, '\n'-separated, without
   * the leading '-' and without a final '\n'; NULL if old_count == 0 */
  GByteArray *old_lines;
} GitGutterHunk;

/* Parses the output of `git diff --no-index -U0`. Returns a GPtrArray of
 * GitGutterHunk (owning, free with g_ptr_array_unref). Returns NULL if the
 * output is a "Binary files differ" diff. Empty output gives an empty array. */
GPtrArray *
git_gutter_diff_parse (const gchar *output,
                       gsize length);

/* Fills @states (n_lines bytes) from @hunks. Lines out of range are ignored. */
void
git_gutter_diff_fill_states (GPtrArray *hunks,
                             guint8 *states,
                             guint n_lines);

/* Returns the hunk a click on 0-based buffer @line refers to, or NULL. Where a
 * deletion wedge shares a line with another hunk, the one with old lines to
 * show wins: modified, then deleted, then added. */
GitGutterHunk *
git_gutter_diff_find_hunk (GPtrArray *hunks,
                           guint line);

G_END_DECLS

#endif /* !__GIT_GUTTER_DIFF_H__ */
