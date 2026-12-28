libgedit_public_headers = [
  'gedit-app-activatable.h',
  'gedit-app.h',
  'gedit-commands.h',
  'gedit-debug.h',
  'gedit-document.h',
  'gedit-encodings-combo-box.h',
  'gedit-menu-extension.h',
  'gedit-message-bus.h',
  'gedit-message.h',
  'gedit-tab.h',
  'gedit-utils.h',
  'gedit-view-activatable.h',
  'gedit-view.h',
  'gedit-window-activatable.h',
  'gedit-window.h',
]

libgedit_public_c_files = [
  'gedit-app-activatable.c',
  'gedit-app.c',
  'gedit-commands-file.c',
  'gedit-debug.c',
  'gedit-document.c',
  'gedit-encodings-combo-box.c',
  'gedit-menu-extension.c',
  'gedit-message-bus.c',
  'gedit-message.c',
  'gedit-tab.c',
  'gedit-utils.c',
  'gedit-view-activatable.c',
  'gedit-view.c',
  'gedit-window-activatable.c',
  'gedit-window.c',
]

libgedit_private_headers = [
  'gd-tagged-entry.h',
  'gedit-app-osx.h',
  'gedit-app-win32.h',
  'gedit-bottom-panel.h',
  'gedit-close-confirmation-dialog.h',
  'gedit-dirs.h',
  'gedit-document-private.h',
  'gedit-documents-panel.h',
  'gedit-encoding-items.h',
  'gedit-encodings-dialog.h',
  'gedit-factory.h',
  'gedit-file-chooser-dialog-gtk.h',
  'gedit-file-chooser-dialog.h',
  'gedit-file-chooser.h',
  'gedit-file-chooser-open-dialog.h',
  'gedit-file-chooser-open.h',
  'gedit-file-chooser-open-native.h',
  'gedit-header-bar.h',
  'gedit-history-entry.h',
  'gedit-io-error-info-bar.h',
  'gedit-multi-notebook.h',
  'gedit-notebook.h',
  'gedit-notebook-popup-menu.h',
  'gedit-plugins-engine.h',
  'gedit-preferences-dialog.h',
  'gedit-print-job.h',
  'gedit-print-preview.h',
  'gedit-recent.h',
  'gedit-recent-osx.h',
  'gedit-replace-dialog.h',
  'gedit-settings.h',
  'gedit-side-panel.h',
  'gedit-tab-label.h',
  'gedit-tab-loader.h',
  'gedit-tab-utils.h',
  'gedit-view-frame.h',
  'gedit-window-private.h',
  'gedit-window-status.h',
  'gedit-window-titles.h',
]

libgedit_private_c_files = [
  'gd-tagged-entry.c',
  'gedit-bottom-panel.c',
  'gedit-close-confirmation-dialog.c',
  'gedit-commands-documents.c',
  'gedit-commands-edit.c',
  'gedit-commands-file-print.c',
  'gedit-commands-help.c',
  'gedit-commands-search.c',
  'gedit-commands-view.c',
  'gedit-dirs.c',
  'gedit-documents-panel.c',
  'gedit-encoding-items.c',
  'gedit-encodings-dialog.c',
  'gedit-factory.c',
  'gedit-file-chooser.c',
  'gedit-file-chooser-dialog.c',
  'gedit-file-chooser-dialog-gtk.c',
  'gedit-file-chooser-open.c',
  'gedit-file-chooser-open-dialog.c',
  'gedit-file-chooser-open-native.c',
  'gedit-header-bar.c',
  'gedit-history-entry.c',
  'gedit-io-error-info-bar.c',
  'gedit-multi-notebook.c',
  'gedit-notebook.c',
  'gedit-notebook-popup-menu.c',
  'gedit-plugins-engine.c',
  'gedit-preferences-dialog.c',
  'gedit-print-job.c',
  'gedit-print-preview.c',
  'gedit-recent.c',
  'gedit-replace-dialog.c',
  'gedit-settings.c',
  'gedit-side-panel.c',
  'gedit-tab-label.c',
  'gedit-tab-loader.c',
  'gedit-tab-utils.c',
  'gedit-view-frame.c',
  'gedit-window-status.c',
  'gedit-window-titles.c',
]

gedit_sources = [
  'gedit.c',
]

libgedit_link_args = []
libgedit_deps = gedit_deps

if host_machine.system() == 'darwin'
  libgedit_private_c_files += [
    'gedit-app-osx.m',
    'gedit-recent-osx.c',
  ]
  libgedit_link_args += [
    '-Wl,-framework', '-Wl,Foundation',
    '-Wl,-framework', '-Wl,AppKit',
  ]
  libgedit_deps += [
    dependency('gtk-mac-integration-gtk3'),
  ]
elif host_machine.system() == 'windows'
  libgedit_private_c_files += [
    'gedit-app-win32.c',
  ]
endif

headers_install_dir = get_option('includedir') / 'ledit-@0@/gedit/'.format(api_version)
install_headers(
  libgedit_public_headers,
  install_dir: headers_install_dir,
)

libgedit_public_enum_types = gnome.mkenums_simple(
  'gedit-enum-types',
  sources: libgedit_public_headers,
  install_header: true,
  install_dir: headers_install_dir,
)

libgedit_private_enum_types = gnome.mkenums_simple(
  'gedit-enum-types-private',
  sources: ['gedit-notebook.h'],
)

libgedit_private_headers += 'gedit-enum-types-private.h'

subdir('resources')
subdir('obsidianite')

if host_machine.system() == 'windows'
  libgedit_shared_lib_install_dir = get_option('libdir')
else
  libgedit_shared_lib_install_dir = get_option('libdir') / 'ledit'
endif

libgedit_shared_lib = shared_library(
  'gedit-@0@'.format(api_version),
  [libgedit_public_c_files,
   libgedit_private_c_files,
   libgedit_public_enum_types,
   libgedit_private_enum_types,
   libgedit_gresources,
   obs_gtk_sources,
   obs_gtk_generated],
  include_directories: [root_include_dir, include_directories('.', 'obsidianite')],
  dependencies: libgedit_deps + [obs_core_dep, obs_math_dep, dependency('fontconfig'), dependency('pangoft2')],
  # Keep the statically linked cmark-gfm symbols private.
  link_args: libgedit_link_args + c_compiler.get_supported_link_arguments(
    ['-Wl,--exclude-libs,libcmark-gfm.a:libcmark-gfm-extensions.a:libobs-core.a:libobs-math.a']),
  install: true,
  install_dir: libgedit_shared_lib_install_dir,
)

# GObject Introspection
if get_option('introspection')
gnome.generate_gir(
  libgedit_shared_lib,
  sources: [
    libgedit_public_headers,
    libgedit_public_c_files,
    libgedit_public_enum_types,
  ],
  nsversion: '3.0',
  namespace: 'Gedit',
  symbol_prefix: 'gedit',
  identifier_prefix: 'Gedit',
  export_packages: 'gedit-@0@'.format(api_version),
  includes: ['Gtk-3.0', 'GtkSource-300', 'Tepl-6'],
  link_with: libgedit_shared_lib,
  install: true,
  install_dir_gir: get_option('datadir') / 'ledit/gir-1.0',
  install_dir_typelib: get_option('libdir') / 'ledit/girepository-1.0',
)
endif

libgedit_dep = declare_dependency(
  include_directories: [root_include_dir, include_directories('.', 'obsidianite')],
  link_with: libgedit_shared_lib,
  sources: [libgedit_public_enum_types[1], libgedit_private_enum_types[1], obs_md_palette_h],
  dependencies: libgedit_deps,
)

pkg_config.generate(
  libgedit_shared_lib,
  filebase: 'ledit',
  name: 'ledit',
  description: 'Text editor',
  subdirs: 'ledit-@0@'.format(api_version),
  libraries: gedit_deps,
  install_dir: get_option('libdir') / 'pkgconfig'
)

# FIXME: https://github.com/mesonbuild/meson/issues/1687
gedit_enums_xml = custom_target(
  'org.example.GeditObsidianite.enums.xml',
  input : ['gedit-notebook.h'],
  output: 'org.example.GeditObsidianite.enums.xml',
  capture: true,
  command: [
    'glib-mkenums',
    '--comments', '<!-- @comment@ -->',
    '--fhead', '<schemalist>',
    '--vhead', '  <@type@ id="org.example.GeditObsidianite.@EnumName@">',
    '--vprod', '    <value nick="@valuenick@" value="@valuenum@"/>',
    '--vtail', '  </@type@>',
    '--ftail', '</schemalist>',
    '@INPUT@'
  ],
  install: true,
  install_dir: get_option('datadir') / 'glib-2.0/schemas'
)

executable(
  'ledit',
  sources: gedit_sources,
  dependencies: [libgedit_dep],
  install: true,
  install_rpath: get_option('prefix') / get_option('libdir') / 'ledit',
  win_subsystem: 'windows',
)

# 1.4.0 (D-NAME-1): the former command name, for scripts and habits. A
# small script, not a symbolic link: "meson install" refuses to put a link
# over the former program file.
legacy_cmd_conf = configuration_data()
legacy_cmd_conf.set('bindir', get_option('prefix') / get_option('bindir'))
# (written under another name: a build folder of an older version lists
# "gedit-obsidianite" as a former output, which ninja would delete)
legacy_cmd = configure_file(
  input: 'gedit-obsidianite.in',
  output: 'gedit-obsidianite-command',
  configuration: legacy_cmd_conf)
install_data(legacy_cmd,
  rename: 'gedit-obsidianite',
  install_dir: get_option('bindir'),
  install_mode: 'rwxr-xr-x')
