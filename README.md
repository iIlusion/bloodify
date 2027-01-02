# Bloodify

**English** · [Português](README.pt-BR.md)

A Spotify player with **Windows first**, and for Mac and Linux too. It plays your Spotify library and the songs on your computer, and turns into a full-window visualizer. The local Windows build takes about 5.1 MiB including fonts and licenses.

[Spotify features still missing](docs/spotify-vs-bloodify.pt-BR.md) · [First playback and performance in 0.3.5](docs/primeira-faixa-windows.pt-BR.md) · [Windows benchmarks for 0.3.4](docs/desempenho-windows.pt-BR.md) (in Portuguese)

## Why this fork

[awesamarth/bloodify](https://github.com/awesamarth/bloodify) is the original: a Mac app that is [small and minimal on purpose](https://github.com/awesamarth/bloodify/pull/11), and leaves out many things that Spotify has. If that is what you want, take that one.

This fork goes the other way:

- **Windows comes first.** New things are made and tried there. Mac and Linux are built from the same source and get them too.
- **It puts in what the original leaves out**, to come closer to Spotify's own app. So far: a Jam, Spotify's own home page, music that goes on after a list, songs recommended under your playlists, smart shuffle, and Spotify's links that open the app.

Fixes that help the original as well are offered to it.

![Home](docs/home.jpg)

> **Unofficial.** Bloodify is not made by, for or with Spotify. It talks to Spotify the way its own apps do, not through a public interface for players. That may break Spotify's terms, it can stop working any day, and what Spotify does with an account that uses it is up to them. Use it at your own risk.

## Download

The [latest release](https://github.com/iIlusion/bloodify/releases/latest) lists the available builds and checksums. Playing Spotify tracks requires Spotify Premium. You can play local files without an account.

| | File | Needs |
| --- | --- | --- |
| **Windows** | `…-windows-x86_64-setup.exe`, or the `.zip` | Windows 11, a processor with AVX2 |
| **Mac** | `…-arm64.dmg`, or the `.zip` | Apple silicon (M1 or later), macOS 15 |
| **Linux** | `…-linux-x86_64.tar.xz` | x86-64, a distribution as new as Ubuntu 24.04, Wayland or X11, Vulkan, PipeWire |

None of them is signed with a paid certificate, so Windows and macOS warn at the first start:

- **Windows:** click **More info**, then **Run anyway**. The installer needs no administrator, and has a tick to open Spotify's links with Bloodify.
- **Mac:** open it once and click **Done**. Then go to **System Settings › Privacy & Security**, scroll down to Security and click **Open Anyway**. After an update macOS asks again, and once whether Bloodify may use its entry in your Keychain: choose **Always Allow**.
- **Linux:** unpack it and run `bloodify-linux/bloodify`. On Ubuntu 24.04 it needs `sudo apt install libpipewire-0.3-0t64 libsecret-1-0 libcurl4t64 libxcb-randr0 libxkbcommon0 libharfbuzz0b libfontconfig1 mesa-vulkan-drivers`. [More about Linux](app/bloodify/linux/README.md), the menu of your desktop included.

Beside each file lies its checksum, for `shasum -a 256 -c` or `sha256sum -c`.

Then click **Sign in with Spotify**. The sign-in happens in your browser, on Spotify's own page.

## If Spotify's songs don't play

Spotify is closing the way Bloodify gets songs, account by account. Every player built on librespot has [the same problem](https://github.com/librespot-org/librespot/issues/1649). On an account it has reached, you can sign in and see your library, but Spotify's songs don't play, even with Premium. It isn't a ban, and Spotify's own apps keep working.

Bloodify finds out as you sign in, says so, and offers another way: **Settings › Soloist**. Songs then play through [Spotify Soloist](https://developer.spotify.com/documentation/soloist), a small helper from Spotify that runs in the background, while you stay in Bloodify. You set it up once:

1. Make a free key on [Spotify's page](https://developer.spotify.com/dashboard/soloist) and copy it. Bloodify takes it from the clipboard as you come back, or you paste it.
2. Bloodify downloads Soloist from Spotify.
3. Choose "Bloodify" once among the devices in Spotify, in the app or the web player. Afterwards that can stay closed.
4. On the Mac, allow System Audio Recording, if you want the visualizers and the equalizer. Only Soloist is heard, and nothing is recorded.

It needs Premium, takes some more memory, and Spotify may refuse single accounts there too.

## What it does

![A playlist](docs/playlist.jpg)

- **Your library:** playlists and folders, Liked Songs, albums, artists and podcasts. Make, rename, reorder and delete playlists; add and remove songs; drag and drop; undo
- **Home as Spotify makes it:** its shelves, in its order, with Made for you and More like
- **Search** from every page, with results as you type, narrowed to songs, artists, albums, playlists or podcasts; find in a list; sort a list by its column titles
- **The music goes on:** when a list is over, songs like it follow, as Spotify chooses them. Songs are recommended under your playlists, and smart shuffle mixes such songs in: press the player's Shuffle twice. A playlist or album can also be set to play shuffled always
- **Jam:** the button with the two people starts one and copies its link, or joins somebody else's by theirs. The queue says who has added what. It needs Soloist
- **Queue and history**. Press `Q` and choose **Recently played** to see the last 50 plays on this device. Click a song to play it again. Your history survives a restart and clears when you sign out.
- **Autoplay**. Pick a song in search or history and the songs you added to the queue come next. Bloodify asks Spotify for suggestions based on your original pick. Open the queue to see what's coming up, reorder songs, shuffle or repeat. Song radio is also available.
- **Lyrics** that follow the song, when Spotify has them; click a line to go there
- **A ten-band equalizer** with presets
- **Five visuals** that follow the music, and your own: each is one small text file. They contain fast, flashing light
- **Media keys**, and the panel of your system that shows what plays; on Windows, buttons over the taskbar's preview too

It does not control or play on other devices, and it has no offline downloads. Songs you heard are kept on the disk as Spotify sent them, at most 500 MB, but playing them still needs a connection.

![The visualizer](docs/visualizer.jpg)

![Lyrics](docs/lyrics.jpg)

The library in these pictures is made up.

## What differs between the systems

| | Windows | Mac | Linux |
| --- | --- | --- | --- |
| Songs from folders | MP3, AAC and ALAC (`.m4a`), FLAC, WAV | MP3, AAC, ALAC, FLAC, WAV, AIFF | MP3, FLAC, WAV |
| Closing the window | ends Bloodify | the music plays on, from the menu bar | the music plays on, where there is a tray |
| Spotify's links from the browser | open Bloodify, if you choose it | no | no |
| Your sign-in is kept | in a file, enciphered for your Windows account | in your Keychain | in your keyring, or a file only you can read |
| Settings and library | `%LOCALAPPDATA%\Bloodify` | `~/Library/Application Support/Bloodify` | `~/.local/share/bloodify` |
| Covers and heard songs | `%LOCALAPPDATA%\Bloodify\cache` | `~/Library/Caches/Bloodify` | `~/.cache/bloodify` |

Your password never reaches the app. There are no statistics and no trackers: the app talks to Spotify's servers only. To remove everything, sign out in Settings, then delete the app and those folders.

With Soloist, Windows' volume mixer has Bloodify's helper at nearly nothing: that is meant so.

**How well each is tried.** Windows is tried with a real account, on Windows 11. The Mac and Linux builds pass their tests and start on GitHub's computers; what this fork adds has not been used there with a real account yet. If something is wrong, please [open an issue](https://github.com/iIlusion/bloodify/issues).

## Keys

On the Mac, ⌘ stands for Ctrl, and full screen is ⌃ ⌘ F.

| | |
| --- | --- |
| Space | play and pause |
| Ctrl ← Ctrl → | the song before, the next song |
| ↑ ↓ | from song to song; on a page without songs, up and down |
| ← → | 5 seconds back, 5 on |
| Ctrl ↑ Ctrl ↓ | louder, quieter |
| Ctrl K | every command, every playlist |
| Ctrl L or / | search |
| Ctrl F | find in this list |
| V | the visualizer, and back |
| L Q E P | lyrics, queue, equalizer, now playing |
| S R M | shuffle (again: smart shuffle), repeat, mute |
| A | add the song to a playlist |
| Ctrl N | new playlist |
| Ctrl [ Ctrl ] | back, forward; the side buttons of a mouse too |
| Ctrl Z Ctrl Shift Z | undo, redo |
| Ctrl 1 Ctrl 3 Ctrl 4 | Home, Liked Songs, On This PC |
| Ctrl + Ctrl − Ctrl 0 | larger, smaller, as it was |
| F11 | full screen |
| ? | all keys |

## Build it

All need [Blood](https://blood-lang.org) 0.0.26. GitHub builds and tests every change; [the workflows](.github/workflows) show each step.

**Windows:** LLVM's `clang` and `lld-link`, and the C++ build tools of Visual Studio.

    powershell -ExecutionPolicy Bypass -File app\bloodify\build.ps1      # makes out\Bloodify\Bloodify.exe
    powershell -ExecutionPolicy Bypass -File app\bloodify\release.ps1    # packs a zip and an installer; needs NSIS 3

**Mac:** Xcode.

    app/bloodify/build.sh          # makes out/Bloodify.app
    app/bloodify/release.sh        # packs a disk image and a zip

**Linux:** the libraries that [its page](app/bloodify/linux/README.md) names.

    app/bloodify/build-linux.sh    # makes out/bloodify-linux

[app/bloodify](app/bloodify/README.md) tells how the app is put together. The parts are packages of their own: [librespot](librespot/README.md) (Spotify), [vorbis](vorbis/README.md) (the decoder), [sound](sound/README.md) (speaker, equalizer, files) and [visuals](visuals/README.md).

## Numbers

Measured on a MacBook Air with an M4 and macOS 27, in a real window that lay hidden behind the desktop, against a pretended Spotify on the same Mac.

| | |
| --- | --- |
| Start until the window is there | 0.1 to 0.2 s |
| Processor while playing, without the visualizer | about 1 % of one core |
| Scrolling 10,000 songs at 120 pictures a second | about a third of one core |
| Sorting 10,000 songs | under 5 ms |
| Memory, window of 1662 × 961 on a screen with one pixel to a point | 50 to 60 MB |
| Memory on a Retina screen, window of 1430 × 860 | about 75 MB |
| Size of the app | 7 MB |

The visualizer needs more of everything; how much depends on the visual and the size of the window.

On Windows, with an i7-12700H and an RTX 3060: about 1 % of one core while playing, 5 % with the visualizer at 1904 × 1041, and 92 and 194 MB of memory right after the start. Nine tenths of that are left over from starting, and half is the graphics driver's. Ten seconds after the start, after music begins, and after you go to another window, Windows gets back what Bloodify and Soloist don't use. The app takes 5.6 MB on the disk.

## Who made it

- [awesamarth](https://github.com/awesamarth/bloodify): Bloodify itself, for the Mac
- [tgorganchian](https://github.com/tgorganchian/bloodify): the port to Windows
- [abran-labs](https://github.com/abran-labs/bloodify) and [Artyomza312](https://github.com/Artyomza312/Linux-bloodify): the port to Linux
- [iIlusion](https://github.com/iIlusion): this fork

MIT, see [LICENSE](LICENSE). The Spotify part is a rewrite of [librespot](https://github.com/librespot-org/librespot) and learned from [Spotifast](https://github.com/crmne/spotifast), [Psst](https://github.com/jpochyla/psst) and [SpotifyScraper](https://github.com/AliAkhtari78/SpotifyScraper). [NOTICE](NOTICE) names everything it is built from.

Spotify is a trademark of Spotify AB.
