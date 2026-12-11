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

#include "git-gutter-renderer.h"
#include "git-gutter-diff.h"



#define BAR_WIDTH 4
#define TRIANGLE_SIZE 5



enum
{
  PEEK,
  LAST_SIGNAL
};

static guint renderer_signals[LAST_SIGNAL];



struct _GitGutterRenderer
{
  GtkSourceGutterRenderer __parent__;

  const guint8 *states;
  guint n_lines;

  /* colors for the current style scheme */
  GdkRGBA added, modified, deleted;
};



G_DEFINE_DYNAMIC_TYPE (GitGutterRenderer, git_gutter_renderer, GTK_SOURCE_TYPE_GUTTER_RENDERER);



void
git_gutter_renderer_register (GTypeModule *module)
{
  git_gutter_renderer_register_type (module);
}



/* Tango palette: the darker shades read well on light backgrounds, the
 * lighter ones on dark backgrounds */
static void
git_gutter_renderer_update_colors (GitGutterRenderer *renderer)
{
  GtkTextView *view;
  GtkSourceStyleScheme *scheme;
  GtkSourceStyle *style;
  GdkRGBA background;
  gchar *spec = NULL;
  gboolean background_set = FALSE, dark = FALSE;

  view = gtk_source_gutter_renderer_get_view (GTK_SOURCE_GUTTER_RENDERER (renderer));
  if (view != NULL)
    {
      scheme = gtk_source_buffer_get_style_scheme (GTK_SOURCE_BUFFER (gtk_text_view_get_buffer (view)));
      if (scheme != NULL && (style = gtk_source_style_scheme_get_style (scheme, "text")) != NULL)
        g_object_get (style, "background-set", &background_set, "background", &spec, NULL);
    }

  if (background_set && spec != NULL && gdk_rgba_parse (&background, spec))
    dark = (0.299 * background.red + 0.587 * background.green + 0.114 * background.blue) < 0.5;
  else if (view != NULL)
    {
      /* no scheme background: ask the theme */
      GtkStyleContext *context = gtk_widget_get_style_context (GTK_WIDGET (view));
      GdkRGBA fg;

      gtk_style_context_get_color (context, gtk_style_context_get_state (context), &fg);
      dark = (0.299 * fg.red + 0.587 * fg.green + 0.114 * fg.blue) > 0.5;
    }

  g_free (spec);

  gdk_rgba_parse (&renderer->added, dark ? "#73d216" : "#4e9a06");
  gdk_rgba_parse (&renderer->modified, dark ? "#729fcf" : "#3465a4");
  gdk_rgba_parse (&renderer->deleted, dark ? "#ef2929" : "#cc0000");
}



static void
git_gutter_renderer_begin (GtkSourceGutterRenderer *gutter_renderer,
                           cairo_t *cr,
                           GdkRectangle *background_area,
                           GdkRectangle *cell_area,
                           GtkTextIter *start,
                           GtkTextIter *end)
{
  git_gutter_renderer_update_colors (GIT_GUTTER_RENDERER (gutter_renderer));
}



static void
git_gutter_renderer_draw_triangle (cairo_t *cr,
                                   const GdkRGBA *color,
                                   gdouble x,
                                   gdouble y)
{
  /* a small wedge pointing into the text, centered on the line boundary @y */
  gdk_cairo_set_source_rgba (cr, color);
  cairo_move_to (cr, x, y - TRIANGLE_SIZE);
  cairo_line_to (cr, x + TRIANGLE_SIZE, y);
  cairo_line_to (cr, x, y + TRIANGLE_SIZE);
  cairo_close_path (cr);
  cairo_fill (cr);
}



static void
git_gutter_renderer_draw (GtkSourceGutterRenderer *gutter_renderer,
                          cairo_t *cr,
                          GdkRectangle *background_area,
                          GdkRectangle *cell_area,
                          GtkTextIter *start,
                          GtkTextIter *end,
                          GtkSourceGutterRendererState state)
{
  GitGutterRenderer *renderer = GIT_GUTTER_RENDERER (gutter_renderer);
  guint line;
  guint8 flags;

  GTK_SOURCE_GUTTER_RENDERER_CLASS (git_gutter_renderer_parent_class)
    ->draw (gutter_renderer, cr, background_area, cell_area, start, end, state);

  line = gtk_text_iter_get_line (start);
  if (renderer->states == NULL || line >= renderer->n_lines)
    return;

  flags = renderer->states[line];
  if (flags == GIT_GUTTER_LINE_NONE)
    return;

  cairo_save (cr);

  if (flags & (GIT_GUTTER_LINE_ADDED | GIT_GUTTER_LINE_MODIFIED))
    {
      gdk_cairo_set_source_rgba (cr, (flags & GIT_GUTTER_LINE_ADDED) ? &renderer->added
                                                                       : &renderer->modified);
      cairo_rectangle (cr, background_area->x, background_area->y,
                       BAR_WIDTH, background_area->height);
      cairo_fill (cr);
    }

  /* draw within this cell only: the half that would fall in the neighbour cell
   * is clipped, which still reads as a wedge on the boundary */
  gdk_cairo_rectangle (cr, background_area);
  cairo_clip (cr);

  if (flags & GIT_GUTTER_LINE_DELETED_ABOVE)
    git_gutter_renderer_draw_triangle (cr, &renderer->deleted, background_area->x,
                                       background_area->y);

  if (flags & GIT_GUTTER_LINE_DELETED_BELOW)
    git_gutter_renderer_draw_triangle (cr, &renderer->deleted, background_area->x,
                                       background_area->y + background_area->height);

  cairo_restore (cr);
}



static gboolean
git_gutter_renderer_query_activatable (GtkSourceGutterRenderer *gutter_renderer,
                                       GtkTextIter *iter,
                                       GdkRectangle *area,
                                       GdkEvent *event)
{
  GitGutterRenderer *renderer = GIT_GUTTER_RENDERER (gutter_renderer);
  guint line = gtk_text_iter_get_line (iter);

  /* there is something to peek at only where lines were changed or removed */
  return renderer->states != NULL && line < renderer->n_lines
         && (renderer->states[line] & (GIT_GUTTER_LINE_MODIFIED | GIT_GUTTER_LINE_DELETED_ABOVE
                                       | GIT_GUTTER_LINE_DELETED_BELOW));
}



static void
git_gutter_renderer_activate (GtkSourceGutterRenderer *gutter_renderer,
                              GtkTextIter *iter,
                              GdkRectangle *area,
                              GdkEvent *event)
{
  g_signal_emit (gutter_renderer, renderer_signals[PEEK], 0,
                 gtk_text_iter_get_line (iter), area);
}



static void
git_gutter_renderer_class_init (GitGutterRendererClass *klass)
{
  GtkSourceGutterRendererClass *renderer_class = GTK_SOURCE_GUTTER_RENDERER_CLASS (klass);

  renderer_class->begin = git_gutter_renderer_begin;
  renderer_class->draw = git_gutter_renderer_draw;
  renderer_class->query_activatable = git_gutter_renderer_query_activatable;
  renderer_class->activate = git_gutter_renderer_activate;

  /* "peek" (line, area in gutter window coordinates) */
  renderer_signals[PEEK] = g_signal_new ("peek", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                                         0, NULL, NULL, NULL, G_TYPE_NONE, 2,
                                         G_TYPE_UINT, GDK_TYPE_RECTANGLE);
}



static void
git_gutter_renderer_class_finalize (GitGutterRendererClass *klass)
{
}



static void
git_gutter_renderer_init (GitGutterRenderer *renderer)
{
  gtk_source_gutter_renderer_set_padding (GTK_SOURCE_GUTTER_RENDERER (renderer), 0, 0);
}



GtkSourceGutterRenderer *
git_gutter_renderer_new (void)
{
  return g_object_new (GIT_GUTTER_TYPE_RENDERER, NULL);
}



void
git_gutter_renderer_set_states (GitGutterRenderer *renderer,
                                const guint8 *states,
                                guint n_lines)
{
  g_return_if_fail (GIT_GUTTER_IS_RENDERER (renderer));

  renderer->states = states;
  renderer->n_lines = (states != NULL) ? n_lines : 0;

  gtk_source_gutter_renderer_queue_draw (GTK_SOURCE_GUTTER_RENDERER (renderer));
}



void
git_gutter_renderer_insert (GitGutterRenderer *renderer,
                            GtkSourceView *view)
{
  GtkSourceGutter *gutter;

  g_return_if_fail (GIT_GUTTER_IS_RENDERER (renderer));

  gutter = gtk_source_view_get_gutter (view, GTK_TEXT_WINDOW_LEFT);
  gtk_source_gutter_insert (gutter, GTK_SOURCE_GUTTER_RENDERER (renderer), GIT_GUTTER_RENDERER_POSITION);

  /* the gutter resizes its window on "notify::size" of an inserted renderer, not
   * on insertion: a size set before (e.g. in init) leaves the gutter 0 px wide */
  gtk_source_gutter_renderer_set_size (GTK_SOURCE_GUTTER_RENDERER (renderer), BAR_WIDTH + 2);
}
