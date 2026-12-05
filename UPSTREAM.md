# tuna-os/valent

Tuna OS's fork of [Valent](https://github.com/andyholmes/valent) (Andy
Holmes, GPL-3.0-or-later). Valent is Tuna's phone integration in place of
GSConnect: tuna-desktop draws a Quick Settings tile over Valent's public
D-Bus API (tuna-os/tuna-desktop `docs/extension-ports.md`). Ohio ships it.

## Rule

Build and prove each change 100% in Tuna first, then upstream it. Changes
are kept as small, rebased commits on `tuna/main`, above upstream `main`,
so each one can go upstream as its own merge request. `main` tracks
upstream unchanged.

## What Tuna carries, and why

Each item comes from the parity table in tuna-desktop
`docs/valent-parity.md` (GSConnect v74 against Valent v1.0.0.alpha.49 and
main).

| Change | Why Tuna needs it | Upstream | State |
|---|---|---|---|
| Clipboard adapter over the XDG portals (RemoteDesktop + Clipboard), with the portal's consent (`feat(xdp)`) | Valent's GNOME adapter uses Mutter's private `org.gnome.Mutter.RemoteDesktop` clipboard. Tuna's compositor lets only the trusted portal backend open RemoteDesktop sessions, so clipboard sync does nothing under Tuna (and wlroots) | andyholmes/valent#624 (open) | done, tested (`test-xdp-clipboard`); to prove on Tuna |
| Files "Send to device" (a Nautilus extension calling the device's `share.uris`, `feat(nautilus)`) | GSConnect had `nautilus-gsconnect.py`; Valent has none | feature request to file once proven | done, tested (`test-valent-nautilus`); to prove on Tuna |
| An `app.preferences` action (`feat(gnome)`) | Desktop shells can only open the main window (`app.window`), not preferences | small upstream request | done, tested (`test-gnome-application`) |
| Import a GSConnect identity and its paired devices | GSConnect users must re-pair today | to discuss upstream | maybe |

## Build and release

Tuna's build carries its own app id, `org.tunaos.valent` (meson option
`application_id`), as tuna-os/blueshell does: `ca.andyholmes.Valent` is
Andy Holmes' own nightly Flatpak (valent.andyholmes.ca; Valent is not on
Flathub), and a fork published under the same id would be a rival build
of his app. Valent's D-Bus API
(the `ca.andyholmes.Valent.Device` interface, the device actions) is
unchanged; only the bus name and object path follow the app id
(`org.tunaos.valent`, `/org/tunaos/valent`). tuna-desktop's tile and the
Files extension look for Tuna's build first and upstream's second.

`.github/workflows/tuna-release.yml` builds `tuna/main` as a Flatpak on
every push and pull request. A `tuna-v<version>` tag attaches the exported
`/app` tree (`valent-x86_64.tar.gz`, `valent-aarch64.tar.gz`) to that tag's
GitHub release. FlatPark (flatpark/flatpark, `registry/org.tunaos.valent`, #1852)
installs that tarball as extra-data and follows new releases; Ohio
preinstalls `org.tunaos.valent` from FlatPark. Nothing is published to any
other remote or registry.

Moving from upstream's nightly Flatpak keeps nothing automatically, because Flatpak
keys app data on the id: copy `~/.var/app/ca.andyholmes.Valent/config/valent`
and `~/.var/app/ca.andyholmes.Valent/data/valent` to the same places under
`~/.var/app/org.tunaos.valent/` before the first start, or pair again.

Tests follow Valent's own suite (`meson test`), and each carried change
adds to it.
