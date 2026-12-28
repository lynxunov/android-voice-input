# SPDX-License-Identifier: GPL-2.0-or-later
# libFuzzer harnesses. Built with clang when the fuzzer runtime is available:
#   CC=clang meson setup build-fuzz -Dc_args="-fsanitize=fuzzer-no-link,address,undefined"
fuzz_opt = get_option('fuzzing')
# has_link_argument() would link a main() that clashes with libFuzzer's.
fuzz_ok = c_compiler.get_id() == 'clang' and c_compiler.links('''
  #include <stddef.h>
  #include <stdint.h>
  int LLVMFuzzerTestOneInput (const uint8_t *d, size_t s);
  int LLVMFuzzerTestOneInput (const uint8_t *d, size_t s) { (void) d; (void) s; return 0; }
''', args: ['-fsanitize=fuzzer'], name: 'libFuzzer')

if fuzz_opt.enabled() and not fuzz_ok
  error('fuzzing: clang with libFuzzer is required')
endif

if fuzz_ok and not fuzz_opt.disabled()
  foreach h : ['fuzz-loader', 'fuzz-piece-table', 'fuzz-markdown', 'fuzz-uri', 'fuzz-html']
    executable(h, h + '.c',
      dependencies: obs_core_dep,
      link_args: ['-fsanitize=fuzzer'],
      install: false)
  endforeach
  executable('fuzz-math', 'fuzz-math.c',
    dependencies: [obs_math_dep, libm_dep],
    link_args: ['-fsanitize=fuzzer'],
    install: false)
endif
