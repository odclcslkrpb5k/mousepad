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

#include "git-gutter-diff.h"

#include <stdlib.h>
#include <string.h>



static void
git_gutter_hunk_free (gpointer data)
{
  GitGutterHunk *hunk = data;

  if (hunk->old_lines != NULL)
    g_byte_array_unref (hunk->old_lines);

  g_free (hunk);
}



/* parses "N" or "N,M" at *p; M defaults to 1 */
static gboolean
git_gutter_diff_parse_range (const gchar **p,
                             const gchar *end,
                             guint *start,
                             guint *count)
{
  gchar *next;
  guint64 value;

  if (*p >= end || !g_ascii_isdigit (**p))
    return FALSE;

  value = g_ascii_strtoull (*p, &next, 10);
  if (next > end || value > G_MAXUINT)
    return FALSE;

  *start = value;
  *count = 1;
  *p = next;

  if (*p < end && **p == ',')
    {
      (*p)++;
      if (*p >= end || !g_ascii_isdigit (**p))
        return FALSE;

      value = g_ascii_strtoull (*p, &next, 10);
      if (next > end || value > G_MAXUINT)
        return FALSE;

      *count = value;
      *p = next;
    }

  return TRUE;
}



/* parses "@@ -a[,b] +c[,d] @@..." */
static GitGutterHunk *
git_gutter_diff_parse_header (const gchar *line,
                              const gchar *end)
{
  GitGutterHunk hunk = { 0 };
  const gchar *p = line + 2;

  if (p >= end || *p != ' ')
    return NULL;
  p++;

  if (p >= end || *p != '-')
    return NULL;
  p++;

  if (!git_gutter_diff_parse_range (&p, end, &hunk.old_start, &hunk.old_count))
    return NULL;

  if (end - p < 2 || p[0] != ' ' || p[1] != '+')
    return NULL;
  p += 2;

  if (!git_gutter_diff_parse_range (&p, end, &hunk.new_start, &hunk.new_count))
    return NULL;

  if (end - p < 3 || strncmp (p, " @@", 3) != 0)
    return NULL;

  if (hunk.old_count == 0 && hunk.new_count == 0)
    return NULL;
  else if (hunk.old_count == 0)
    hunk.kind = GIT_GUTTER_HUNK_ADDED;
  else if (hunk.new_count == 0)
    hunk.kind = GIT_GUTTER_HUNK_DELETED;
  else
    hunk.kind = GIT_GUTTER_HUNK_MODIFIED;

  if (hunk.old_count > 0)
    hunk.old_lines = g_byte_array_new ();

  {
    GitGutterHunk *copy = g_new (GitGutterHunk, 1);

    *copy = hunk;
    return copy;
  }
}



GPtrArray *
git_gutter_diff_parse (const gchar *output,
                       gsize length)
{
  GPtrArray *hunks;
  GitGutterHunk *hunk = NULL;
  const gchar *line, *eol, *end = output + length;

  hunks = g_ptr_array_new_with_free_func (git_gutter_hunk_free);

  for (line = output; line < end; line = eol + 1)
    {
      eol = memchr (line, '\n', end - line);
      if (eol == NULL)
        eol = end;

      /* lines before the first hunk are the file header: "diff --git", "index",
       * "--- a/...", "+++ b/...", "Binary files ... differ", mode lines, ... */
      if (end - line >= 2 && line[0] == '@' && line[1] == '@')
        {
          hunk = git_gutter_diff_parse_header (line, eol);
          if (hunk != NULL)
            g_ptr_array_add (hunks, hunk);
        }
      else if (hunk == NULL)
        {
          if (eol - line >= 13 && strncmp (line, "Binary files ", 13) == 0)
            {
              g_ptr_array_unref (hunks);
              return NULL;
            }
        }
      else if (line < eol && line[0] == '-' && hunk->old_lines != NULL)
        {
          /* inside a hunk a '-' line is always a removed line, even "--- x" */
          if (hunk->old_lines->len > 0)
            g_byte_array_append (hunk->old_lines, (const guint8 *) "\n", 1);

          g_byte_array_append (hunk->old_lines, (const guint8 *) line + 1, eol - line - 1);
        }

      /* '+', ' ' and "\ No newline at end of file" lines carry nothing we need */
    }

  return hunks;
}



void
git_gutter_diff_fill_states (GPtrArray *hunks,
                             guint8 *states,
                             guint n_lines)
{
  GitGutterHunk *hunk;
  guint n, line, last;

  memset (states, GIT_GUTTER_LINE_NONE, n_lines);

  for (n = 0; n < hunks->len; n++)
    {
      hunk = g_ptr_array_index (hunks, n);

      if (hunk->kind == GIT_GUTTER_HUNK_DELETED)
        {
          /* the removed block sat between 0-based lines new_start - 1 and new_start
           * (new_start == 0: top of file): each side draws its half of the wedge */
          if (hunk->new_start > 0 && hunk->new_start - 1 < n_lines)
            states[hunk->new_start - 1] |= GIT_GUTTER_LINE_DELETED_BELOW;
          if (hunk->new_start < n_lines)
            states[hunk->new_start] |= GIT_GUTTER_LINE_DELETED_ABOVE;

          continue;
        }

      last = MIN (hunk->new_start - 1 + hunk->new_count, n_lines);
      for (line = hunk->new_start - 1; line < last; line++)
        states[line] |= (hunk->kind == GIT_GUTTER_HUNK_ADDED)
                          ? GIT_GUTTER_LINE_ADDED
                          : GIT_GUTTER_LINE_MODIFIED;
    }
}



GitGutterHunk *
git_gutter_diff_find_hunk (GPtrArray *hunks,
                           guint line)
{
  /* rank: a modified hunk, then a deletion, then an added hunk (nothing to peek) */
  static const gint rank[] = {
    [GIT_GUTTER_HUNK_MODIFIED] = 3,
    [GIT_GUTTER_HUNK_DELETED] = 2,
    [GIT_GUTTER_HUNK_ADDED] = 1,
  };
  GitGutterHunk *hunk, *best = NULL;
  gboolean match;
  guint n, first;

  for (n = 0; n < hunks->len; n++)
    {
      hunk = g_ptr_array_index (hunks, n);

      if (hunk->kind == GIT_GUTTER_HUNK_DELETED)
        /* either line around the gap (see git_gutter_diff_fill_states) */
        match = line == hunk->new_start || (hunk->new_start > 0 && line == hunk->new_start - 1);
      else
        {
          first = hunk->new_start - 1;
          match = line >= first && line < first + hunk->new_count;
        }

      if (match && (best == NULL || rank[hunk->kind] > rank[best->kind]))
        best = hunk;
    }

  return best;
}
