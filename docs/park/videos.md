# Videos (apps/videos, g4-videos): parked 17 December

## Done (builds warning-free on x86-64; self-test 8 of 8)
- **engine.c**: libmpv through its render API.
  - OpenGL (a GtkGLArea) is used where the machine has hardware OpenGL 2.1 or later, checked once with a GDK GL context. Otherwise it uses mpv's software renderer into a cairo picture sized to the fitted video (`bgr0` on little-endian, `0rgb` on big-endian).
  - Options chosen for a G4: hwdec=no, vd-lavc-threads=1, vd-lavc-fast, skiploopfilter=nonref, framedrop=vo, bilinear scaling, no dithering, sw-fast, sws fast-bilinear, demuxer-max-bytes=32MiB, keep-open.
  - mpv's news reaches the window's thread through idle calls; the engine is reference-counted so freeing it is safe.
  - Override with `G4_VIDEOS_RENDER=gl|sw`; the menu has "Use 3D to Show Video".
- **player.c**: a frameless window with an overlay.
  - On hover: a translucent title strip (drawn traffic lights; drag the strip or the picture to move; double-click for full screen) and the floating control bar (volume, ±15 s, play/pause, full screen, time, scrubber).
  - Controls auto-hide after 2.5 s while playing; the pointer hides in full screen; resize from the bottom-right corner.
  - Keys: Space, Left/Right ±5 s (±15 with Shift), Up/Down volume, M, F, Escape, Home, Ctrl+W/O/L.
  - Sound-only files (Voice Memos' .opus) show a name panel with the controls always visible.
  - Where you stopped is saved on pause, close and once a minute while playing, and playback resumes there. The scrubber's 250 ms timer runs only while the controls are visible and it's playing.
  - Right-click menu: Open File, Show Library, New Screen Recording, Movie Inspector (stats). Files can be dropped onto a player.
- **library.c**: a TV-style window with Watch Now (Continue Watching with progress bars, Recently Added) and Library (Videos from ~/Videos, Screen Recordings from the Desktop). Cards are 16:9 with rounded corners, the length and a progress bar. It has search, a menu (Open File…, New Screen Recording, Use 3D), and rescans on focus.
- **thumbs.c**: the shared freedesktop cache (normal and large, Thumb::URI and Thumb::MTime, failures in fail/g4-videos-2). Thumbnails are made one at a time by the helper `g4-videos --thumbnail IN OUT 256`, run at nice 19. It uses ffmpegthumbnailer if installed, else mpv's software renderer on a frame 10% in (the beginning, if there's none there), and prints the length and size for the cards. It has 30 seconds of the processor's time, not the clock's; one there wasn't time for isn't noted as a failure, and is tried again the next time Videos opens.
- **store.c**: `~/.local/share/g4linux/videos/library.ini` holds position, length and size per file. A position within the first 10 s or near the end counts as "from the start", and near the end also marks the video finished. Settings are in `~/.config/g4linux/videos.ini`.
- **main.c**: GtkApplication org.g4linux.Videos (handles opening files), `--self-test`, `--thumbnail`, `--version`.
- Also done: the Makefile, `g4-videos.desktop` (video MIME types, a "New Screen Recording" action), and the SVG and 128-pixel PNG icon.
- Test hooks: `G4_VIDEOS_TEST=1` prints open and state lines; `G4_VIDEOS_TIMING=1` prints time to play, the renderer and frame stats at close; `G4_VIDEOS_AO=null`.

## Not yet run or written
- Nothing has been run in a window yet. The player, library and thumbnail helper are written but untested on screen.
- Not written yet: the test harness, sample videos, checks, screenshots, the PowerPC build, the ebuild and pack line.

## Next steps
1. Write `scripts/tests/videos-app.sh`, modelled on photos-app.sh: T=/tmp/g4videos, display :87, `G4_VIDEOS_AO=null`, and a stand-in `g4-shell` that logs its arguments. Generate samples with ffmpeg:
   - an MPEG-2 PAL DVD `.mpg` (`-target pal-dvd`);
   - H.264 baseline 640x360 `.mp4`;
   - MPEG-4 ASP `.avi`;
   - "Screen Recording 2026-12-15 at 19.42.10.mp4" (mpeg4, q 5, no B-frames, 1024x768) on the Desktop;
   - `~/Music/Voice Memos/Memo 1.opus`.
2. Run it: open each file, check frames are drawn (stats), Space/Left/Right/F behave, closing and reopening resumes, the opus file opens as sound only, the library's thumbnails appear in the cache with tags and durations are stored, Continue Watching shows the half-watched one, and New Screen Recording runs `g4-shell --open record`. Check idle when paused is 0 (all threads, including mpv's) and note CPU while playing (SW and GL on llvmpipe, x86).
3. Take screenshots to `out/app-shots/videos-*.png`: the player with controls, sound only, and the library's Watch Now and Library pages in light and dark.
4. PowerPC: build in the build root (`mpv.pc` is there: mpv 0.42, xv, egl, alsa) and run the self-test. Write `overlay/g4linux/videos/videos-1.ebuild` (gtk+:3, media-video/mpv[libmpv]) and the pack line `pack g4linux/videos "g4-videos-@PV@.tar.gz" "$ROOT/apps" videos`.
5. For the PowerBook session: compare SW against GL CPU use. If SW is heavy for SD, try mpv's `vo=xv` embedded through `wid` (XVideo scales and converts on the GPU); the controls would then need their own popup window.

## For the coordinator (no shared files edited)
- **g4-shell**: Videos runs `g4-shell --open record`. Add to the `_G4_OPEN` handler in g4-shell.c:
  `else if (!g_strcmp0(what, "record")) { if (cap.mode != TB_REC_SCREEN && cap.mode != TB_REC_PORTION) cap.mode = TB_REC_SCREEN; tb_open(); }`
  (`--open screenshot` already opens the toolbar, but in its last mode.)
- **mimeapps.list**: change the video types from `vlc.desktop` to `g4-videos.desktop` for video/mp4, video/x-matroska, video/webm, video/mpeg, video/x-msvideo, video/quicktime and video/ogg. Optionally add video/x-m4v, video/3gpp, video/mp2t and video/dv. Leave audio (including audio/x-opus+ogg) on Music.
- **Menu, Dock, store and desktop-4** entries are still to list once it's tested.

## Later: a player's window goes before the place in the film is kept (31 December)
Closing a player keeps the place in the film first (`on_delete()` in player.c: `save_place()`, `vset_save()`), and only then does the window go.
GLib writes both files through to the disk (`g_key_file_save_to_file()`), in the thread that draws. With 60 MB of other files still to be
written, that thread waited for the disk and the window went after 0.9 s instead of 0.3 (PowerBook6,2, one of six closings; 0.3 s is the
usual time). A longer wait is likely with more to be written; not measured.

- Hide the window first, mpv ending before it (`end_engine()`, as it is now), and write after that, from an idle call; the program mustn't end
  before it's written (`g_application_hold()`), nor may a log-out or Ctrl+Q lose it.
- The same writing happens each minute while a film plays and at each pause: the film goes on (mpv has threads of its own), the controls stand.
- The first closing after the library was opened takes 0.5 s with nothing waiting for the disk: 0.35 s of it is the drawing thread's own work
  after mpv has ended. What it does wasn't looked at; `library_refresh()` is called there, a guess.

## Left out: decoded pictures kept waiting (31 December)
mpv can decode ahead (`vd-queue-enable`, off by itself). Another program that wants the processor for a second then costs no picture. On
the PowerBook6,2, 480p24 in a window, with 6 pictures waiting (`vd-queue-max-samples`):

- A second of other work: no picture lost in each of three rounds, 16 without the queue.
- It costs 3 points of the whole processor (65.7 to 68.8 %), at any length of the queue, so it's the second thread's price (a guess).
- With 30 % of the processor taken away by another program, about what a 700 MHz G4 has left (a guess): 61 to 78 pictures lost in 12 s
  with it, 29 to 45 without.

So it helps the Macs that have room and harms the slow ones. mpv makes that thread only when it opens a decoder, so a player that measures its
first seconds and then decides would have to open the decoder again, in the middle of the film. That's more than it's worth for now.
