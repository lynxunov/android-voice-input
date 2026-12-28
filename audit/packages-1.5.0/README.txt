Binary packages of ledit 1.5.0 (D-PKG-7), checks run on 2026-12-26:
- built by ci/package-binary.sh against the Ubuntu 22.04 sysroot listed in
  ubuntu-22.04-sysroot-packages.txt (name, version, sha256 of each .deb)
- highest glibc symbol version used by any ELF file: GLIBC_2.34
- lintian.txt: only initial-upload-closes-no-bugs (Debian archive uploads)
- .deb installed on Ubuntu 24.04 (apt resolved all Depends), started under
  Xvfb with a Markdown file: rendered, nothing on stderr
- the installed program run on the Ubuntu 22.04 libraries (22.04 loader,
  GTK 3.24.33, libhandy 1.6.1, libpeas 1.32, private GLib 2.80 as chosen by
  the launcher): same rendering
- launcher: GLib 2.72 -> private GLib, 2.80 -> system, unknown -> system
- .rpm installed into a scratch root: the same files as the .deb (plus
  changelog.Debian.gz only in the .deb); rpm -V clean
- not run on a Fedora or openSUSE system
- built twice (full, then with the libraries reused): byte-identical .deb and .rpm (SHA256SUMS-packages.txt)
- no build-machine folders in any packaged file (ci/elf-scrub-rpath.py clears meson's run-path leftovers; checked by grep)
- 1.5.0: the installed program opened a 40 MB C file in the large view with highlighting in the Obsidianite scheme (a crash there — GtkSourceStyle used as a GObject — was found this way before release and fixed; test-gui-large-view now covers a scheme with text colors)
