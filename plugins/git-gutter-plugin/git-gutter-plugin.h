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

#ifndef __GIT_GUTTER_PLUGIN_H__
#define __GIT_GUTTER_PLUGIN_H__

#include "mousepad/mousepad-plugin.h"

G_BEGIN_DECLS

#define GIT_GUTTER_TYPE_PLUGIN (git_gutter_plugin_get_type ())
G_DECLARE_FINAL_TYPE (GitGutterPlugin, git_gutter_plugin, GIT_GUTTER, PLUGIN, MousepadPlugin)

void
git_gutter_plugin_register (MousepadPluginProvider *plugin);

G_END_DECLS

#endif /* !__GIT_GUTTER_PLUGIN_H__ */
