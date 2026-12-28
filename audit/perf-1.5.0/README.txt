Performance measurements for 1.5.0 (D-PERF-7, D-LAZY-6), 2026-12-26, this
build machine (2 CPU cores, Xvfb, warm caches). Corpus:
tests/perf/gen-editor-corpus.py (deterministic).

editor-bench-1.4.0.jsonl  1.4.0 code (before the changes; no typing phase,
                          no render_ms then)
editor-bench-1.5.0.jsonl  1.5.0
  load_ms     set_text + language
  render_ms   window shown -> first preview refresh done (Markdown)
  first_ms    window shown -> everything idle (includes GTK's background
              layout of all lines and GtkSourceView's highlighting)
  edit_*      synchronous preview refresh after a one-line edit (total work)
  type_*      longest/95th percentile main-loop pause while typing 25 keys
              120 ms apart (the window's responsiveness); type_latency =
              last key -> refreshed preview
  scroll_*    synchronous redraw per page step; rss_mb = peak RSS

Profiles (callgrind) that led to the changes:
  - 1 MB Markdown open: two full refreshes (gedit_obs_md_live_new and the
    view's realize) = 2 x 7.7 G instructions; iter_at() 8 % in
    gtk_text_buffer_get_iter_at_line_offset -> forward_to_line_end.
  - edit refresh, 1 MB: 70 % model (cmark-gfm 45 %), 12 % get_text,
    8 % change detection -> model moved to a worker thread.

Large-file view (test-gui-large-view --perf, 40 MB files, classic scheme,
20 jumps): highlighting one screen with 160 rows of context: C mean 12.8 ms
(max 45), Markdown mean 40.5 ms (max 234, first use of the language);
first paint 17 ms, frame p95 1.5 ms (unchanged).

Peak RSS of the 1.5.0 Markdown runs includes the typing phase (a copy of
the text and a second model exist while the worker computes).
