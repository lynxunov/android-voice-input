gedit-obsidianite 1.2.0 — libFuzzer runs (clang, ASan + UBSan, LeakSanitizer on)
Runs were kept short at the owner's request (tests only as long as needed).

harness         time    executions  result
fuzz-markdown   180 s   384650     no finding (seeds: lazy continuation lines, D-MD-20; fuzz-markdown-lazy.txt)
fuzz-markdown   60 s    107862     no finding (final rerun after the last change)
fuzz-math       60 s    58311      no finding (final rerun)
fuzz-html       60 s    376716     no finding (final rerun)
Corpus: the 1.1.0 corpus plus two seeds for inlines on lazy lines.
