Fuzzing (T-SEC-2), libFuzzer + ASan/UBSan, clang 18, build-fuzz.
1 h per harness (CI rule), all four in parallel:
  fuzz-loader.log, fuzz-uri.log            started 2026-12-12 23:22 UTC
  fuzz-piece-table.log                     restarted 23:28 after a harness bug (run1 log kept)
  fuzz-markdown.log.xz                     restarted 23:47 after the cmark-gfm autolink UB fix (run1 log kept, D-DEP-4)
driver.log: first launch of all four (exit 77 = the two findings above).
Release-candidate soak (1 h instead of 24 h, at the project owner's request): ../fuzz-soak/
Large logs are xz-compressed.
