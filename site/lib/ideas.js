// What the Ideas page of Help Improve G4 Linux shows: written by hand, by the G4 Linux team.
// An idea somebody sends in is never shown by itself; it comes here, in our words, once it
// has been read and there's something to say about it. Newest first in each state.
//   id      short, never used again for another idea (the likes are counted by it)
//   state   "looking" (being looked at), "building" (being built) or "done"
//   title, detail   one line each, 90 and 160 characters at most
export const IDEAS = [
  { id: "javascript", state: "building", title: "Faster web pages with a lot of JavaScript",
    detail: "The Browser turns scripts into the G4's own instructions. Being tested." },
  { id: "news-pages", state: "building", title: "Pages that leave the processor alone when nothing moves",
    detail: "Some news pages keep a G4 busy although nobody touches them." },
  { id: "slow-disk", state: "building", title: "Starting from disks that take long to answer",
    detail: "For PowerBooks and iBooks that installed fine and then didn't start." },
  { id: "fixed-bars", state: "building", title: "Faster scrolling on pages with a bar that stays at the top",
    detail: "The Browser works out the whole page again at every step there, for nothing." },
  { id: "effects-32mb", state: "looking", title: "Smooth effects on large screens with 32 MB of graphics memory",
    detail: "The Mac mini and other Radeon Macs." },
  { id: "ideas-page", state: "done", title: "A page to send ideas and see what's happening",
    detail: "This one. In G4 Linux 27, update 2." },
  { id: "services", state: "done", title: "A service you switched off stays off after an update",
    detail: "In G4 Linux 27, update 2." },
  { id: "scrolling", state: "done", title: "Faster scrolling on long web pages",
    detail: "In G4 Linux 27, update 1." },
];
