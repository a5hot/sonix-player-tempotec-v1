# Nur: where the work stands

Branch `nur` = upstream 1.8.0 plus our additions. `main` stays a plain mirror
of upstream (the player also fetches `v1.zip.part1/2` from it).

## In the branch
- Lock previous/next while the screen is off (upstream issue #617, PR #618)
- Jellyfin Quick Connect fix (#584) and DLNA description fix (#583)
- Album art view on the playback screen, with a setting under Display options
- Armenian font and full Armenian interface; Russian gaps filled
- Texts a language lacks are shown in English instead of as raw keys
- `.github/workflows/nur-release.yml`: daily check for an upstream release,
  merge, version (`1.9.0` -> `1.9.0.1`), release, firmware build, issue

## Not done yet
1. Confirm the name. "Nur" is a working name: `system-info.json`, the
   workflow, `test_base_build.py` and this folder carry it.
2. On the fork: enable Issues, make `nur` the default branch (schedules and
   `workflow_run` only work there), disable the web emulator workflow (its
   timer would fail here every six hours).
3. Optional `FORK_PUSH_KEY`: a deploy key with write access, stored as an
   Actions secret. Without it a release that changes `.github/workflows` is
   reported in an issue instead of built. Upstream has already changed them
   since 1.8.0, so the next release will hit this. Needs the owner's OK.
4. First release: `gh release create 1.8.0.1 --target nur`. Creating the tag
   from a computer starts the firmware build and the image is attached to the
   release. `nur-release.yml` itself has never run yet.
5. First install is from the card (`v1.upt` in its root). Later ones are
   offered by the player, because `ota-repo` now points at the fork.
6. Nothing has been tried on a real V1. After it has: update PR #618, and only
   if the owner wants it, offer Armenian and the art view upstream.
7. Ideas: an Armenian keyboard layout (search cannot type Armenian yet); Tag
   Manager pages have English texts written straight into the source.

## Building
Firmware images are built by GitHub Actions only. The emulator and the tests
need Linux; on Windows use WSL2 (Ubuntu) and clone inside the Linux home
folder, not under `/mnt/c`:

    sudo apt install build-essential git pkg-config curl python3 python3-pil
    cd sonix-player && make -j8 web-emu
    cd tests && make BUILD=/tmp/sonix-tests -j8 /tmp/sonix-tests/test_stats

Install whatever else `make` names as missing. Use one `BUILD` folder for all
tests, since each folder compiles LVGL again. GCC 15 needs
`CC='gcc -std=gnu17 -Wno-error=format-truncation' CXX=g++`.

`tools/nur-emu/drv.py` drives the emulator (tap, drag, key, shot).

## Tests
Pass with 12 languages: stats, sdhealth, batteryprofile, stockkeys, playbutton,
tidal, radio, soundcloud, jellyfin, qobuz, subsonic, system-devmode, otauto,
musicsettings-rows, main_menu, screensaver, chargescreen, lyricsearch, wifi.
Fail the same way on untouched 1.8.0: `peq-ui` (check_entry), `tools-ui`
(Tape Deck pads). `quickpanel-layout` does not compile upstream.

## Armenian
Labels beside a switch have two lines of about 16 letters, tiles about 11
letters. Two labels with the same Armenian text but different keys can come
back wrong after a live language change, so keep them distinct.
