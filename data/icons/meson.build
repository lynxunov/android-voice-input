# Application icons supplied by the project owner (ledit_dark
# and _light), see data/icons/src/. 1.3.0 (D-ICON-3): each logo has its own
# icon name, -dark (for light desktops and windows) and -light; the
# launcher's name org.example.GeditObsidianite is a symbolic link per size,
# installed pointing at the light logo (1.3.4) and moved by install.sh and
# the application to the logo that suits the desktop's color scheme.
# 1.3.4 (D-ICON-7): the logos redrawn by the project owner as vector
# drawings, each made for its own mode: the dark logo on dark desktops, the
# light logo on light ones.
# 1.3.2 (D-ICON-5): every size of the hicolor theme as PNG and no scalable
# icon: a theme picks the scalable icon for each size without its own PNG
# (a taskbar's 18 px icon), where the PNGs are tuned for small sizes
# (D-ICON-6). All PNGs are made by
# tools/icons/icon-sizes.py. The window's own icons are a few of these
# sizes, loaded by the application (not every size, D-PERF-4).
obs_icon_sizes = ['16', '22', '24', '32', '36', '48', '64', '72', '96', '128', '192', '256', '512']
foreach size : obs_icon_sizes
  # the dark logo (for dark desktops) and the light logo (for light ones)
  install_data(
    'org.example.GeditObsidianite-@0@x@0@.png'.format(size),
    rename: ['org.example.GeditObsidianite-dark.png'],
    install_dir: get_option('datadir') / 'icons/hicolor/@0@x@0@/apps'.format(size)
  )
  install_data(
    'org.example.GeditObsidianite-light-@0@x@0@.png'.format(size),
    rename: ['org.example.GeditObsidianite-light.png'],
    install_dir: get_option('datadir') / 'icons/hicolor/@0@x@0@/apps'.format(size)
  )
  # the launcher's name: moved to the logo that suits the desktop (D-ICON-3)
  install_symlink('org.example.GeditObsidianite.png',
    pointing_to: 'org.example.GeditObsidianite-light.png',
    install_dir: get_option('datadir') / 'icons/hicolor/@0@x@0@/apps'.format(size))
endforeach

install_data(
  'org.example.GeditObsidianite-symbolic.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/symbolic/apps'
)
