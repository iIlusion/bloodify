# librespot

Spotify for the player, in Blood: signing in, metadata, playlists, search, lyrics, and a song's decrypted Ogg Vorbis bytes
as a stream that loads while it is read. Needs Spotify Premium. Ported from librespot (see `NOTICE`); not made or approved
by Spotify.

## `spot`

    librespot/build.sh                  # builds and signs out/spot
    out/spot check                      # does this Mac reach Spotify? no sign-in needed
    out/spot login                      # once, on Spotify's own page
    out/spot get https://open.spotify.com/track/4GNcXTGWmnZ3ySrqvol3o4 -o song.ogg

    out/spot selftest                   # tries everything on your account and puts it back
    out/spot selftest rename            # only names and words, step by step; also reading, library, folder

`spot --help` has the rest; `-v` tells every step, without passwords, tokens or keys.

## The library

```blood
provide { std.sys.Host, librespot.MacCalls, librespot.Web.Mac, librespot.Vault.Mac("Blood music", false), librespot.Journal.Quiet } {
    let s = librespot.Session.open()?               // fails SignedOut before the first sign-in
    defer librespot.Session.close(move s)
    let g = s.song(librespot.Uri.parse(link)?)?     // facts, key, address and the first bytes
    while true {
        match g.read(mut piece)? {                  // never waits
            .Bytes(n) => decoder.feed(piece.view_of()[0..n]),
            .Waiting => g.wait(100),
            .End => break,
        }
    }
    g.close()
}
```

- **First sign-in:** `let b = BrowserLogin.begin()?`, show `b.url` in the browser, then `Session.first(b.wait()?)?`.
- **`Session`** waits for Spotify's answers, up to a minute in the worst case, so give it a thread of its own and call
  `tick()` there about once a second: it answers Spotify's pings and makes a lost line again. It must be closed.
- **`Song`** needs no session once it is open and may go to another thread. `read` and `seek` never wait. It loads half a
  minute ahead (`read_ahead` changes that) and keeps that, two megabytes behind the reader and the beginning in memory:
  under 4 MB, `held` tells. A jump further back loads again. When it fails for want of the network, its place stays; `session.renew(mut song)` lets it go on.
- **`Disk`** keeps songs for when the network goes: `Disk.Mac(folder, most)`, or `Disk.None`. Call `song.tend()` now and then; it
  fetches the rest of the song gently and says when it wants to be called again. The file holds what Spotify sent, still sealed;
  the key stays in memory, so a song from an earlier run still needs the network for that. Every
  piece of 64 KB has a checksum and is not used when it is not whole. The songs used longest ago make room, macOS may remove
  any of them, and `Disk.size()` and `Disk.clear()` look at them all. Two programs may share a folder.
- **A quick start:** `Session.open(config, .Some(uri))` when `uri` is the first song wanted, then `s.song(uri)` at once. It has the
  key on its way as soon as it is signed in, and does not wait for the country and the plan: a plan that is not Premium shows in
  the next call. `Disk` also keeps small notes (`.fact`): what the catalogue said of each song, for 30 days, and the servers of
  the last time. So a song that is on the disk costs a sign-in and its key, nothing else. `-v` tells the milliseconds.
- `song.byte_at(ms)` is a guess for a seek by time: `seek` there and let `vorbis` find the exact place.
- `song.gain` is the loudness Spotify measured.

## The library side

```blood
let p = s.whole_playlist(uri)?                  // 10,000 songs in one go, six pages at a time
let names = s.tracks(playable(p.rows))?         // or a screenful at a time
let undo = s.remove(mut p, [2])?                // exactly row 2; `p` is the new list
let again = s.undo(undo)?                       // and what undoes that
let found = s.find("never gon", 0, 20)?         // songs, albums, artists, playlists, shows, episodes in one question
```

- **Read:** `playlists` (folders, covers, counts), `playlist`, `whole_playlist`, `saved(kind)`, `is_saved`, `album`, `artist`,
  `related`, `show`, `tracks`, `albums`, `cards` (a few words about anything), `people`, `find`, `made_for_you`,
  `new_releases`, `radio`, `autoplay`, `alike`, `recently_played`, `lyrics`.
- **Write:** `new_playlist`, `add`, `remove`, `move_rows`, `rename`, `describe`, `set_public`, `save`/`follow`, `unsave`/`unfollow`.
  Each answers an `Undo`.
- **The library's order, folders and pins:** `library()` has the playlists and folders in order with the days they came.
  `arrange(what, to)` moves a playlist or a whole folder; `new_folder`, `rename_folder`, `drop_folder` (its playlists stay);
  `pins`, `pin`, `unpin`. Things are named by address, folders by `Folder.uri`. `entries()` has everything with its pin, the
  day it came and the last play, for "Recently added" and "Recents".
- **When someone else changed the list meanwhile,** it is read again, the same rows are found in it by Spotify's marks, and the
  change is made once more. If that can not be told, it fails with `Changed` and `p` is the list as it is now.
- **When an answer gets lost,** the list is looked at before anything is sent again, so nothing happens twice.
- **Pictures for playlists without one:** `album_covers(lists)` answers four album covers each (one, when there are fewer albums),
  kept until the list changes; `mosaic_address(four)` is the same as one picture from Spotify.
- **Two ways.** The client session does everything. With the person's own Spotify app (`spot app CLIENT_ID`, optional) the
  official Web API makes playlists, sets them public and names the songs played last, and stands in for the rest. It can not
  see Spotify's and other people's playlists, nor remove one copy of several or a local file. `take_route` fixes the way.
- **`Retry-After`** is kept for each way by itself: up to 5 seconds are waited out, more is an `Error.Busy`.
- **Changes from elsewhere:** after `listen()`, call `events()` along with `tick()`. While that line is down, playlists given to
  `watch` are looked at every 30 seconds, and every 5 minutes while it is up.
- **Other devices:** `devices`, `elsewhere`, `tell_device` and `transfer`. `appear(name)` shows this Mac to them; tell what plays
  with `plays(..)`, and do what `Event.Told` says.
- **`graph.blood`** holds the hashes of Spotify's named queries, with their date. When one is refused, search goes to the Web
  API or finds songs only, Made for you looks through the library and the search, and related artists come from the radio.

## Good to know

- The sign-in lies in the Keychain as "Blood music". macOS ties it to the program that wrote it, by its signature: `spot`
  and the player are each asked about once ("Always Allow"), new builds from their `build.sh` not again.
- The client session's servers are Spotify's own and may change without notice.
- Deleting a playlist takes it out of the library, as in Spotify's apps; the playlist itself stays at its address.
- HTTPS and the Keychain are macOS's own (`mac/mac.m`). The line to the access point is not TLS but Spotify's own protocol:
  Diffie-Hellman, an RSA signature that is checked, and the Shannon cipher.

## Tests

`blood test librespot` compares the ciphers, ids and sign-in messages with values from librespot's Rust crates
(`fake/vectors.py` makes them). `fake/setup.sh` builds a pretended Spotify out of those same crates, access point and web
servers, and `fake/test.sh` (`long` for all) runs `spot` through it, with drops, refusals and errors.
