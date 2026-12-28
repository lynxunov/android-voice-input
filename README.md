<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="data/icons/org.example.GeditObsidianite-128x128.png">
    <img src="data/icons/org.example.GeditObsidianite-light-128x128.png" width="96" height="96" alt="ledit logo">
  </picture>
</p>

<h1 align="center">ledit</h1>

<p align="center">
  <b>"Let's edit"</b> — a fast Linux text editor with an Obsidian-style live Markdown preview.<br>
  An unofficial fork of <a href="https://gedit-text-editor.org/">gedit</a> 51.1.
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#features">Features</a> ·
  <a href="#keyboard-and-mouse">Keyboard</a> ·
  <a href="#privacy">Privacy</a> ·
  <a href="#building-from-source">Build</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

![ledit showing a Markdown note with properties, a callout, a table, tasks and a code block](docs/screenshots/ledit-markdown-preview.png)

ledit keeps everything gedit does — plugins, keyboard shortcuts, syntax
highlighting for over 130 languages, search and replace, spell checking —
and adds a Markdown preview **inside the editor**, a read-only view for
huge files and the dark Obsidianite theme. It runs offline: no telemetry,
no update checks, nothing downloaded.

> ledit was called *gedit-obsidianite* before 1.4.0. It is not affiliated with
> the gedit project or the GNOME Foundation; please report problems with ledit
> here, not to gedit.

## Install

### Packages (recommended)

Download the package for your system from the
[latest release](../../releases/latest) and install it:

| System | Package | Command |
|---|---|---|
| Ubuntu 22.04+, Zorin OS 17+, Linux Mint 21+, Pop!_OS 22.04+, Debian 12+ | `ledit_<version>-1_amd64.deb` | `sudo apt install ./ledit_1.6.0-1_amd64.deb` |
| Fedora 40+, openSUSE Tumbleweed / Leap 15.6 | `ledit-<version>-1.x86_64.rpm` | `sudo dnf install ./ledit-1.6.0-1.x86_64.rpm` (Fedora)<br>`sudo zypper install ./ledit-1.6.0-1.x86_64.rpm` (openSUSE) |

`apt`, `dnf` and `zypper` install the required system libraries
automatically. Check the download first if you like:
`sha256sum -c SHA256SUMS-release.txt --ignore-missing`.

Then start **ledit** from the applications menu, or run `ledit` (or
`ledit file.md`) in a terminal. Remove it with `sudo apt remove ledit` /
`sudo dnf remove ledit`; your settings stay in your home folder.

<details>
<summary>What the packages contain</summary>

- The program is installed with prefix `/usr`. Libraries that differ
  between distributions are private copies in `/usr/lib/ledit`: the
  libgedit libraries ledit is built on, ICU 70, libxml2 and gspell.
- ledit needs GLib 2.80. On systems with an older GLib (Ubuntu 22.04 and its
  derivatives, Debian 12) `/usr/bin/ledit` uses a private GLib 2.80 from
  `/usr/lib/ledit/glib`; on newer systems the system GLib is used. Programs
  that ledit starts always use the system's libraries.
- Both packages are built from the same tree against Ubuntu 22.04
  (glibc 2.35), so they run on that release and every newer one
  (`ci/package-binary.sh`).

</details>

### From source, for your user (no root)

On distributions without a package, or to install into `~/.local`:

```sh
tar -xf ledit-1.6.0-src.tar.xz && cd ledit-1.6.0
./install.sh              # install, or upgrade an installed version
./install.sh status       # what is installed where
./install.sh uninstall    # remove exactly the installed files
```

The script checks what your system needs, offers to install missing
packages (apt, dnf, pacman or zypper; asks before using `sudo`), builds the
pinned libraries once (about 5 minutes) and installs ledit in `~/.local`.
`./install.sh help` lists the options (`--system`, `--prefix DIR`,
`--offline`, `--dry-run`, …). An upgrade keeps a backup of the installed
version and restores it if anything fails.

> **Switching to a package?** Run `./install.sh uninstall` first. A copy in
> `~/.local` would otherwise take precedence over the package in the
> applications menu.

### Upgrading from gedit-obsidianite

Install ledit as above (`./install.sh upgrade` removes the files of the old
name). At its first start ledit moves your configuration
(`~/.config/gedit-obsidianite`), document metadata and your own plugins to
its folders; settings are kept, and `gedit-obsidianite` still starts ledit.

## Features

**Markdown live preview, in the editor**
- Headings, emphasis, inline code, links, lists with hanging indents,
  quotes and callouts (`> [!tip]`), rules, code blocks with highlighting and
  a copy button, local images, and LaTeX (`$…$`, `$$…$$`) typeset with the
  bundled KaTeX fonts.
- Obsidian syntax: front matter as a *Properties* panel, `[[wikilinks]]`,
  `#tags`, `==highlights==` (also colored: `==🔴…==`), `%%comments%%`,
  inline footnotes `^[…]`, block identifiers `^id` (dimmed).
- Task boxes you can click to toggle (also Obsidian's alternative states
  such as `[-]`, `[/]`, `[>]`); tables drawn as a grid (also inside quotes)
  and **edited in place**.
- The Markdown source appears only on the line with the cursor and on
  selected lines. Inline HTML with `style="…"` and `<style>` CSS can format
  text.
- The **Source** button (or <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>M</kbd>)
  shows the plain source. The preview never changes your file, except when
  you click a task box or edit a table cell.

**Large files**
- Files from 16 MiB or 250 000 lines (Preferences → *Editor* → *Large
  Files*) open in a fast read-only viewer — instantly, whatever their size
  (gigabytes): **select and copy** (mouse, double/triple click, Shift+arrows,
  <kbd>Ctrl</kbd>+<kbd>A</kbd>, <kbd>Ctrl</kbd>+<kbd>C</kbd>, middle-click
  paste, context menu), find, go to line, sideways scrolling, *Open Editable
  Copy*, and **syntax highlighting** of program files, Markdown and every
  other language gedit knows, in the editor's color scheme.
- Lines are indexed and searched on all processor cores with vector
  instructions: about 0.13 s per gigabyte for the index and 0.1 s for a
  search through it on two cores.
- Long Markdown documents stay responsive while you type: the preview is
  computed in the background.

**New documents**
- Choose the type new documents start with (Preferences → *Editor* →
  *New Documents*), for example Markdown; opened files keep the type of
  their name and content.

**Look**
- The dark **Obsidianite** theme (default), modelled on the Obsidian theme
  of the same name, with text and code colors at high contrast (code at
  least 7:1), and two variants: **Midnight** (very dark) and **OLED Black**
  (true black, #000000). Switch with View → *Theme* (*ledit*, *ledit
  Midnight*, *ledit OLED Black*, *Follow System*, *Light*, *Dark*) or pick
  any color scheme (*Obsidianite*, *Obsidianite Midnight*, *Obsidianite OLED
  Black*, …) in Preferences.
- Own font for rendered Markdown (Rubik by default), optional inline title,
  a *High contrast* option.
- The launcher and window icon follow your desktop: the dark logo on dark
  desktops, the light logo on light ones.

**Everything from gedit 51.1**: tabs and tab groups, plugins (file
browser, spell check, word completion, sort, bookmarks, draw spaces, …),
encodings and line endings, printing, and its keyboard shortcuts.

## Keyboard and mouse

| Action | Keys |
|---|---|
| Show / hide the Markdown source | <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>M</kbd> or <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>M</kbd> |
| Open a link in the preview | <kbd>Ctrl</kbd>+click (a plain click puts the cursor into it) |
| Next / previous table cell | <kbd>Tab</kbd> / <kbd>Shift</kbd>+<kbd>Tab</kbd> (<kbd>Tab</kbd> in the last cell adds a row) |
| Move between table rows | <kbd>Enter</kbd>, arrow keys |
| Leave a table | <kbd>Esc</kbd> |
| Toggle a task | click the box |
| Large-file viewer: select | drag, double click (word), triple click (line), <kbd>Shift</kbd>+click, <kbd>Shift</kbd>+arrows / Page keys, <kbd>Ctrl</kbd>+<kbd>A</kbd> |
| Large-file viewer: copy, find, go to line | <kbd>Ctrl</kbd>+<kbd>C</kbd>, <kbd>Ctrl</kbd>+<kbd>F</kbd> (<kbd>Ctrl</kbd>+<kbd>G</kbd> next), <kbd>Ctrl</kbd>+<kbd>I</kbd>; right click for a menu |

All other shortcuts are gedit's (main menu → *Keyboard Shortcuts*).

## Privacy

- No telemetry, no update checks, no crash upload, no analytics.
- ledit only uses the network when **you** open a remote location (for
  example `sftp://…`), or <kbd>Ctrl</kbd>+click a web link in the preview
  (handed to your browser). Build with `-Dremote_uris=false` to refuse remote
  locations altogether.
- The preview never loads anything from the network: only local images are
  shown (found as Obsidian finds them: next to the note, in the vault's
  attachment folder, or by name in the vault); HTML and CSS can only format
  text (no `url()`, `@import` or scripts); only `https:`, `http:`, `mailto:`
  and relative links open. Fonts and the math renderer are bundled.
- The recently-used list is **off** by default (Preferences → View). When
  on, only local files are added. GTK's file chooser may still record files
  according to your desktop's file-history setting.
- State files (`~/.config/ledit/accels`,
  `~/.local/share/ledit/gedit-metadata.xml` with cursor positions and
  encodings) are mode 0600 in 0700 folders; drag-and-drop temporary files go
  to `$XDG_RUNTIME_DIR`; no document content is written to logs.

## Building from source

<details>
<summary>Build by hand (Meson)</summary>

Tested on Ubuntu 22.04 / Zorin OS 17 (GCC 11, GLib 2.72) and Ubuntu 24.04
(GCC 13, GLib 2.80). Everything the distribution does not provide in a
recent enough version is pinned in [deps.lock](deps.lock) and built into a
private prefix from sha256-verified tarballs: the libgedit libraries,
cmark-gfm, Meson 1.12.1, and GLib 2.80.0 when the system GLib is older than
2.78.

1. System packages (Debian, Ubuntu, Zorin OS, Linux Mint):

   ```sh
   sudo apt install build-essential ninja-build cmake pkg-config gettext itstool curl patch xz-utils \
     python3 python3-packaging libgtk-3-dev libpeas-dev libgspell-1-dev libhandy-1-dev \
     libxml2-dev libxml2-utils libicu-dev gsettings-desktop-schemas-dev libfontconfig-dev \
     libffi-dev libpcre2-dev zlib1g-dev libmount-dev desktop-file-utils appstream xvfb
   ```

   `ci/build-deps.sh` checks these and prints the `apt install` line for
   anything missing. Homebrew is not needed; if it is on your `PATH`, the
   build still uses the system toolchain.

2. Dependencies (about 5 minutes; downloads only from archive.ubuntu.com
   and files.pythonhosted.org):

   ```sh
   ci/build-deps.sh "$HOME/.local/obsidianite-deps"
   ```

3. ledit, installed in `~/.local`:

   ```sh
   . "$HOME/.local/obsidianite-deps/obsidianite-env.sh"
   CFLAGS="$OBS_CFLAGS" LDFLAGS="$OBS_LDFLAGS" meson setup build --prefix="$HOME/.local" \
     --buildtype=release -Db_lto=true -Db_pie=true -Dgtk_doc=false $OBS_MESON_ARGS
   ninja -C build
   xvfb-run -a meson test -C build --no-suite lazy     # optional
   meson install -C build
   ```

With a private GLib the program still uses the system's GIO modules, so
settings are saved through dconf and remote locations open through GVfs.

</details>

<details>
<summary>Build the .deb and .rpm packages</summary>

On Ubuntu 24.04 (needs `ubuntu-keyring`, `rpm`, `patchelf`, `lintian` is
optional):

```sh
ci/jammy-sysroot.sh ../jammy-sysroot                 # Ubuntu 22.04 headers and libraries (≈250 MB)
OBS_PKG_MAINTAINER="Your Name <you@example.com>" \
OBS_PKG_HOMEPAGE="https://github.com/<you>/ledit" \
  ci/package-binary.sh ../jammy-sysroot dist-out deps/downloads
```

The sysroot is downloaded with apt (signatures and hashes checked); nothing
is installed on the build machine. Both packages are reproducible
(`SOURCE_DATE_EPOCH` from the source tree).

</details>

<details>
<summary>Build options and settings</summary>

| Option | Default | Effect |
|---|---|---|
| `markdown` | true | Markdown live preview |
| `obsidianite_theme` | true | Default value of the runtime theme setting |
| `large_doc_engine` | true | Large-file view |
| `remote_uris` | true | Allow opening remote (GVFS) locations |
| `introspection` | true | GObject introspection data for libgedit (`false` with a private GLib) |
| `deps_datadir` | (auto) | Run-time data folder of the private libgedit libraries |
| `python_loader` | false | Must stay false (gedit 51.1 has no Python loader) |
| `fuzzing` | auto | libFuzzer harnesses (clang) |

Settings schema `org.example.GeditObsidianite.preferences.obsidianite`:
`ui-theme`, `obsidianite-variant`, `new-document-language`,
`recent-files-enabled`, `large-doc-threshold-bytes`,
`large-doc-threshold-lines`, `large-doc-max-size`,
`markdown-preview-max-bytes`, `markdown-source-mode`,
`markdown-font-custom`, `markdown-font`, `markdown-inline-title`,
`markdown-images`, `native-style-scheme-light`, `native-style-scheme-dark`.

The application id `org.example.GeditObsidianite` is kept from before the
rename so that settings, pinned launchers and file associations stay as
they are.

</details>

<details>
<summary>Tests and audits</summary>

- `ci/run.sh` runs lint, the network audit, build, tests, sanitizers,
  fuzzing, the egress and socket-trace tests, hardening checks, the SBOM and
  packaging.
- `tests/parity/run-parity.sh` compares ledit with an unmodified gedit 51.1
  build (open/save round trip, search/replace, undo, CLI, highlighting).
- `tests/corpus/gen.sh`, `tests/lazy/run-t-lazy.sh` and
  `tests/perf/run-perf.sh` check and measure the large-file view against
  the limits in `tests/thresholds.toml`; `tests/perf/gen-editor-corpus.py`
  and the `editor-bench` program measure opening, editing, typing and
  scrolling in the editor (results in `audit/perf-1.5.0/`, `audit/perf-1.6.0/`);
  `obs-large-cli bench FILE NEEDLE` times indexing and search.
- `tests/privacy/`, `tests/security/t-sec-5.sh` and `tests/ux/` drive the
  installed application under Xvfb.
- `ci/clean-room.sh` rebuilds from an extracted release tarball and runs the
  upstream test suite.
- Results are in [audit/](audit/), design decisions in
  [DECISIONS.md](DECISIONS.md).

</details>

## Contributing

Bug reports and pull requests are welcome in this repository; see
[CONTRIBUTING.md](CONTRIBUTING.md). The upstream gedit documentation in
[docs/](docs/) and [README.upstream.md](README.upstream.md) still applies to
the code inherited from gedit. Changes made here are not sent to gedit.

## License

GPL-2.0-or-later, like gedit (see [COPYING](COPYING) and [AUTHORS](AUTHORS)).
The bundled fonts in `data/fonts/` (Rubik, KaTeX) are under the SIL Open Font
License 1.1; the callout icons are drawn from Lucide's path data (ISC,
`data/licenses/LICENSE-Lucide.txt`); the application logos are the project
owner's. The binary packages also contain GLib (LGPL-2.1-or-later), the
libgedit libraries (LGPL-2.1/3.0-or-later), cmark-gfm (BSD-2-Clause),
ICU (Unicode/ICU license), libxml2 (MIT) and gspell (LGPL-2.1-or-later);
their license texts are installed in `/usr/share/doc/ledit/bundled/`.

"gedit" is the name of the upstream project; ledit is not affiliated with it
or with the GNOME Foundation.
