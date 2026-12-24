// What the Ideas page of Help Improve G4 Linux shows: written by hand, by the G4 Linux team.
// An idea somebody sends in is never shown by itself; it comes here, in our words, once it
// has been read and there's something to say about it. Newest first in each state.
//   id      short, never used again for another idea (the likes are counted by it)
//   state   "looking" (being looked at), "building" (being built) or "done"
//   title, detail   one line each, 90 and 160 characters at most
export const IDEAS = [
  { id: "slow-pictures", state: "building", title: "Pictures that stay blank or too dark on a slow connection",
    detail: "WebP pictures with see-through parts, if they were shown while they were still arriving." },
  { id: "secure-pages", state: "building", title: "Secure pages that take a G4 less work",
    detail: "The Browser asks for the encryption that a G4 handles fastest. Being measured." },
  { id: "javascript", state: "building", title: "Faster web pages with a lot of JavaScript",
    detail: "The Browser turns scripts into the G4's own instructions. Being tested." },
  { id: "news-pages", state: "building", title: "Pages that leave the processor alone when nothing moves",
    detail: "Some news pages keep a G4 busy although nobody touches them." },
  { id: "slow-disk", state: "building", title: "Starting from disks that take long to answer",
    detail: "For PowerBooks and iBooks that installed fine and then didn't start." },
  { id: "fixed-bars", state: "building", title: "Faster scrolling on pages with a bar that stays at the top",
    detail: "The Browser works out the whole page again at every step there, for nothing." },
  { id: "web-fonts", state: "looking", title: "Pages that use web fonts",
    detail: "The Browser works out the whole page again for each font. Our first try saved too little on a news page." },
  { id: "late-disk", state: "looking", title: "A hard disk that takes a minute to answer at start-up",
    detail: "Found in a report from a PowerBook. Linux may be making a 30-second wait twice as long." },
  { id: "effects-32mb", state: "looking", title: "Smooth effects on large screens with 32 MB of graphics memory",
    detail: "The Mac mini and other Radeon Macs." },
  { id: "rage-128", state: "done", title: "A driver to try on Macs with an ATI Rage 128",
    detail: "The chip moves the windows itself. You start the trial; no real Mac has run it yet. In G4 Linux 27, update 5." },
  { id: "session-length", state: "done", title: "Choosing how long a help session may last",
    detail: "From 4 hours to two days. In G4 Linux 27, update 4." },
  { id: "right-click", state: "done", title: "Right-clicking on a web page no longer ends the Browser",
    detail: "Found in your reports. In G4 Linux 27, update 3." },
  { id: "desktop-back", state: "done", title: "The menu bar and the Dock always come back",
    detail: "Found in a report from a PowerBook. In G4 Linux 27, update 3." },
  { id: "static-programs", state: "done", title: "Building your own programs with -static works",
    detail: "Found on a Mac mini. In G4 Linux 27, update 3." },
  { id: "ideas-page", state: "done", title: "A page to send ideas and see what's happening",
    detail: "This one. In G4 Linux 27, update 2." },
  { id: "services", state: "done", title: "A service you switched off stays off after an update",
    detail: "In G4 Linux 27, update 2." },
  { id: "scrolling", state: "done", title: "Faster scrolling on long web pages",
    detail: "In G4 Linux 27, update 1." },
];
