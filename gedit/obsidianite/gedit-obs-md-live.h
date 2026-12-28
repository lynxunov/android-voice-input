/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Markdown live preview inside the editor view (no second pane), in the
 * manner of Obsidian's live preview: text styles, collapsed markup, and
 * drawn objects (tables, formulas, the frontmatter's properties, images,
 * callouts, code blocks) on every line except the lines of the cursor and of
 * the selection, which show the raw Markdown. Source mode
 * (org.example.GeditObsidianite.preferences.obsidianite markdown-source-mode)
 * turns it off. The buffer text is never modified by the preview itself
 * (a click on a task checkbox toggles it as an ordinary, undoable edit).
 */

#ifndef GEDIT_OBS_MD_LIVE_H
#define GEDIT_OBS_MD_LIVE_H

#include <gtksourceview/gtksource.h>

G_BEGIN_DECLS

/* the refresh after an edit waits this long at most; documents that refresh
 * quickly wait less (down to GEDIT_OBS_MD_DEBOUNCE_MIN_MS) */
#define GEDIT_OBS_MD_DEBOUNCE_MS     150
#define GEDIT_OBS_MD_DEBOUNCE_MIN_MS 30
/* a document with a longer line is shown as source (see text_is_safe) */
#define GEDIT_OBS_MD_MAX_LINE_BYTES  (256 * 1024)

#define GEDIT_TYPE_OBS_MD_LIVE (gedit_obs_md_live_get_type ())
G_DECLARE_FINAL_TYPE (GeditObsMdLive, gedit_obs_md_live, GEDIT, OBS_MD_LIVE, GObject)

GeditObsMdLive *gedit_obs_md_live_new                   (GtkSourceView  *view);

/* Live preview is shown when the document is Markdown, source mode is off,
 * the document is not larger than markdown-preview-max-bytes and the live
 * preview is not suspended (printing). */
gboolean        gedit_obs_md_live_is_shown              (GeditObsMdLive *live);
void            gedit_obs_md_live_suspend               (GeditObsMdLive *live);
void            gedit_obs_md_live_resume                (GeditObsMdLive *live);

/* Called by the view's draw_layer() (GeditView); draws backgrounds below the
 * text and objects above it, in buffer coordinates. */
void            gedit_obs_md_live_draw_layer            (GeditObsMdLive   *live,
                                                         GtkTextViewLayer  layer,
                                                         cairo_t          *cr);
/* The live preview of a view (set by gedit_obs_md_live_new()), or NULL. */
GeditObsMdLive *gedit_obs_md_live_get_for_view          (GtkTextView    *view);

/* For tests and instrumentation (the drawn counts: the most in one drawing
 * since the last refresh) */
void            gedit_obs_md_live_refresh_now           (GeditObsMdLive *live);
gint64          gedit_obs_md_live_get_last_latency_us   (GeditObsMdLive *live);
guint           gedit_obs_md_live_get_n_collapsed       (GeditObsMdLive *live);
guint           gedit_obs_md_live_get_n_marks_drawn     (GeditObsMdLive *live);
guint           gedit_obs_md_live_get_n_objects_drawn   (GeditObsMdLive *live);
gboolean        gedit_obs_md_live_open_link_at          (GeditObsMdLive *live,
                                                         const GtkTextIter *iter);
/* Toggles the task checkbox of @line (the same edit as a click on it). */
gboolean        gedit_obs_md_live_toggle_task           (GeditObsMdLive *live,
                                                         gint            line);
/* For tests: the rectangle (buffer coordinates) of the copy button of the
 * @n-th code block drawn; FALSE when there is none. */
gboolean        gedit_obs_md_live_get_copy_button       (GeditObsMdLive *live,
                                                         guint           n,
                                                         GdkRectangle   *rect);

void gedit_obs_md_live_tune_memory (void);

G_END_DECLS

#endif /* GEDIT_OBS_MD_LIVE_H */
