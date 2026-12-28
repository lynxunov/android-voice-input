/* SPDX-License-Identifier: GPL-2.0-or-later
 * T-PERF probe (LD_PRELOAD): exits the application as soon as the document
 * is on screen, after writing the peak RSS (VmHWM) to $OBS_PROBE_OUT.
 * "On screen" = a mapped text view whose buffer is not empty (file loaded),
 * a mapped drawing area (the large-file view) or a mapped info bar (load
 * refused or failed), followed by two low-priority idle rounds so that the
 * frame has been drawn. Used identically for gedit 51.1 and the fork, so wall
 * time (hyperfine) and peak RSS are comparable.
 */
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int idle_rounds = 0;

static long
vm_hwm_kib (void)
{
	char *s = NULL;
	long v = -1;

	if (g_file_get_contents ("/proc/self/status", &s, NULL, NULL))
	{
		const char *p = strstr (s, "VmHWM:");
		if (p != NULL)
			v = strtol (p + 6, NULL, 10);
	}
	g_free (s);
	return v;
}

static gboolean
idle_cb (gpointer data)
{
	if (++idle_rounds >= 2)
	{
		const char *out = g_getenv ("OBS_PROBE_OUT");

		if (out != NULL)
		{
			FILE *f = fopen (out, "a");
			if (f != NULL)
			{
				fprintf (f, "%ld\n", vm_hwm_kib ());
				fclose (f);
			}
		}
		_exit (0);
	}
	return G_SOURCE_CONTINUE;
}

static gboolean
shown (GtkWidget *w)
{
	gboolean found = FALSE;

	if (!gtk_widget_get_mapped (w))
		return FALSE;
	if ((GTK_IS_TEXT_VIEW (w) &&
	     gtk_text_buffer_get_char_count (gtk_text_view_get_buffer (GTK_TEXT_VIEW (w))) > 0) ||
	    GTK_IS_DRAWING_AREA (w) || GTK_IS_INFO_BAR (w))
	{
		if (g_getenv ("OBS_PROBE_DEBUG") != NULL)
			g_printerr ("probe: shown via %s\n", G_OBJECT_TYPE_NAME (w));
		return TRUE;
	}
	if (GTK_IS_CONTAINER (w))
	{
		GList *children = gtk_container_get_children (GTK_CONTAINER (w));
		GList *l;

		for (l = children; l != NULL && !found; l = l->next)
			found = shown (l->data);
		g_list_free (children);
	}
	return found;
}

static gboolean
check_cb (gpointer data)
{
	GList *l;
	GList *wins = gtk_window_list_toplevels ();
	gboolean mapped = FALSE;

	for (l = wins; l != NULL; l = l->next)
	{
		if (GTK_IS_APPLICATION_WINDOW (l->data) && shown (l->data))
			mapped = TRUE;
	}
	g_list_free (wins);

	if (mapped)
	{
		g_idle_add_full (G_PRIORITY_LOW, idle_cb, NULL, NULL);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

__attribute__ ((constructor)) static void
probe_init (void)
{
	g_timeout_add (2, check_cb, NULL);
}
