# Contributing to ledit

Thanks for helping! ledit is a fork of gedit 51.1; problems with ledit belong
here, not in the gedit bug tracker.

## Reporting a bug

Please include:

- the ledit version (`ledit --version`) and how you installed it (.deb, .rpm,
  `install.sh`, or a manual build);
- your distribution and desktop (for example Ubuntu 24.04, GNOME);
- what you did, what you expected and what happened; for display problems a
  screenshot, for Markdown problems a small sample file.

## Changing the code

- Build and test as described in [README.md](README.md#building-from-source);
  `ci/run.sh` runs the full set of checks.
- Code added by the fork lives mostly in `gedit/obsidianite/`,
  `tests/obsidianite/` and `theme/`; keep the upstream code's style (see
  [docs/gedit-development-getting-started.md](docs/gedit-development-getting-started.md)).
- Record design decisions in [DECISIONS.md](DECISIONS.md) and user-visible
  changes in [CHANGELOG.md](CHANGELOG.md).
- By contributing you agree that your work is licensed under
  GPL-2.0-or-later, like the rest of the project.

The upstream gedit contribution guide is kept as
[docs/CONTRIBUTING.upstream.md](docs/CONTRIBUTING.upstream.md).
