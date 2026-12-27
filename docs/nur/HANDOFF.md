# Nur: where the work stands

Branch `nur` = upstream 1.8.0 plus our additions. It is the default branch and
all work goes there. `main` stays a plain mirror of upstream (the player also
fetches `v1.zip.part1/2` from it): never commit to it.

## In the branch
- Lock previous/next while the screen is off (upstream issue #617,
  PR #618, merged there on 2026-12-26 but not in a release yet)
- Jellyfin Quick Connect fix (#584) and DLNA description fix (#583)
- Album art view on the playback screen, with a setting under Display options
- Armenian font and full Armenian interface; Russian gaps filled
- Texts a language lacks are shown in English instead of as raw keys
- New in 1.8.0.2, each with a setting that is off by default:
  - Line out for one USB DAC: `system/audio/dacmode.c`, Developer options
  - Whole albums over DLNA: `system/remote/castplay.c`, the cast page
  - Jellyfin lists kept on the card: `system/streaming/jellyfinkeep.c`,
    Jellyfin server settings
- New in 1.8.0.3, fixes taken from `upstream/main` with `cherry-pick -x` ahead
  of its next release:
  - The V1 as a DLNA receiver starts (`sysserver.c` no longer sends the closing
    zero byte). This touches every command to `sys_server`, Wi-Fi and the card
    included; its binary clears the buffer before each read, so they still end
    where they should.
  - The V1 is left out of its own cast list, fitted by hand to our #583 fix.
  - The volume in an M4A/MP4 track header is used. Ours on top: zero counts as
    not set, or such a file would play silently.
  - A custom Liquid Glass background is there from the first frame.
- `.github/workflows/nur-release.yml`: daily check for an upstream release,
  merge, version (`1.9.0` -> `1.9.0.1`), release, firmware build, issue

## On a real V1
1.8.0.1 was installed from the card over Sonix 1.8.0 on 2026-12-26. It starts,
and these work: the previous/next lock, the album art view, the Armenian
interface.

1.8.0.2 was released on 2026-12-26. The published image was taken apart and
checked (checksums, version, new texts and code). The same day the player
updated itself from 1.8.0.1 over Wi-Fi; it starts, and the playback screen
came back with the last song.

1.8.0.3 was released on 2026-12-28; its image was checked the same way. It has not
been installed on the player yet.

Not tried on a player yet: DLNA in both directions, Jellyfin Quick Connect, the
three new features of 1.8.0.2 and the fixes of 1.8.0.3. The features were checked in the emulator against
a pretend USB card, a stand-in renderer that answers like a Denon AVR-X2800H,
and a stand-in Jellyfin server. Open questions for the real gear: whether the
player's volume also moves the DAC's own control, and whether the receiver
goes from track to track without a pause.

To go back, put upstream's `v1.upt` on the card and update from it. That needs
a player that still starts; no button combination that forces an update is
known.

## Releases
1. Collect a few features first, then raise `OS_version` in
   `sonix-packer/assets/V1/usr/resource/sonix/components/system-info.json`
   (`1.8.0.3 Nur`) and give the tag the same number. Nothing checks that they
   agree; if the file is behind, the player offers the same update for ever.
2. The player finds updates through `ota-repo` in the same file, which names
   the fork. It takes the highest version that has a `v1.upt`, so a release
   without its image is skipped. Checked in the emulator against the real
   1.8.0.1: offered to an older version, downloaded, SHA-256 matched.
3. The first install is from the card, because plain Sonix asks upstream.

## Next
1. The next upstream release will most likely need a merge by hand. On
   2026-12-26 `upstream/main` conflicted with `nur` in 11 files: `FEATURES.md`,
   `Russian.ini`, `dlna_cast.c` and eight tests. `nur-release.yml` then opens
   an issue and builds nothing. It has not merged a real release yet.
   Upstream also gained Korean, so the texts of ours need a Korean version;
   PR #618 has the two for the lock. The fixes in 1.8.0.3 are there already.
2. Offer Armenian and the art view upstream only if the owner wants it.
3. Upstream bug, not fixed: after a full scan the page can say "0 tracks
   found" although all were indexed. `scan_launch()` in `library.c` zeroes
   `scan_found` for the "looking for changes" pass before the page has read it.
4. Ideas: an Armenian keyboard layout (search cannot type Armenian yet); Tag
   Manager pages have English texts written straight into the source; a build
   check that the tag and `OS_version` agree.

## The fork on GitHub
Issues are on and the web emulator workflow is off. A write deploy key's
private half is only in the Actions secret `FORK_PUSH_KEY`. GitHub stops
scheduled workflows after about 60 days without activity; turn "Nur release"
back on under Actions.

In a clone with an `upstream` remote, run
`gh repo set-default a5hot/sonix-player-tempotec-v1`, and still name the
repository with `-R` for anything that writes: `gh secret` ignored the default.

## Building
Firmware images are built by GitHub Actions only. The emulator and the tests
need Linux; on Windows use WSL2 (Ubuntu) and clone inside the Linux home
folder, not under `/mnt/c`:

    sudo apt install build-essential git pkg-config curl python3 python3-pil
    cd sonix-player && make -j8 web-emu
    cd tests && make BUILD=/tmp/sonix-tests -j8 /tmp/sonix-tests/test_stats

Install whatever else `make` names as missing. Use one `BUILD` folder for all
tests, since each folder compiles LVGL again. GCC 15 needs
`CC='gcc -std=gnu17 -Wno-error=format-truncation -Wno-error=unused-result' CXX=g++`.

## Screenshots
`tools/nur-emu/drv.py` drives the emulator (tap, drag, key, shot) and
`tools/nur-emu/walk.py` runs a list of steps in several languages at once:

    python3 tools/nur-emu/walk.py ~/card shots \
      'en|English|tap:178,265 wait:1 shot:settings' \
      'hy|Armenian|tap:178,265 wait:1 shot:settings'

Places to tap: Music `62,73`, Settings `178,265`, back `22,48`; in Settings,
Power `100,290`; on the playback screen, the artwork `120,95`. The first scan
of a new card: `tap:62,73 tap:120,257 wait:1 tap:174,241 wait:4 tap:120,282`,
then All tracks `62,100`.

## Tests
Pass with 12 languages: stats, sdhealth, batteryprofile, stockkeys, playbutton,
tidal, radio, soundcloud, jellyfin, qobuz, subsonic, system-devmode, otauto,
musicsettings-rows, main_menu, screensaver, chargescreen, lyricsearch.
For the 1.8.0.2 features: dacmode, eq, usbhost, usbdac-eq, devoptions,
volumereadout, volume-overlay, castplay, dlnacast, jellyfinkeep, jellyfin-ui.
For 1.8.0.3: sysserver, dlnacast, dlnacastdesc, tags, liquidglass-ui.
Fail the same way on untouched 1.8.0: `peq-ui` (check_entry), `tools-ui`
(Tape Deck pads). `quickpanel-layout` does not compile
upstream, and `wifi` does not link (`ota_auto_link_online` has no stand-in). `bootpic`
(folder order) also fails in WSL, and `codecs` needs the opusfile and wavpack
headers. Every other target in `tests/Makefile` passed on 2026-12-26.

## Armenian
Labels beside a switch have two lines of about 16 letters, tiles about 11
letters. Two labels with the same Armenian text but different keys can come
back wrong after a live language change, so keep them distinct.
