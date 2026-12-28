# Network / telemetry audit review (T-PRIV-1, CI stage 2)

Pattern: `telemetr|analytic|sentry|crash.?report|SoupSession|libsoup|curl_|webkit|getaddrinfo`
over `gedit/` and `plugins/`.

| File | Hit | Review |
|---|---|---|
| gedit/gedit-commands-help.c | the About dialog text "… with no telemetry." | Text only, no code path. Allowlisted. |

Upstream gedit 51.1 tree: 0 hits for the same pattern.

## Wider review (URIs handed to other programs; all user-initiated)

| Call site | Trigger | Network? |
|---|---|---|
| gedit/gedit-app.c `gtk_show_uri_on_window` | Help → user manual (`help:gedit-obsidianite`) | Local yelp; no network |
| gedit/obsidianite/gedit-obs-md-preview.c `gtk_show_uri_on_window` | User clicks an http/https/mailto link in the Markdown preview | Handed to the desktop's default handler on click only |
| plugins/filebrowser/gedit-file-browser-widget.c `gtk_show_uri_on_window` | User picks "Open in file manager" | Local |
| gedit/gedit-app-win32.c | Windows-only help URL | Not built on Linux |

No update check, crash upload, analytics, or automatic network access exists in
the code. Remote GVFS locations are opened only when the user opens one
(command line, file chooser, file browser). The file browser plugin restores a
remote root at startup only if the user enabled its `enable-remote` setting
(upstream default: false). Build with `-Dremote_uris=false` to refuse every
non-local location (`gedit_obs_privacy_location_allowed()`).
