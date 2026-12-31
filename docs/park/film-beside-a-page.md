# A film beside a page on the disk (31 December 2026)

Open a page from the home folder that has a film beside it: the page is there, the film doesn't play. Tried on a PowerBook6,2 with the
engines r447 and r448, H.264 with and without sound and VP8: each film had an error at once. With r448 and WebKit's sandbox off the same
films play. Films from the network aren't concerned, nor those opened from Files: they go to Videos.

Why: a page's process runs in a sandbox (`BubblewrapLauncher.cpp`) that has the system's folders, fonts and themes, the Browser's kept
scripts and a /tmp of its own, but not the home folder. The page itself and, by the source, its pictures are read by the network's process,
which isn't in it. A film with a file:// address goes past that: `webKitWebSrcGetProtocols()` names http, https and blob, so GStreamer takes
its own filesrc, and that opens the file in the page's process.

Ways to mend it, none tried:

1. **In the Browser**: pages from the disk get a web context of their own, with the page's folder added read-only
   (`webkit_web_context_add_path_to_sandbox`). It has to be done before that context's first process, and WebKit refuses the home folder
   itself, so a page that lies right in it stays as it is. Going from a page on the disk to one in another folder, or to the web, needs
   another view. Settings, cookies and what the Browser puts into pages have to be the same in both contexts.
2. **In the engine**: "file" for webkitwebsrc too, so that the network's process reads the film. No folder is opened to the page's process,
   and nothing changes in the Browser. To find out first: whether it can jump within a film without the server's answer to a range.

Not to be done: Documents or Movies opened to every page's process. The sandbox is there so that a page that breaks in can't read them.

The second is the better one if jumping works. Test: `scripts/tests/browser-film-loops.py` with `F = T` instead of the fonts' folder, on a real Mac
with TMPDIR in the home folder. The emulated Macs run without the sandbox, and there it passes in any case.
