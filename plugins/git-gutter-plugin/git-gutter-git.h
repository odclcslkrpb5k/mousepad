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

#ifndef __GIT_GUTTER_GIT_H__
#define __GIT_GUTTER_GIT_H__

#include <gio/gio.h>

G_BEGIN_DECLS

/* The one place the diff command line is built: the plugin and the unit test
 * both use it, so the test exercises exactly what the editor runs. */
gchar **
git_gutter_git_diff_argv (const gchar *base_path,
                          const gchar *current_path);

/* Runs "git <args...>" in @cwd. @callback gets the exit status (-1 if git could
 * not be run) and stdout (may be NULL). It is never called once @cancellable
 * (required) is cancelled, so @user_data may be freed right after cancelling. */
typedef void (*GitGutterGitCallback) (gint status,
                                      GBytes *out,
                                      gpointer user_data);

void
git_gutter_git_run (const gchar *cwd,
                    const gchar *const *args,
                    GCancellable *cancellable,
                    GitGutterGitCallback callback,
                    gpointer user_data);

/* Runs the git_gutter_git_diff_argv() command; exit status 1 means "differ". */
void
git_gutter_git_run_diff (const gchar *base_path,
                         const gchar *current_path,
                         GCancellable *cancellable,
                         GitGutterGitCallback callback,
                         gpointer user_data);

G_END_DECLS

#endif /* !__GIT_GUTTER_GIT_H__ */
