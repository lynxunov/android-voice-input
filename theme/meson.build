# SPDX-License-Identifier: GPL-2.0-or-later
# Build-time generation of the Obsidianite theme from theme/obsidianite.tokens.
# The contrast of every variant is checked by the theme-contrast test.
python3 = find_program('python3')

theme_tokens = files('obsidianite.tokens')
theme_gen = files('gen.py')

# 1.6.0: three variants (Obsidianite, Midnight, OLED Black), each a style
# scheme and a stylesheet, normal and high contrast
obs_style_schemes = []
obs_theme_css_all = []
foreach v : [['obsidianite', 'obsidianite'], ['midnight', 'obsidianite-midnight'], ['oled', 'obsidianite-oled']]
  obs_style_schemes += custom_target(
    'style-scheme-' + v[0],
    input: theme_tokens,
    output: v[1] + '.xml',
    command: [python3, '-I', theme_gen, '--tokens', '@INPUT@', '--variant', v[0], '--scheme', '@OUTPUT@'],
    install: true,
    install_dir: get_option('datadir') / 'ledit' / 'styles',
  )
  obs_theme_css_all += custom_target(
    'css-' + v[0],
    input: theme_tokens,
    output: v[1] + '.css',
    command: [python3, '-I', theme_gen, '--tokens', '@INPUT@', '--variant', v[0], '--css', '@OUTPUT@'],
  )
  obs_theme_css_all += custom_target(
    'css-hc-' + v[0],
    input: theme_tokens,
    output: v[1] + '-hc.css',
    command: [python3, '-I', theme_gen, '--tokens', '@INPUT@', '--variant', v[0], '--css-hc', '@OUTPUT@'],
  )
endforeach
obs_style_scheme = obs_style_schemes[0]

obs_md_palette_h = custom_target(
  'obsidianite-md-palette',
  input: theme_tokens,
  output: 'gedit-obs-md-palette.h',
  command: [python3, '-I', theme_gen, '--tokens', '@INPUT@', '--header', '@OUTPUT@'],
)

theme_build_dir = meson.current_build_dir()

test('theme-contrast', python3,
  args: ['-I', theme_gen, '--tokens', theme_tokens, '--contrast'],
  suite: ['obsidianite'])
