#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# One-shot rename of an unmodified gedit 51.1 tree into gedit-obsidianite.
# Applied once when the fork was created (see DECISIONS.md D-NAME-*). Kept for
# provenance and to re-apply on a future upstream rebase. Not idempotent:
# run only on a pristine upstream tree.
set -euo pipefail
cd "$(dirname "$0")/../.."

OLD_ID=org.gnome.gedit
NEW_ID=org.example.GeditObsidianite
OLD_PATH=org/gnome/gedit
NEW_PATH=org/example/GeditObsidianite

# 1. Text substitutions of the application id and resource / schema paths.
#    Translations (po/*.po) and the user manual pages are left untouched.
#    Paths are substituted first and dots are escaped, so that the id pattern
#    cannot match a path ("org.gnome.gedit" as a regex also matches "org/gnome/gedit").
mapfile -t files < <(grep -rIlF -e "$OLD_ID" -e "$OLD_PATH" \
	gedit data plugins po/POTFILES.in meson.build docs 2>/dev/null || true)
for f in "${files[@]}"; do
	sed -i -e "s|${OLD_PATH}|${NEW_PATH}|g" -e "s|${OLD_ID//./\\.}|${NEW_ID}|g" "$f"
done

# 2. Rename files carrying the id in their name.
while IFS= read -r -d '' f; do
	mv "$f" "${f//$OLD_ID/$NEW_ID}"
done < <(find data plugins -name "*$OLD_ID*" -print0)

# 3. Gettext domain of GSettings schemas follows GETTEXT_PACKAGE.
sed -i 's|gettext-domain="gedit"|gettext-domain="gedit-obsidianite"|' \
	data/*.gschema.xml.in plugins/*/*.gschema.xml

# 4. Install locations: lib/gedit -> lib/gedit-obsidianite, share/gedit -> share/gedit-obsidianite.
sed -i -e "s|'gedit/plugins'|'gedit-obsidianite/plugins'|g" \
       -e "s|'gedit/plugins/modelines'|'gedit-obsidianite/plugins/modelines'|g" \
	plugins/*/meson.build
sed -i -e "s|get_option('libdir') / 'gedit'|get_option('libdir') / 'gedit-obsidianite'|g" \
       -e "s|'gedit/gir-1.0'|'gedit-obsidianite/gir-1.0'|" \
       -e "s|'gedit/girepository-1.0'|'gedit-obsidianite/girepository-1.0'|" \
       -e "s|'gedit-@0@/gedit/'|'gedit-obsidianite-@0@/gedit/'|" \
       -e "s|filebase: 'gedit',|filebase: 'gedit-obsidianite',|" \
       -e "s|name: 'gedit',|name: 'gedit-obsidianite',|" \
       -e "s|subdirs: 'gedit-@0@'|subdirs: 'gedit-obsidianite-@0@'|" \
       -e "s|^  'gedit',$|  'gedit-obsidianite',|" \
	gedit/meson.build
sed -i -e 's|"gedit",|"gedit-obsidianite",|g' gedit/gedit-dirs.c

# 5. Man page.
git mv data/gedit.1 data/gedit-obsidianite.1 2>/dev/null || mv data/gedit.1 data/gedit-obsidianite.1
sed -i "s|install_man('gedit.1')|install_man('gedit-obsidianite.1')|" data/meson.build

echo "rename applied"
