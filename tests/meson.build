# SPDX-License-Identifier: GPL-2.0-or-later
# ledit tests. The upstream test suite (validate-*) stays in data/
# and plugins/ unchanged.

test_env = environment()
test_env.set('G_DEBUG', 'fatal-criticals')
test_env.set('GSETTINGS_BACKEND', 'memory')
test_env.set('GEDIT_OBSIDIANITE_STYLES_DIR', theme_build_dir)

subdir('obsidianite')
subdir('fuzz')
