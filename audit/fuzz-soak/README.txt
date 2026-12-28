Release-candidate fuzz soak (T-SEC-2): 1 h per harness, all four in parallel,
2026-12-13 01:17:17-02:17:18 UTC, build-fuzz (clang 18, libFuzzer, ASan+UBSan,
leak detection on), corpora seeded from the 1 h CI runs (../fuzz/).
Shortened from 24 h at the project owner's request (DECISIONS.md D-TEST-8).
Result: 0 crashes, 0 timeouts (-timeout=5), 0 OOM (-rss_limit_mb=2048),
no artifacts written.
fuzz-loader: Done 1874622 runs in 3601 second(s)
fuzz-markdown: Done 7518561 runs in 3601 second(s)
fuzz-piece-table: Done 806219 runs in 3601 second(s)
fuzz-uri: Done 108537670 runs in 3601 second(s)
