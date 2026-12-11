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

#include "git-gutter-git.h"



/* config overrides that keep the user's git configuration out of our parsing */
static const gchar *const git_overrides[] = {
  "git",
  "--no-pager",
  "-c", "core.quotePath=false",
  "-c", "diff.noprefix=false",
  "-c", "diff.mnemonicPrefix=false",
  "-c", "diff.relative=false",
  "-c", "color.ui=false",
  NULL
};



static gchar **
git_gutter_git_argv (const gchar *const *args)
{
  GPtrArray *argv = g_ptr_array_new ();
  guint n;

  for (n = 0; git_overrides[n] != NULL; n++)
    g_ptr_array_add (argv, g_strdup (git_overrides[n]));

  for (n = 0; args[n] != NULL; n++)
    g_ptr_array_add (argv, g_strdup (args[n]));

  g_ptr_array_add (argv, NULL);

  return (gchar **) g_ptr_array_free (argv, FALSE);
}



gchar **
git_gutter_git_diff_argv (const gchar *base_path,
                          const gchar *current_path)
{
  const gchar *args[] = {
    "diff", "--no-index", "--no-color", "--no-ext-diff", "--no-textconv",
    "--text", "--unified=0", "--diff-algorithm=myers", "--ignore-submodules",
    "--", base_path, current_path, NULL
  };

  return git_gutter_git_argv (args);
}



typedef struct
{
  GitGutterGitCallback callback;
  gpointer user_data;
  GCancellable *cancellable;
} GitGutterGitData;



static void
git_gutter_git_finished (GObject *object,
                         GAsyncResult *result,
                         gpointer data)
{
  GSubprocess *process = G_SUBPROCESS (object);
  GitGutterGitData *gdata = data;
  GBytes *out = NULL;
  GError *error = NULL;
  gint status = -1;

  if (g_subprocess_communicate_finish (process, result, &out, NULL, &error))
    {
      if (g_subprocess_get_if_exited (process))
        status = g_subprocess_get_exit_status (process);
    }
  else
    g_error_free (error);

  /* cancelled: the owner may be gone, don't touch it */
  if (!g_cancellable_is_cancelled (gdata->cancellable))
    gdata->callback (status, out, gdata->user_data);

  if (out != NULL)
    g_bytes_unref (out);

  g_object_unref (gdata->cancellable);
  g_free (gdata);
}



static void
git_gutter_git_run_argv (const gchar *cwd,
                         gchar **argv,
                         GCancellable *cancellable,
                         GitGutterGitCallback callback,
                         gpointer user_data)
{
  GSubprocessLauncher *launcher;
  GSubprocess *process;
  GitGutterGitData *gdata;
  GError *error = NULL;

  g_return_if_fail (G_IS_CANCELLABLE (cancellable));

  launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_STDOUT_PIPE
                                        | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
  g_subprocess_launcher_set_cwd (launcher, cwd);

  /* never prompt, never page, never let a repo hook ask for credentials */
  g_subprocess_launcher_setenv (launcher, "GIT_TERMINAL_PROMPT", "0", TRUE);
  g_subprocess_launcher_setenv (launcher, "GIT_OPTIONAL_LOCKS", "0", TRUE);
  g_subprocess_launcher_setenv (launcher, "LC_ALL", "C", TRUE);

  process = g_subprocess_launcher_spawnv (launcher, (const gchar *const *) argv, &error);
  g_object_unref (launcher);
  g_strfreev (argv);

  if (process == NULL)
    {
      /* git not installed, or cwd vanished */
      g_error_free (error);
      if (!g_cancellable_is_cancelled (cancellable))
        callback (-1, NULL, user_data);

      return;
    }

  gdata = g_new (GitGutterGitData, 1);
  gdata->callback = callback;
  gdata->user_data = user_data;
  gdata->cancellable = g_object_ref (cancellable);
  g_subprocess_communicate_async (process, NULL, cancellable, git_gutter_git_finished, gdata);
  g_object_unref (process);
}



void
git_gutter_git_run (const gchar *cwd,
                    const gchar *const *args,
                    GCancellable *cancellable,
                    GitGutterGitCallback callback,
                    gpointer user_data)
{
  git_gutter_git_run_argv (cwd, git_gutter_git_argv (args), cancellable, callback, user_data);
}



void
git_gutter_git_run_diff (const gchar *base_path,
                         const gchar *current_path,
                         GCancellable *cancellable,
                         GitGutterGitCallback callback,
                         gpointer user_data)
{
  gchar *cwd = g_path_get_dirname (base_path);

  git_gutter_git_run_argv (cwd, git_gutter_git_diff_argv (base_path, current_path),
                           cancellable, callback, user_data);
  g_free (cwd);
}
