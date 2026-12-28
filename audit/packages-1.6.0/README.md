# ledit 1.6.0 — package checks (2026-12-28)

- `ci/package-binary.sh` against the Ubuntu 22.04 sysroot; built twice
  (second time reusing the built dependencies): `.deb` and `.rpm`
  byte-identical (reproducible).
  - deb c94b7580a6f8d6ae12caebe9f451db5c3104c9beaf91ccb76a13623e8adb58d5
  - rpm 6ef52bdc943b5529a6aceb296dad0911bae7fefdedd45234b49e034923e07cbc
- lintian: only `initial-upload-closes-no-bugs` (as before).
- `.deb` installed with `dpkg -i` on Ubuntu 24.04 (host): Markdown note
  rendered; 40 MB C file in the fast viewer with highlighting, the status
  bar naming "C"; run against Ubuntu 22.04's libraries through its own
  loader (GLib 2.80 from `/usr/lib/ledit/glib`): renders, libraries from the
  22.04 tree.
- `.rpm` installed into a scratch root (`rpm --root … --nodeps
  --noscripts`): same file list as the `.deb` (documentation folders aside),
  the three style schemes present.
- Not done: running the `.rpm` on Fedora or openSUSE — their mirrors and
  container registries are not reachable from the build machine (HTTP 403
  from the network policy).
- Source tarball built twice: byte-identical; clean-room build of the
  tarball (warnings as errors) + tests 11 + 4 OK.
