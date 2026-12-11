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

#ifndef __GIT_GUTTER_RENDERER_H__
#define __GIT_GUTTER_RENDERER_H__

#include <gtksourceview/gtksource.h>

G_BEGIN_DECLS

#define GIT_GUTTER_TYPE_RENDERER (git_gutter_renderer_get_type ())
G_DECLARE_FINAL_TYPE (GitGutterRenderer, git_gutter_renderer, GIT_GUTTER, RENDERER, GtkSourceGutterRenderer)

/* the position in the left gutter: after line numbers (-30) and marks (-20) */
#define GIT_GUTTER_RENDERER_POSITION (-10)

void
git_gutter_renderer_register (GTypeModule *module);

GtkSourceGutterRenderer *
git_gutter_renderer_new (void);

/* inserts @renderer in the left gutter of @view and gives it its width */
void
git_gutter_renderer_insert (GitGutterRenderer *renderer,
                            GtkSourceView *view);

/* @states is borrowed (one GitGutterLineState byte per line), and may be NULL */
void
git_gutter_renderer_set_states (GitGutterRenderer *renderer,
                                const guint8 *states,
                                guint n_lines);

G_END_DECLS

#endif /* !__GIT_GUTTER_RENDERER_H__ */
