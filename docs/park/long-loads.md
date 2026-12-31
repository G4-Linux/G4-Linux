# Long films and the network process's memory (for later; the memory isn't mended)

Found on 1 January 2027 with a film of ten minutes, 480p, 93 MB, on the PowerBook G4 12-inch (1 GHz, about 1.2 GB, kernel r25). The processor time is mended
by engine patch 0316. This is about the memory, which would hurt a Mac with 512 MB.

## Measured

- While the film came in one load, the network process grew from 51 to 144 MB (resident), and the Mac's available memory went down by as much.
  When all of the film was there, after some three minutes, neither changed until the end, seven minutes later.
- When the film came in portions of 1.7 MB, the same process stayed at 47 to 49 MB.
- The page's process stayed at 146 MB with the first film. With a server that can't send parts of a file it was between 143 and 189 MB after 48 seconds.

## Measured with the engine r450 (0316 is in it), films painted as they are today, in a window

The same film and the same Browser, by turns against r449, 8 Mbit/s, the pictures that were seen on the screen.

| | r449 | r450 |
|---|---|---|
| in one load, 48 seconds, two runs each | 1.3 and 1.6 pictures a second, the longest pause 3.8 and 3.4 s | 4.5 and 4.4, the longest pause 1.5 and 0.9 s |
| the last 16 seconds of these | 0.5 and 0.5 | 4.5 and 4.2 |
| in full screen, one run each | 0.9 | 2.5 |
| in portions, 18 seconds | 5.1, 4.8, 4.8 | 4.9, 5.2 |
| the network process after 48 seconds in one load | 101 MB | 95 MB |
| the page's process then | 180 and 181 MB | 139 and 139 MB |

With a server that sends parts the film still came in one load in 2 of 6 visits with r449 and in 4 of 6 with r450. Six are too few to say whether that's chance;
nothing in r450's patches touches the choice, as far as reading shows. The one load costs a painted film about one picture in four also with r450
(3.7 to 3.9 a second in the first 18 seconds, against 4.9 to 5.2), and it takes all this memory: so what decides between the two is worth finding first.

## Where they come from (read in the source, 2.52.6)

NetworkResourceLoader keeps every byte of an answer in m_bufferedDataForCache until the last one is there, for the store on the disk, up to an eighth of
that store's size. Only then does makeStoreDecision() look whether the answer may be stored at all. The test's server names neither a lifetime nor a
version (ETag, Last-Modified) of its film, and such an answer isn't stored: the 93 MB were kept for nothing.

## Guesses

- Why the memory doesn't come back after the load: the pieces are 8 KB each, and the C library's malloc keeps blocks of that size for itself.
- Whether a film comes in portions or in one load: with the same page and server it came in one load twice and in portions three times (told by the memory). WebKit's player lets a
  load rest while more than 2 % of the film waits in its source. With its buffer on the disk (GStreamer's "download" flag, set when the page's
  preload becomes "auto") nothing waits there, so the load never rests. When play() comes before that buffer is chosen, it may be the one or the other. "preload=auto"
  in the page from the beginning didn't bring the one load about: twice in portions, by the server's own list.

## What could be tried

1. Ask what can be known from the head of the answer already when it comes, and keep nothing that won't be stored.
2. No list for films above a few MB, whatever the head says: on a G4's disk they push everything else out of the store.
3. A limit that goes by the Mac's memory and not only by the store's size.

To see it: scripts/tests/browser-long-load.py has the page and the server; a server that answers with "Accept-Ranges: none" makes a film come in one load
every time.
