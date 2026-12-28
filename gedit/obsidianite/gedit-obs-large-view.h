/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Read-only viewer for documents over the large-document threshold
 * (D1 fallback, see DECISIONS.md): viewport rendering over a sparse line
 * index built on worker threads, parallel search, go to line, selection and
 * copy, and an "Open Editable Copy" action.
 */

#ifndef GEDIT_OBS_LARGE_VIEW_H
#define GEDIT_OBS_LARGE_VIEW_H

#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>

G_BEGIN_DECLS

#define GEDIT_TYPE_OBS_LARGE_VIEW (gedit_obs_large_view_get_type ())
G_DECLARE_FINAL_TYPE (GeditObsLargeView, gedit_obs_large_view, GEDIT, OBS_LARGE_VIEW, GtkBox)

GtkWidget   *gedit_obs_large_view_new                (const gchar       *path,
                                                      GError           **error);
const gchar *gedit_obs_large_view_get_path           (GeditObsLargeView *view);
void         gedit_obs_large_view_set_font           (GeditObsLargeView *view,
                                                      const PangoFontDescription *font);
/* Syntax highlighting of the rows on screen with @lang and @scheme (both
 * needed; NULL: plain text). */
void         gedit_obs_large_view_set_highlight      (GeditObsLargeView    *view,
                                                      GtkSourceLanguage    *lang,
                                                      GtkSourceStyleScheme *scheme);
/* For tests: highlights the rows on screen now; attributes of @row. */
void         gedit_obs_large_view_highlight_now      (GeditObsLargeView *view);
guint        gedit_obs_large_view_get_row_n_attrs    (GeditObsLargeView *view,
                                                      guint64            row);
gboolean     gedit_obs_large_view_get_row_fg         (GeditObsLargeView *view,
                                                      guint64            row,
                                                      guint              index,
                                                      GdkRGBA           *rgba);
/* 1.6.0: selection (byte offsets in the file) and the clipboard */
void         gedit_obs_large_view_select_all         (GeditObsLargeView *view);
gboolean     gedit_obs_large_view_select_range       (GeditObsLargeView *view,
                                                      guint64            start,
                                                      guint64            end);
gboolean     gedit_obs_large_view_get_selection      (GeditObsLargeView *view,
                                                      guint64           *start,
                                                      guint64           *end);
void         gedit_obs_large_view_copy               (GeditObsLargeView *view);
void         gedit_obs_large_view_focus_find         (GeditObsLargeView *view);
void         gedit_obs_large_view_find_next          (GeditObsLargeView *view,
                                                      gboolean           backward);
void         gedit_obs_large_view_focus_goto_line    (GeditObsLargeView *view);
gboolean     gedit_obs_large_view_goto_line          (GeditObsLargeView *view,
                                                      guint64            line);
void         gedit_obs_large_view_scroll_rows        (GeditObsLargeView *view,
                                                      gdouble            rows);
gboolean     gedit_obs_large_view_is_byte_mode       (GeditObsLargeView *view);
gboolean     gedit_obs_large_view_is_index_complete  (GeditObsLargeView *view);
guint64      gedit_obs_large_view_get_n_rows         (GeditObsLargeView *view);
guint64      gedit_obs_large_view_get_first_row      (GeditObsLargeView *view);
/* Text shown on @row (for tests). */
gchar       *gedit_obs_large_view_get_row_text       (GeditObsLargeView *view,
                                                      guint64            row);
/* Instrumentation: duration of the last draw and of the first complete paint
 * (from construction), in microseconds; -1 if not yet available.
 */
gint64       gedit_obs_large_view_get_last_draw_us   (GeditObsLargeView *view);
gint64       gedit_obs_large_view_get_first_paint_us (GeditObsLargeView *view);
/* Blocks until the index worker has finished (tests and benchmarks). */
void         gedit_obs_large_view_wait_index         (GeditObsLargeView *view);

G_END_DECLS

#endif /* GEDIT_OBS_LARGE_VIEW_H */
