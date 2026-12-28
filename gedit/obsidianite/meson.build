# SPDX-License-Identifier: GPL-2.0-or-later
# ledit additions.

# Core (no GTK): large-document engine, URI policy, Markdown live-preview model.
# Static and PIC: linked into libgedit, the tests and the fuzz harnesses.
obs_core_sources = files(
  'obs-large-core.c',
  'obs-uri-policy.c',
  'obs-md-html.c',
  'obs-md-live.c',
)

libm_dep = c_compiler.find_library('m', required: false)

obs_core_lib = static_library(
  'obs-core',
  obs_core_sources,
  dependencies: [gio_dep, cmark_dep, libm_dep],
  pic: true,
  c_args: c_compiler.get_supported_arguments(['-Werror=implicit-function-declaration', '-Werror=format-security']),
)

obs_core_dep = declare_dependency(
  link_with: obs_core_lib,
  include_directories: include_directories('.'),
  dependencies: [gio_dep, cmark_dep, libm_dep],
)

# TeX math layout (Pango/cairo, no GTK): linked into libgedit, the tests and
# the fuzz harness.
pangocairo_dep = dependency('pangocairo')
obs_math_lib = static_library(
  'obs-math',
  files('obs-math.c'),
  include_directories: root_include_dir,
  dependencies: [gio_dep, pangocairo_dep, libm_dep],
  pic: true,
)

obs_math_dep = declare_dependency(
  link_with: obs_math_lib,
  include_directories: include_directories('.'),
  dependencies: [pangocairo_dep, libm_dep],
)

obs_resources = gnome.compile_resources(
  'obsidianite-resources',
  'obsidianite.gresource.xml',
  source_dir: theme_build_dir,
  dependencies: obs_theme_css_all,
  c_name: 'gedit_obsidianite',
)

obs_gtk_sources = files(
  'gedit-obs-large-view.c',
  'gedit-obs-launcher-icon.c',
  'gedit-obs-md-live.c',
  'gedit-obs-privacy.c',
  'gedit-obs-theme.c',
)

obs_gtk_generated = [obs_md_palette_h, obs_resources]
