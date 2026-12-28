gedit-obsidianite 1.1.0 — startup (T-PERF-5), same Xvfb, GSettings memory backend
Probe: tests/perf/startup-probe.c (exec → window mapped and idle twice), ordinary C file.

Interleaved runs (base, fork, base, fork …; 25 each, 3 warm-ups):
  gedit 51.1          median 326.8 ms (sd 30.5)
  gedit-obsidianite   median 330.5 ms (sd 31.0)    → +1.1 %
Instructions (callgrind, one start each): 1.976 G vs 1.947 G → +1.5 %.

hyperfine (t-perf-5-hyperfine.txt) runs all of one command, then all of the
other; on this machine the timings drifted between the blocks (gedit 51.1:
340 ms in one block, 300 ms in the next), so its +14 % / +25 % are not used.

Opening the 57-line plan document (Markdown, preview on in the fork, plain
highlighting in gedit 51.1): +7 % ± 10 % (markdown-open-hyperfine.txt); this is
the cost of rendering the preview.

Changes made for this measurement (D-PERF-5): the preview's fonts are
registered and its tags styled only when a Markdown document is first shown,
and the scheme keys default to "obsidianite" while the theme does.
