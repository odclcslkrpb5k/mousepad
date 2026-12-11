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

#include "mousepad/mousepad-private.h"
#include "mousepad/mousepad-application.h"
#include "mousepad/mousepad-document.h"
#include "mousepad/mousepad-window.h"

#include "git-gutter-document.h"
#include "git-gutter-plugin.h"
#include "git-gutter-renderer.h"



static void
git_gutter_plugin_finalize (GObject *object);
static void
git_gutter_plugin_enable (MousepadPlugin *mplugin);
static void
git_gutter_plugin_disable (MousepadPlugin *mplugin);



struct _GitGutterPlugin
{
  MousepadPlugin __parent__;
};



G_DEFINE_DYNAMIC_TYPE (GitGutterPlugin, git_gutter_plugin, MOUSEPAD_TYPE_PLUGIN);



void
git_gutter_plugin_register (MousepadPluginProvider *plugin)
{
  git_gutter_plugin_register_type (G_TYPE_MODULE (plugin));
  git_gutter_renderer_register (G_TYPE_MODULE (plugin));
}



static void
git_gutter_plugin_class_init (GitGutterPluginClass *klass)
{
  GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
  MousepadPluginClass *mplugin_class = MOUSEPAD_PLUGIN_CLASS (klass);

  gobject_class->finalize = git_gutter_plugin_finalize;

  mplugin_class->enable = git_gutter_plugin_enable;
  mplugin_class->disable = git_gutter_plugin_disable;
}



static void
git_gutter_plugin_class_finalize (GitGutterPluginClass *klass)
{
}



static void
git_gutter_plugin_init (GitGutterPlugin *plugin)
{
  git_gutter_plugin_enable (MOUSEPAD_PLUGIN (plugin));
}



static void
git_gutter_plugin_finalize (GObject *object)
{
  git_gutter_plugin_disable (MOUSEPAD_PLUGIN (object));

  G_OBJECT_CLASS (git_gutter_plugin_parent_class)->finalize (object);
}



static void
git_gutter_plugin_document_added (GitGutterPlugin *plugin,
                                  GtkWidget *widget)
{
  git_gutter_document_attach (MOUSEPAD_DOCUMENT (widget));
}



static void
git_gutter_plugin_window_active (GitGutterPlugin *plugin,
                                 GParamSpec *pspec,
                                 GtkWindow *window)
{
  GtkNotebook *notebook;
  gint n_docs, n;

  /* coming back to the editor is when a commit made elsewhere is most likely */
  if (!gtk_window_is_active (window))
    return;

  notebook = GTK_NOTEBOOK (mousepad_window_get_notebook (MOUSEPAD_WINDOW (window)));
  n_docs = gtk_notebook_get_n_pages (notebook);
  for (n = 0; n < n_docs; n++)
    git_gutter_document_refresh (MOUSEPAD_DOCUMENT (gtk_notebook_get_nth_page (notebook, n)));
}



static void
git_gutter_plugin_window_added (GitGutterPlugin *plugin,
                                GtkWindow *window)
{
  GtkNotebook *notebook;
  gint n_docs, n;

  if (!MOUSEPAD_IS_WINDOW (window))
    return;

  notebook = GTK_NOTEBOOK (mousepad_window_get_notebook (MOUSEPAD_WINDOW (window)));

  /* documents opened later, or dragged in from another window */
  g_signal_connect_object (notebook, "page-added", G_CALLBACK (git_gutter_plugin_document_added),
                           plugin, G_CONNECT_SWAPPED);
  g_signal_connect_object (window, "notify::is-active", G_CALLBACK (git_gutter_plugin_window_active),
                           plugin, G_CONNECT_SWAPPED);

  n_docs = gtk_notebook_get_n_pages (notebook);
  for (n = 0; n < n_docs; n++)
    git_gutter_plugin_document_added (plugin, gtk_notebook_get_nth_page (notebook, n));
}



static void
git_gutter_plugin_enable (MousepadPlugin *mplugin)
{
  GitGutterPlugin *plugin = GIT_GUTTER_PLUGIN (mplugin);
  MousepadApplication *application;
  GList *window;

  application = MOUSEPAD_APPLICATION (g_application_get_default ());

  g_signal_connect_object (application, "window-added", G_CALLBACK (git_gutter_plugin_window_added),
                           plugin, G_CONNECT_SWAPPED);

  for (window = gtk_application_get_windows (GTK_APPLICATION (application));
       window != NULL; window = window->next)
    git_gutter_plugin_window_added (plugin, window->data);
}



static void
git_gutter_plugin_disable (MousepadPlugin *mplugin)
{
  GitGutterPlugin *plugin = GIT_GUTTER_PLUGIN (mplugin);
  MousepadApplication *application;
  GtkNotebook *notebook;
  GList *window;
  gint n_docs, n;

  application = MOUSEPAD_APPLICATION (g_application_get_default ());
  mousepad_disconnect_by_func (application, git_gutter_plugin_window_added, plugin);

  for (window = gtk_application_get_windows (GTK_APPLICATION (application));
       window != NULL; window = window->next)
    {
      if (!MOUSEPAD_IS_WINDOW (window->data))
        continue;

      mousepad_disconnect_by_func (window->data, git_gutter_plugin_window_active, plugin);
      notebook = GTK_NOTEBOOK (mousepad_window_get_notebook (window->data));
      mousepad_disconnect_by_func (notebook, git_gutter_plugin_document_added, plugin);

      n_docs = gtk_notebook_get_n_pages (notebook);
      for (n = 0; n < n_docs; n++)
        git_gutter_document_detach (MOUSEPAD_DOCUMENT (gtk_notebook_get_nth_page (notebook, n)));
    }
}
