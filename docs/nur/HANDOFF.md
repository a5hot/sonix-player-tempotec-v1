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
- New in 1.8.0.4:
  - Merged `upstream/main` of 2026-12-26, with its Korean, and took PR #621
    (silent start of hi-res FLAC, issue #620) ahead of its merge.
  - From `Tartarus6/sonix-player`, by hand: #201 (a USB DAC stays the wired
    output) and #247 (the USB level is handed over whole).
  - A USB DAC that does not answer no longer stops the interface: it is
    questioned on a thread of its own (`usbaudio.c`), and a paused track is
    taken up again without holding `audio_mutex` (`audio.c`). See *The freeze*.
  - A Chord DAC (USB vendor 245f) is recognised: `dacmode.c`, `usbaudio.c`.
  - A Denon or Marantz receiver is switched on by play and on or off from the
    cast page: `dlna_cast.c`, `castplay.c`.
  - The scan page keeps its count when a look for changes follows at once.
- `.github/workflows/nur-tests.yml`: tests and the emulator scenes on every
  push to `nur` and `work/**`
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

1.8.0.4 was released on 2026-12-29; its image was checked the same way. It has not
been on a player yet. To look at on the real gear: the question
about the Mojo 2 on first connect, play and pause with the Mojo 2 switched off,
and whether play brings the Denon out of standby.

Not tried on a player yet: DLNA in both directions, Jellyfin Quick Connect, the
three new features of 1.8.0.2 and the fixes of 1.8.0.3. The features were checked in the emulator against
a pretend USB card, a stand-in renderer that answers like a Denon AVR-X2800H,
and a stand-in Jellyfin server. Open questions for the real gear: whether the
player's volume also moves the DAC's own control, and whether the receiver
goes from track to track without a pause.

To go back, put upstream's `v1.upt` on the card and update from it. That needs
a player that still starts; no button combination that forces an update is
known.

## The freeze
Reported on the real V1: one restart by itself, and a few times a frozen screen
shortly after switching on, with a switched-off Mojo 2 on USB-C. The emulator
shows the freeze with a pretend DAC whose transfers time out after a second
(`tools/nur-emu/usbdac.py`, longest time without a new picture):

| Scene | before | after |
| --- | --- | --- |
| Start with a silent DAC connected | 3.2 s | 0.7 s |
| A silent DAC is plugged in | 3.2 s | 0.5 s |
| A DAC that takes 60 ms per transfer | 15.6 s | 0.6 s |
| Play after a pause, DAC gone silent | 134.3 s | 0.8 s |

Offered upstream as PR #624, measured there on its own `main` with the same
result, and merged there; not in a release yet (1 Jan 2027).

The restart is **not** explained. If it happens again: Developer options → Log
to microSD, then read `.local/sonix_player.log`; a rising "rewrite N" there
would point at the held USB role, which is written again every few seconds when
the port controller drops it.

## Releases
1. Collect a few features first, then raise `OS_version` in
   `sonix-packer/assets/V1/usr/resource/sonix/components/system-info.json`
   (`1.8.0.4 Nur`) and give the tag the same number. Nothing checks that they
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
   That merge is done since 1.8.0.4. Tried again on 1 Jan 2027 without keeping
   it: 12 files conflict (upstream added Vietnamese, Audiobookshelf and our
   own #624).
2. Offer Armenian and the art view upstream only if the owner wants it.
3. `Tartarus6/sonix-player` PR #182 (look at the SD slot again when a card was
   swapped during standby) is open there and tried on a HiBy R1 only. Take it
   once it is merged.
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

Two scenes run on every push and keep their pictures as artifacts:
`usbdac.py` (a pretend USB DAC, silent, slow or a Mojo 2) and `receiver.py` (a
pretend Denon in standby; needs a dummy `wlan0`, see its first lines).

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
