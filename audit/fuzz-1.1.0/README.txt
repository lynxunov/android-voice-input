gedit-obsidianite 1.1.0 — libFuzzer runs (clang, ASan + UBSan, LeakSanitizer on)
Runs were kept short at the owner's request (tests only as long as needed).

harness         time    executions  result
fuzz-markdown   300 s   562 746     no finding
fuzz-markdown   60 s    107 728     no finding (rerun after the last model change)
fuzz-markdown   60 s    129 050     no finding (rerun after the T-SEC-5 limits, D-MD-17)
Final reruns after the static-analysis fixes (60 s each): fuzz-markdown 106 573,
fuzz-math 59 897, fuzz-html 398 695 executions, no finding
(fuzz-markdown4.txt, fuzz-math5.txt, fuzz-html3.txt).
fuzz-math       run 1   41 362      LeakSanitizer: pango/fontconfig caches from pango's
                                    font thread (not in obs-math) → tests/fuzz/lsan-math.supp;
                                    also: the font check listed all families per formula
                                    → cached on the font map
fuzz-math       run 2   81 713      trap: \kern{nan…} gave a NaN width (strtod accepts
                                    "nan"/"inf"; CLAMP lets NaN through) → fixed
fuzz-math       run 3   20 774      trap: "\!" alone gave a negative formula width
                                    → extents clamped (width >= 0, finite)
fuzz-math       run 4   567 080     no finding (after the fixes)
fuzz-html       180 s   1 960 808   no finding
fuzz-html       90 s    600 900     no finding (rebuilt with the NaN fix in CSS rgb())
Regression inputs: tests/fuzz/corpus/fuzz-math/regress-*.tex, test-math /math/non-finite.
Per-run excerpts (start, end, stats): fuzz-*.txt (fuzz-math.txt = run 1,
fuzz-math2.txt = run 4; runs 2-3 were logged to the same file as run 4). Run 4: 300 s.
