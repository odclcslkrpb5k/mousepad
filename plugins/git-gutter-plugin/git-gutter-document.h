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

#ifndef __GIT_GUTTER_DOCUMENT_H__
#define __GIT_GUTTER_DOCUMENT_H__

#include "mousepad/mousepad-document.h"

G_BEGIN_DECLS

/* Adds the git gutter to @document (no-op if it already has one). The gutter
 * removes itself when the document is destroyed. */
void
git_gutter_document_attach (MousepadDocument *document);

/* Removes the git gutter from @document, if any. */
void
git_gutter_document_detach (MousepadDocument *document);

/* Re-checks HEAD (cheap when it did not move). */
void
git_gutter_document_refresh (MousepadDocument *document);

G_END_DECLS

#endif /* !__GIT_GUTTER_DOCUMENT_H__ */
