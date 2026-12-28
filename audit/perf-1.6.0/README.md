# ledit 1.6.0 — measurements

Machine: the 2-core / 7 GB build container (Xvfb), files in the page cache
(a first, cold run is slower: disk). Corpus: `tests/perf/gen-editor-corpus.py`
(`big-40m.c`, `big-40m.md`) and a generated 1.08 GB text file of 15.8 M lines.

## Large-document core (`obs-large-cli bench FILE NEEDLE`, absent needle)

`core-bench.txt`; 1.08 GB, warm, OBS_LARGE_THREADS = 1 / 2:

| | 1.5.0 | 1.6.0, 1 thread | 1.6.0, 2 threads |
|---|---|---|---|
| line index | 0.316 s | 0.234 s | 0.13–0.19 s |
| search, match case | 0.235 s | 0.186 s | 0.095 s |
| search, ignore case | 1.109 s | 0.191 s | 0.099 s |
| search backwards | 0.238 s | 0.193 s | 0.10–0.13 s |

pread() of the file alone takes ≈ 0.13 s/GB here: indexing and search are
now bound by copying the file from the page cache.

## Large-file view (`test-gui-large-view --perf FILE`)

`large-view.txt`: first paint ≈ 19–30 ms warm (40 MB and 1 GB; up to
≈ 70 ms right after a build, program pages cold), frame p95 ≈ 1–2 ms, keys
p99 ≤ 2 ms; index of 1 GB in the view 0.18–0.49 s across runs (it shares
the two cores with the benchmark's own drawing; 1.5.0: 0.34 s). Highlighting: a jump 4 ms (C) / 9 ms (Markdown) on average; the
first Markdown screen of a process ≈ 140 ms (GtkSourceView loads the
Markdown language definition once); page down ≈ 0.5–1 ms.

## Markdown typing memory (`editor-bench`)

`editor-bench-md-8m.jsonl`: peak RSS of the 8 MB note including the typing
phase 888 MB (1.5.0) → 731 MB (two malloc arenas, worker arena trimmed,
D-PERF-8); typing stalls unchanged (p95 4.5 ms, max ≈ 60 ms).

## Busy time after opening a 12 MB C file in the editor (not changed)

`gtk_text_view` lays out every line in the background (7.1 s for 556 000
lines) and GtkSourceView's context engine analyses the whole buffer
(+4.6 s, also with highlighting off). Both run in idle steps (typing
stays fluid) and are upstream GTK / GtkSourceView behaviour; since 1.6.0
such files (≥ 250 000 lines or ≥ 16 MiB) open in the fast viewer by
default (Preferences → Editor → Large Files).
