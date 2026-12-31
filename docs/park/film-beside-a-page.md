# A film beside a page on the disk (31 December 2026)

Open a page from the home folder that has a film beside it: the page is there, the film doesn't play. Tried on a PowerBook6,2 with the
engines r447 and r448, H.264 with and without sound and VP8: each film had an error at once. With r448 and WebKit's sandbox off the same
films play. Films from the network aren't concerned, nor those opened from Files: they go to Videos.

Why: a page's process runs in a sandbox (`BubblewrapLauncher.cpp`) that has the system's folders, fonts and themes, the Browser's kept
scripts and a /tmp of its own, but not the home folder. The page itself and, by the source, its pictures are read by the network's process,
which isn't in it. A film with a file:// address goes past that: `webKitWebSrcGetProtocols()` names http, https and blob, so GStreamer takes
its own filesrc, and that opens the file in the page's process.

**The mend is patch 0309, for r449**: WebKit's source for films (webkitwebsrc) takes file:// too, so the network's process reads the film. No
folder is opened to the page's process, and nothing changes in the Browser. Tried in the emulator; it still has to run on a real Mac, with
the sandbox on (`out/k23/pb449`, step `beside`).

What had to be known first:

- **Jumping needs an answer to a range.** The source asks for the rest from a place on, and takes anything but a 206 for an error. It does so
  too for a film of more than 2 MB that it had stopped reading. The network's process read a file from the start each time; now it goes to
  the place and says 206. About 15 lines in `NetworkDataTaskSoup.cpp`.
- **The network's process doesn't look who asks for a file.** `scheduleResourceLoad()` only checks whose cookies are concerned. Who may read
  what is decided in the page's process (`SecurityOrigin::canDisplay()`, by `CachedResourceLoader::canRequest()`): file:// only for a page
  that comes from the disk. The patch changes nothing there.
- **A page from the web gets at no film on the disk**, by its address or by a redirect, before and after: the first thing the test looks at.
- **No queue in between.** WebKit's source counts as one that comes slowly, so playbin puts a queue behind it that has to fill up
  first. A film that goes round stood still in its second round that way. For file:// it no longer says so.
- A script can't read a film's pictures out of a canvas any more, if both are from the disk. It can't with other pictures from there either.

The other way, not taken: pages from the disk get a web context of their own in the Browser, with the page's folder added read-only
(`webkit_web_context_add_path_to_sandbox`). WebKit refuses the home folder itself, and each other folder needs another view.

Not to be done: Documents or Movies opened to every page's process. The sandbox is there so that a page that breaks in can't read them.

WebKit has it as bug 293696, open since May 2025, with a draft (pull request 46115) that takes the same source, but reads the file from its
start for each jump.

Test: `scripts/tests/browser-film-from-disk.py`. On a real Mac with TMPDIR in the home folder; the emulated Macs run without the sandbox, and
there it says which process had the film open.
