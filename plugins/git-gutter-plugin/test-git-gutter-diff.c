/*
 * Unit tests for the git gutter diff parser.
 *
 * The literal cases pin the parser; the "real git" cases run the same
 * `git diff --no-index -U0` command line the plugin uses, so a change in git's
 * output format (or in our flags) fails here instead of in the editor.
 */

#include "git-gutter-diff.h"
#include "git-gutter-git.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>



static GPtrArray *
parse (const gchar *output)
{
  return git_gutter_diff_parse (output, strlen (output));
}



static gchar *
states_string (GPtrArray *hunks,
               guint n_lines)
{
  guint8 *states = g_new0 (guint8, n_lines);
  GString *str = g_string_new (NULL);
  guint n;

  git_gutter_diff_fill_states (hunks, states, n_lines);
  for (n = 0; n < n_lines; n++)
    {
      if (states[n] & GIT_GUTTER_LINE_ADDED)
        g_string_append_c (str, 'A');
      else if (states[n] & GIT_GUTTER_LINE_MODIFIED)
        g_string_append_c (str, 'M');
      else
        g_string_append_c (str, '.');

      if (states[n] & GIT_GUTTER_LINE_DELETED_ABOVE)
        g_string_append_c (str, '^');
      if (states[n] & GIT_GUTTER_LINE_DELETED_BELOW)
        g_string_append_c (str, 'v');
    }

  g_free (states);
  return g_string_free (str, FALSE);
}



static gchar *
old_lines (GitGutterHunk *hunk)
{
  if (hunk->old_lines == NULL)
    return NULL;

  return g_strndup ((const gchar *) hunk->old_lines->data, hunk->old_lines->len);
}



static void
test_empty (void)
{
  GPtrArray *hunks = parse ("");

  g_assert_nonnull (hunks);
  g_assert_cmpuint (hunks->len, ==, 0);
  g_ptr_array_unref (hunks);
}



static void
test_binary (void)
{
  GPtrArray *hunks = parse ("diff --git a/x b/x\nindex 1..2 100644\nBinary files a/x and b/x differ\n");

  g_assert_null (hunks);
}



static void
test_kinds (void)
{
  const gchar *output =
    "diff --git a/a b/b\n"
    "index 1..2 100644\n"
    "--- a/a\n"
    "+++ b/b\n"
    "@@ -0,0 +1,2 @@\n"
    "+new1\n"
    "+new2\n"
    "@@ -5 +7 @@ int foo (void)\n"
    "-old five\n"
    "+new seven\n"
    "@@ -9,2 +10,0 @@\n"
    "--- looks like a header\n"
    "-gone\n";
  GPtrArray *hunks = parse (output);
  GitGutterHunk *hunk;
  gchar *str;

  g_assert_cmpuint (hunks->len, ==, 3);

  hunk = g_ptr_array_index (hunks, 0);
  g_assert_cmpint (hunk->kind, ==, GIT_GUTTER_HUNK_ADDED);
  g_assert_cmpuint (hunk->new_start, ==, 1);
  g_assert_cmpuint (hunk->new_count, ==, 2);
  g_assert_null (hunk->old_lines);

  hunk = g_ptr_array_index (hunks, 1);
  g_assert_cmpint (hunk->kind, ==, GIT_GUTTER_HUNK_MODIFIED);
  g_assert_cmpuint (hunk->old_count, ==, 1);
  g_assert_cmpuint (hunk->new_start, ==, 7);
  str = old_lines (hunk);
  g_assert_cmpstr (str, ==, "old five");
  g_free (str);

  hunk = g_ptr_array_index (hunks, 2);
  g_assert_cmpint (hunk->kind, ==, GIT_GUTTER_HUNK_DELETED);
  str = old_lines (hunk);
  g_assert_cmpstr (str, ==, "-- looks like a header\ngone");
  g_free (str);

  str = states_string (hunks, 11);
  g_assert_cmpstr (str, ==, "AA....M...v.^");
  g_free (str);

  g_assert_null (git_gutter_diff_find_hunk (hunks, 3));
  g_assert_true (git_gutter_diff_find_hunk (hunks, 6) == g_ptr_array_index (hunks, 1));
  g_assert_true (git_gutter_diff_find_hunk (hunks, 9) == g_ptr_array_index (hunks, 2));
  g_assert_true (git_gutter_diff_find_hunk (hunks, 10) == g_ptr_array_index (hunks, 2));

  g_ptr_array_unref (hunks);
}



static void
test_deleted_at_top (void)
{
  GPtrArray *hunks = parse ("@@ -1,2 +0,0 @@\n-a\n-b\n");
  gchar *str = states_string (hunks, 3);

  g_assert_cmpstr (str, ==, ".^..");
  g_assert_nonnull (git_gutter_diff_find_hunk (hunks, 0));
  g_free (str);
  g_ptr_array_unref (hunks);
}



static void
test_find_precedence (void)
{
  /* line 2 is added, and line 3 was removed right after it (wedge on 1-based 2 and 3) */
  GPtrArray *hunks = parse ("@@ -0,0 +2 @@\n+new\n@@ -3 +2,0 @@\n-gone\n@@ -5 +3 @@\n-old\n+mod\n");
  GitGutterHunk *hunk;

  /* 0-based line 1: added + wedge below -> the deletion (it has text to show) */
  hunk = git_gutter_diff_find_hunk (hunks, 1);
  g_assert_nonnull (hunk);
  g_assert_cmpint (hunk->kind, ==, GIT_GUTTER_HUNK_DELETED);

  /* 0-based line 2: modified + wedge above -> the modification */
  hunk = git_gutter_diff_find_hunk (hunks, 2);
  g_assert_nonnull (hunk);
  g_assert_cmpint (hunk->kind, ==, GIT_GUTTER_HUNK_MODIFIED);

  g_ptr_array_unref (hunks);
}



static void
test_out_of_range (void)
{
  /* a stale diff for a longer buffer must not write past the states array */
  GPtrArray *hunks = parse ("@@ -0,0 +3,10 @@\n@@ -1 +40,0 @@\n-x\n");
  gchar *str = states_string (hunks, 4);

  g_assert_cmpstr (str, ==, "..AA");
  g_free (str);
  g_ptr_array_unref (hunks);
}



/* real git */

static gchar *tmpdir = NULL;



static gchar *
real_diff (const gchar *base,
           gsize base_len,
           const gchar *current,
           gsize current_len,
           guint n_lines)
{
  GSubprocess *process;
  GBytes *out = NULL;
  GError *error = NULL;
  GPtrArray *hunks;
  gchar *base_path, *current_path, *str;
  gchar **argv;

  base_path = g_build_filename (tmpdir, "base", NULL);
  current_path = g_build_filename (tmpdir, "current", NULL);
  g_assert_true (g_file_set_contents (base_path, base, base_len, NULL));
  g_assert_true (g_file_set_contents (current_path, current, current_len, NULL));

  argv = git_gutter_git_diff_argv (base_path, current_path);
  process = g_subprocess_newv ((const gchar *const *) argv,
                               G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                               &error);
  g_assert_no_error (error);
  g_assert_true (g_subprocess_communicate (process, NULL, NULL, &out, NULL, &error));
  g_assert_no_error (error);

  /* 0: no difference, 1: differences */
  g_assert_true (g_subprocess_get_if_exited (process));
  g_assert_cmpint (g_subprocess_get_exit_status (process), <=, 1);

  hunks = git_gutter_diff_parse (g_bytes_get_data (out, NULL), g_bytes_get_size (out));
  g_assert_nonnull (hunks);
  str = states_string (hunks, n_lines);

  g_ptr_array_unref (hunks);
  g_bytes_unref (out);
  g_object_unref (process);
  g_strfreev (argv);
  g_free (base_path);
  g_free (current_path);

  return str;
}



static void
test_real_git (void)
{
  gchar *str;

  if (g_find_program_in_path ("git") == NULL)
    {
      g_test_skip ("git not found");
      return;
    }

  /* identical */
  str = real_diff ("a\nb\n", 4, "a\nb\n", 4, 2);
  g_assert_cmpstr (str, ==, "..");
  g_free (str);

  /* add, modify, delete */
  str = real_diff ("1\n2\n3\n4\n5\n", 10, "1\nX\n3\n5\nnew\n", 12, 5);
  g_assert_cmpstr (str, ==, ".M.v.^A");
  g_free (str);

  /* only the missing final newline differs: the last line is modified */
  str = real_diff ("a\nb\n", 4, "a\nb", 3, 2);
  g_assert_cmpstr (str, ==, ".M");
  g_free (str);

  /* CRLF on both sides is not a change */
  str = real_diff ("a\r\nb\r\n", 6, "a\r\nB\r\n", 6, 2);
  g_assert_cmpstr (str, ==, ".M");
  g_free (str);

  /* empty base: everything is added */
  str = real_diff ("", 0, "x\ny\n", 4, 2);
  g_assert_cmpstr (str, ==, "AA");
  g_free (str);

  /* NUL bytes and invalid UTF-8 must still give a line diff (--text) */
  str = real_diff ("a\n\xff\x00z\n", 6, "a\n\xfe\x00z\n", 6, 2);
  g_assert_cmpstr (str, ==, ".M");
  g_free (str);
}



int
main (int argc,
      char **argv)
{
  gint ret;

  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/git-gutter/diff/empty", test_empty);
  g_test_add_func ("/git-gutter/diff/binary", test_binary);
  g_test_add_func ("/git-gutter/diff/kinds", test_kinds);
  g_test_add_func ("/git-gutter/diff/deleted-at-top", test_deleted_at_top);
  g_test_add_func ("/git-gutter/diff/find-precedence", test_find_precedence);
  g_test_add_func ("/git-gutter/diff/out-of-range", test_out_of_range);
  g_test_add_func ("/git-gutter/diff/real-git", test_real_git);

  tmpdir = g_dir_make_tmp ("git-gutter-test-XXXXXX", NULL);
  ret = g_test_run ();

  if (tmpdir != NULL)
    {
      gchar *path;

      path = g_build_filename (tmpdir, "base", NULL);
      g_remove (path);
      g_free (path);
      path = g_build_filename (tmpdir, "current", NULL);
      g_remove (path);
      g_free (path);
      g_rmdir (tmpdir);
      g_free (tmpdir);
    }

  return ret;
}
