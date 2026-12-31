<!--
The words of /steps: every step forward since G4 Linux 27, update by update, and in the release itself. steps.py makes the page of them, and counts.
By hand, with every update:

- A new "## Update N" on top. The page takes its date and its release notes' address from site/data/release.json, and isn't
  built while that doesn't have the update: nothing is listed before it's out.
- One line is one thing an owner gets, "- Faster: ", "- New: ", "- Fixed: " or "- Safer: ", the program or part first. About
  25 words at most, for somebody who doesn't program. No thing twice, and none cut in two to make more of it.
- Figures only from the release notes or from a commit's "Tested:". Nothing measured, no figure.
- What had only run in an emulated Mac ends with "*Seen in an emulated Mac.*"
- Under the lines, not counted: what an update costs, what was changed back, what's still open.
- Not here: tests, notes, the website, what is built but switched off. About a security fix, only what the release notes say.
- The release itself is the last section, "## G4 Linux 27", in parts, "### Browser". Before it was 2026.12.5: what was only
  broken in between is no step. A new program is one New line and a few for what it can do. What an update has changed
  again stands as it is today, once.

    python3 site/tasman/steps.py        the count by update and kind, and the lines that are too long
-->

# Every step

{steps} steps forward in {updates} updates since G4 Linux 27 came out on {since}, and {release} in the release itself. Everything an owner gets is here, however small.

Each line is one thing: **faster**, **new**, **fixed** or **safer**. The times were measured on a 12-inch PowerBook G4 at 1 GHz, before and after. Where nothing was measured, there's no figure. *Seen in an emulated Mac* means that it hadn't been tried on a real one when the update came out. Some other lines had only been tried on the computer that G4 Linux is built on by then. Everything up to update 25 has since been installed on that PowerBook.

## Update 25

- Fixed: **Videos:** The second film opened from the library has its picture, too. It had only sound.
- Fixed: **Videos:** Closing that film froze Videos since update 24, 10 of 10 times on a PowerBook. Now none of 40.
- Fixed: **Videos:** A 480p film starts without a gap on a 1 GHz PowerBook: 0 to 3 pictures left out, not 13 to 58.
- Fixed: **Videos:** No thin black line beside or below some films.

## Update 24

- Faster: **mpv:** A film in 480p takes 67 % of a 1 GHz PowerBook's processor in a window, not 83. In full screen it's 67, not 84.
- Faster: **mpv:** Its controls on the picture take no time while they're hidden.
- Faster: **Videos:** On a Power Mac with two processors, both decode the film. Not yet measured on one.
- Fixed: **Films:** Some H.264 films had wrong points where one picture blends into the next.
- Faster: **Browser:** Films on a page show 15 pictures a second in 360p on a 1 GHz PowerBook, not 8. In 480p 6 or 7, not 1 or 2.
- Faster: **Browser:** What you send goes over the connection that's open. Ten messages in a row take 0.6 seconds, not 2.4.
- Faster: **Browser:** Blurred pictures and shadows are drawn 11 to 15 times faster.
- Faster: **Browser:** A blurred picture behind a film is kept. One picture of the film takes 80 ms on our test page, not 653.
- Faster: **Browser:** Text that arrives in pieces, as in a chat, takes less than half the processor's time.
- Faster: **Browser:** Tabs you haven't looked at for a while come back in 0.4 seconds, as you left them. Loading one again took 8.5.
- Fixed: **Browser:** Backspace and Delete stop when you let go of them, on slow pages too.
- Fixed: **Browser:** A film that changes its size could end the page.
- Fixed: **Browser:** With the lighter version on, a site that checks its visitors never let you in. The Browser now goes back to the full one there.
- Fixed: **Browser:** A page that was still loading when the lid closed loads again. So far seen in a test.
- Fixed: **Browser:** After sleep, pages don't wait for connections from before it.
- Fixed: **Browser:** It stays with IPv4 or IPv6, whichever works, rather than choosing again for every site.
- Fixed: **Browser:** Its own pages, such as "This page was stopped", are light or dark like everything else.
- New: **App Store:** Its search finds programs beyond our own shelves, with what they are and how big the download is.
- New: **Text:** Command and Option with the arrow keys move by line, text and word in nearly every program, and Shift selects.
- New: **Text everywhere:** Command and Option with Backspace delete to the line's start, or a word.
- Fixed: **Log Out:** The question that Shift-Command-Q brings has the keyboard.
- Fixed: **Pointer:** One that typing hid is there again as soon as it's moved.
- Fixed: **Applications:** A program's new version brings its new launcher along.
- Fixed: **iMac G4 of 2002:** The screen's brightness has even steps.
- Faster: **Software Update:** What each package has done after it is done once, at the end.
- New: **Dock:** At the left or right of the screen, with its names, menus and folders beside it, in System Settings, Desktop & Dock.
- New: **Dock:** Hides if you like, and comes back about half a second after the pointer reaches its edge.
- New: **Windows:** Shrink straight into the Dock instead of pouring into it, if you choose the Scale effect.
- Fixed: **Dock:** A Classic one called up over a full-screen window went away again while the pointer rested on the screen's last row.
- Fixed: **Hot Corners:** One at the top could lock the screen during a film that was switched to full screen.
- Faster: **Text:** A window with a long text in it follows its corner with 10 steps a second while it's resized, not 6.
- Fixed: **Browser:** A site could forget you after a restart, when two of its cookies had the same name on different paths.
- New: **Browser:** When a page crashes, it notes where in its engine that was, never which page, for a report you may send.
- Fixed: **Mail:** A message with an empty part in it could make it quit.
- Fixed: **Mail:** It says again when a server can't be reached. It had stopped telling you, and mail just didn't come.
- Fixed: **Mail:** A message with stray zero bytes in its text is shown whole, not only up to the first one.
- Fixed: **Films on a GeForce FX:** Many had colours up to 20 of 255 steps off in Videos and mpv. Now it's 2 at most.
- Fixed: **Browser:** A page with a service worker and something from another site in it, such as an embedded film, could stop working. WebKit's own mend is in.
- Safer: **Mail:** When its store is found damaged, it's put aside under a name of its own. With a wrong clock, unsent mail could have been lost.

## Update 23

- Fixed: **Browser:** Selecting text upwards past a quote in a forum's answer field stopped the page for up to 64 seconds. Now it takes 0.2.
- Fixed: **iMac G4 of 2002:** Its own graphics chip draws the desktop. The screen used to go dark, and only Safe graphics worked.
- Fixed: **iMac G4 of 2003:** The screen's light keeps its strength with the chip's own driver.
- Fixed: **iMac G4:** An empty plug for a second screen isn't taken for a screen.
- Faster: **Desktop:** On the GeForce FX, windows move at 58 pictures a second, not 30, and open, close and slip into the Dock as smoothly.
- Faster: **Films:** Beside a film in full screen the desktop's effects take 1 % of the processor, not 40. In 480p, picture and sound stay together.
- Fixed: **GeForce FX:** A film or window beside a 3D program no longer lacks parts of its picture: 16 of 100 in our test before, none now.
- Fixed: **mpv:** The comma key goes one picture back again. It ended mpv.
- Fixed: **Desktop:** After a film or game in full screen, no old picture is left beside it.
- Fixed: **Browser:** A page stops scrolling when the key is let go. A slow one went on for seconds.
- Fixed: **iMac G4 of 2002:** The light goes off with the screen, and its brightness can be set.
- New: **Older trackpads:** Two fingers scroll on PowerBooks and iBooks from before 2005. It's a switch in System Settings, off at first.
- Faster: **Browser:** Moving pictures in a page have a share of the time. A page with four of them takes 18 % of the processor, not 66.
- Fixed: **Browser:** Forums no longer take you for a stranger after each page, and accept posts and reactions again.
- Fixed: **Browser:** The scroll bars can be seen well, in light and in dark pages.
- New: **Browser:** A page that hangs can be stopped with one click, while the rest goes on.
- New: **Browser:** The first window opens with a page of one's own.
- New: **Browser:** Bookmarks are on the start page.
- New: **Browser:** A bookmarks bar, off at first.
- New: **Browser:** A site's articles can always open in Reader, without loading the page around them.
- New: **Browser:** It offers the light edition that a few news sites have. A CNN article is 623 KB there, not 5,307.
- New: **Browser:** Bookmarks from other browsers can be imported, from the HTML file they export.
- Faster: **Hard disks:** On the power adapter they no longer park their heads all the time, on a 17-inch PowerBook twice a minute. Now not once in 25.
- Faster: **Network:** A question for a website's address that gets lost is asked again after one second, not five.
- New: **Network:** A fixed address can be set in System Settings.
- Fixed: **12-inch PowerBook G4 at 1.5 GHz:** The fan turns slowly and evenly. It used to stop and start.
- Faster: **GeForce2 MX to GeForce4 MX:** Launchpad opens in a fifth of a second. It could take seven.
- Fixed: **GeForce2 MX to GeForce4 MX:** Doom no longer ends as it opens.
- Fixed: **Mail:** The arrow keys, Home and End move through the messages again.
- Fixed: **Mail:** Setting up one's own mail server, it says which field is empty.
- New: **Mail:** It finds out whether a server's port wants TLS or STARTTLS.
- New: **Mail:** It knows the servers of Fasthosts and Livemail.
- New: **Help:** Text in the team's messages can be copied.
- Fixed: **Help:** The pointer stays in sight while an answer is written.
- New: **Help:** A sound and a notification say that a message has come.
- Fixed: **Battery:** A worn battery's nonsense no longer brings warnings that it's empty.
- Fixed: **Energy:** The battery's power is shown again.
- New: **Login window and lock screen:** They show the battery.
- Fixed: **Music:** A CD comes out even when the drive holds on to it.
- Fixed: **Eject key:** The same for the key.
- Fixed: **System Information:** It says so when there is no temperature sensor.
- New: **Benchmark:** A page shows the road to the graphics chip, every clock on it, and measures how much it carries.
- New: **App Store:** Inkscape, Scribus, FileZilla, Liferea, Sudoku and the Marathon trilogy, for owners to try first.
- New: **Files:** The shared folders of a Windows PC, with Windows Sharing from the App Store.

## Update 22

- Faster: **12-inch PowerBook G4 at 1 GHz:** Pictures reach the graphics chip over AGP: a page's picture takes 13 thousandths of a second, not 30 to 32.
- Faster: **GeForce FX 5200:** 3D keeps its pictures in blocks the chip fills up to three times faster. Quake III goes from 19 to 31 pictures a second.
- Faster: **GeForce FX 5200:** The screen is cleared for the next 3D picture in 3 thousandths of a second, not 17.
- New: **Weather:** Any of 160,000 towns, by a few letters. The list is on the computer, so nobody learns what is typed.
- New: **Temperatures:** Celsius or Fahrenheit for the whole system, by country, or as chosen in System Settings.
- New: **Desktops:** Control-Command with the arrows changes the desktop, or the keys chosen in System Settings. Control with the arrows goes from word to word again.
- New: **Menu bar:** A menu opens as the pointer slides to its name, all along the bar.
- New: **Browser:** Cookies and website data can be cleared, for one website or for all.
- New: **App Store:** Quake, Quake II and Quake III Arena, each with its free version ready to play and a place for the full game.
- New: **App Store:** 40 more apps that build for the G4, for owners to try first.
- Faster: **App Store:** SuperTux is about 23 MB less to download.
- Fixed: **Mail:** Messages show from servers that refuse a part of what Mail asked for. Tried with make-believe servers.
- Fixed: **Mail:** An address at one's own domain finds its servers when a hosting company looks after it.
- Fixed: **Files:** A disk that was ejected is no longer said not to be.
- Fixed: **Desktop:** The accent colour is used everywhere. Some buttons turned blue under the pointer.
- Fixed: **Login:** The pointer is as large as on the desktop.
- Fixed: **Menu bar:** It no longer lies over a game that starts while the pointer rests at the top.
- Fixed: **Menu bar:** The Window menu has one dividing line, not two, when no window is open.
- Fixed: **Wi-Fi menu:** The names stand in one line, with each network's strength at the right.
- Fixed: **System Settings:** Natural scrolling is only offered when there's something to scroll with.

## Update 21

- Faster: **Radeons with 32 MB:** A dragged window is drawn 82 times a second, not 46, and follows three times closer. Measured on an iBook G4.
- Faster: **Browser:** What a page runs often becomes real G4 code. The page with the most JavaScript takes 24 % less time for its work.
- Faster: **Browser:** A page with charts takes 7 to 8 % less time for its work, and one with a text editor 4 %.
- Faster: **Browser:** An animation that never stops takes about 20 % of the processor, not 66 %, and the fan calms down.
- Faster: **Files:** Scrolling the icons takes a third of the work: 23 thousandths of a second a notch, not 72.
- Faster: **Photos:** Scrolling the grid takes a third of the work, and it stops a quarter of a second after the last notch, not 2.5.
- Faster: **Pictures:** Scrolling a PDF takes a third of the work: 18 thousandths of a second a notch, not 53.
- Faster: **App Store:** Two fingers scroll it with 17 to 19 new pictures a second, not 6, and the longest wait is about 0.4 seconds, not 1.6.
- Faster: **All windows:** The soft glow at the end of a page is gone. The processor drew it, for up to 0.16 seconds each time.
- Fixed: **All windows:** Scrolling with two fingers no longer shows the same few lines repeated down the window. Movements are added up for each picture.
- Fixed: **Browser:** A bar or button that a page fixes to the window stands still while the page scrolls. It used to jump at every step.
- Fixed: **Brightness keys:** On an iBook or PowerBook with a Radeon there's a picture at every step. The last two used to be black.
- Fixed: **Brightness keys:** The first press brings the light back from black, with a Radeon. It used to take two.
- Fixed: **Text:** Return ends a list also when a tab was left at the end of an item.

## Update 20

- Faster: **Desktop:** With an NVIDIA chip, windows are quick again after a game: 30 pictures a second while one is dragged, not 26 to 28.
- Fixed: **Desktop:** Nothing is left undrawn when a game has filled the graphics memory of an NVIDIA chip. It's drawn a moment later.
- Fixed: **Desktop:** No more stray dots in a window's title after a game, with an NVIDIA chip older than a GeForce 8.
- New: **Photos:** An open photo zooms, with Control and the wheel or from the View menu.
- New: **Photos:** Drag an enlarged photo to look around in it.
- New: **Photos:** Actual Size and Zoom to Fit are in the View menu.
- New: **Text:** Lists have levels: Tab moves an item in, Shift and Tab out again, and the numbers follow.
- Fixed: **Text:** A list copied from Notes is still a list, with its levels, titles and bold words.
- Fixed: **Text:** The same goes for copying from one document into another.
- Fixed: **Stickies:** The bar where the next letter goes can be seen in the dark look.
- Fixed: **Start:** No FireWire error flashes up before the start-up picture any more.

## Update 19

- New: **GeForce 4 MX:** A flat screen on a Power Mac with an ADC plug has its picture, at full size. It used to stay dark.
- New: **GeForce 4 MX:** A second screen on the VGA plug works beside it.
- New: **Displays:** The brightness of the 22-inch Cinema Display is in System Settings, and that of the 15 and 17-inch Studio Displays.
- Fixed: **Displays:** Two screens of different size stand side by side from the first start. They used to lie on top of each other.
- Fixed: **Displays:** The Titanium PowerBook with 16 MB of graphics memory shows its desktop on a large screen. Before, there was only text.
- Faster: **Displays:** The graphics chip draws that desktop. A memory limit in the driver would have left it all to the processor.
- Fixed: **Displays:** The Radeon driver could swap the two halves of each pixel at 16 bits, which mixed up all colours.
- Faster: **Doom:** Without 3D it shows 32 pictures a second instead of one every three seconds, on a 1 GHz PowerBook with its chip left out.
- Fixed: **Doom:** Its colours are right on a Cube with a Rage 128. They were pink and yellow.
- Faster: **Games:** Without a 3D chip, every game made with SDL shows its pictures directly, without a stand-in for 3D.
- Fixed: **Printing:** A page for a laser printer is drawn in strips, in 33 MB of memory instead of up to 546.
- Faster: **Notes:** A letter typed in a long paragraph is there after 55 ms, before 73.
- Faster: **Text Editor:** The same, after 51 ms, before 66.
- Faster: **Desktop:** Icons and pictures with transparency are made ready for the screen in a third to two thirds of the time.
- New: **Kernel:** A Mac with two processors has the same one as all others, for the first time since the launch.
- Fixed: **Start:** The start-up picture fills the larger of two screens.
- Fixed: **Welcome:** The film at the first login starts on a Mac with a GeForce 2 to 4.
- Fixed: **Software Update:** An update that is just coming out isn't called unsigned any more.

## Update 18

- Fixed: **Trackpads of 2005:** The pointer keeps still while a finger rests. In one 12-inch PowerBook's recordings it wanders 0.13 mm at most, before up to 1.6.
- Fixed: **Trackpads of 2005:** A finger that comes down softly is noticed. One had lain there for eight seconds without the pointer following.

## Update 17

- Faster: **Browser:** Typing stays quick while another tab is busy. A letter shows up after 0.12 seconds instead of 0.65 in our test on a 12-inch PowerBook.
- New: **Displays:** With an ATI Rage 128, a switch lets the graphics chip move windows. The driver scrolls 3 times as fast on a Power Mac. Off at first.
- Safer: **Displays:** If that switch leaves the screen black, the next start goes back to the usual way by itself.
- Fixed: **Software Update:** It said that a new kernel was installed when there was none.
- Fixed: **Software Update:** With an empty clock battery, the next big release could have been taken for a failed one, and taken back.

## Update 16

- Faster: **Browser:** Typing a reply in a long forum thread. In a copy of one on a 12-inch PowerBook, a letter shows up after 0.09 seconds instead of about a second.
- Fixed: **Browser:** Fast typing in such a thread no longer falls behind. The letters used to wait more than three seconds, now about a hundredth.
- Fixed: **Browser:** If you click elsewhere while a page is still busy with what you typed, the letters stay where you typed them.
- Fixed: **Browser:** A double click, and marking text with the pointer, wait their turn behind your typing too.
- New: **Doom** in the App Store. It opens straight into the game, with the first episode included.
- New: **Doom:** Twice the resolution, smoother movement, and all settings in the game's own menu. It's Crispy Doom.
- New: **Doom:** Own the full game? Open its .WAD file once, and it's in the list from then on.
- Fixed: **Doom:** Chocolate Doom had nothing to play and asked for a "command line parameter". The update changes it to Doom, and copies your saved games and settings.
- New: **Freedoom** in the App Store: a complete free game with its own levels.
- New: **Help:** While the team is connected to help you, you can write back to them.

## Update 15

- Fixed: **Fan:** It no longer jumps from one speed to another. In a test of hard work and rest on a 12-inch PowerBook, sudden changes went from 15 to 1.
- Fixed: **Fan:** A temperature that was misread no longer runs it at full speed. In 3,387 readings on a 12-inch PowerBook, none was wrong.
- Fixed: **Fan:** It gets faster as soon as the Mac gets warmer, and slower in small steps.
- New: **Dock:** Right-click an open app and choose Keep in Dock, and it stays there.
- New: **Dock:** Remove from Dock takes an app out again. It stays on the Mac.
- New: **Dock:** Drag an app from the Applications folder to the place in the Dock where you want it. *Seen in an emulated Mac.*
- New: **Launchpad:** Drag an app from Launchpad onto the Dock to keep it there.
- Fixed: **Launchpad:** An app let go of over the Dock no longer sticks to the pointer.
- Fixed: **Launchpad:** It opens every time you click it in the Dock. Up to 22 of 300 clicks did nothing. *Seen in an emulated Mac.*
- Fixed: **Dock:** An app that was removed from the Mac no longer leaves its picture in the Dock. *Seen in an emulated Mac.*
- New: **Software Update:** Check Now is on the page when the Mac is up to date, too.
- Fixed: **Software Update:** An answer older than the last one is called that, not "not signed".
- Faster: **Software Update:** 60,000 small files and links unpack in 84 seconds on a PowerBook. Before, half of them took nine minutes. It counts from the next update on.

## Update 14

- Fixed: **Browser:** Websites that keep you logged in for good still do after the Browser was closed. *Seen in an emulated Mac.*
- New: **Browser:** A JavaScript compiler to try, in Settings. Pages that check your browser take a quarter less time, some others longer: it's off.
- New: **Browser:** If a page crashes with the compiler, the Browser goes on without it by itself. *Seen in an emulated Mac.*
- New: **Browser:** The scripts of websites it keeps ready may take up to 256 MB, or 4 GB if you choose so. *Seen in an emulated Mac.*
- Faster: **Browser:** Scripts run about 4 % faster without the compiler.
- Faster: **Browser:** Secure connections start in 36 ms instead of 41 with many websites.
- Faster: **Browser:** Pictures that a page wants later aren't loaded at once any more. *Seen in an emulated Mac.*
- Faster: **Browser:** A picture that a page announces in several sizes is loaded once, not twice. *Seen in an emulated Mac.*
- Faster: **Browser:** A table with shared borders is laid out with far less work. *Seen in an emulated Mac.*
- Faster: **Browser:** Rows added at the end of a table are painted together, once. *Seen in an emulated Mac.*
- Faster: **Browser:** A font that a page names and that isn't here is looked for once, not in every size. *Seen in an emulated Mac.*
- Fixed: **Browser:** Silent films go on when you scroll back to them. *Seen in an emulated Mac.*
- Fixed: **Browser:** A film goes on after a gap in its data. *Seen in an emulated Mac.*
- Fixed: **Browser:** A film or sound that a page has put together itself no longer ends the page. *Seen in an emulated Mac.*
- Fixed: **Browser:** Pages that decode sound themselves no longer crash, and it isn't noise. *Seen in an emulated Mac.*
- New: **Browser:** In Dark, websites are asked for their dark version, and the start page is dark as well. *Seen in an emulated Mac.*
- Fixed: **Browser:** A link clicked in another program brings the Browser to the front. *Seen in an emulated Mac.*
- Safer: **Browser:** Finished machine code can't be overwritten, and five weak places in the code for PowerPC are mended. *Seen in an emulated Mac.*
- Faster: **Programs:** Browser, Mail, Notes, Calendar and Photos start about 1 ms sooner each.
- Fixed: **App Store:** SuperTux, mGBA and FCEUX can be installed. *Seen in an emulated Mac.*
- Fixed: **App Store:** NetHack opens, also from Launchpad and the Applications folder. *Seen in an emulated Mac.*
- New: **App Store:** Geany, once installed, is in Applications and Launchpad. *Seen in an emulated Mac.*
- Fixed: **App Store:** An installation begins with "Getting ready…", not with a package's name. *Seen in an emulated Mac.*
- Faster: **Contacts:** With hundreds of people, the whole list is made again with a quarter of the work when you clear a search. *Seen in an emulated Mac.*
- Faster: **Notes:** With hundreds of notes, the whole list is made again with a quarter of the work when you clear a search. *Seen in an emulated Mac.*
- Fixed: **Contacts and Notes:** A click while the list is made again isn't lost. *Seen in an emulated Mac.*
- Fixed: **Contacts:** A card that's in two address books: dragging it to a group takes the one you dragged. *Seen in an emulated Mac.*
- Fixed: **Font Book:** Remove and Turn Off are done to the font they name, also when another one is just being added. *Seen in an emulated Mac.*
- Fixed: **Activity Monitor:** Quit Process right after a search is for the process that was found. *Seen in an emulated Mac.*
- Fixed: **Podcasts:** Play Later, Download and Played right after a search are for an episode that was found. *Seen in an emulated Mac.*
- Fixed: **Music:** Remove from Playlist, Play Later and Song Info right after a search are for the song that was found. *Seen in an emulated Mac.*
- Fixed: **Files:** The desktop answers clicks while a window of Files waits for an answer, such as Go to Folder. *Seen in an emulated Mac.*
- Fixed: **Files:** A new extension for a name on the Desktop is asked about once, not twice. *Seen in an emulated Mac.*
- New: **Files:** The startup disk is called G4 Linux. *Seen in an emulated Mac.*
- Fixed: **Dock:** Quit in a program's menu never reaches a program that has taken its place. *Seen in an emulated Mac.*
- New: **Software Update:** It says how large an update is before it begins. *Seen in an emulated Mac.*
- Faster: **Software Update:** From the next update on, 0.25 MB of settings are fetched instead of 55 MB. *Seen in an emulated Mac.*
- Fixed: **Software Update:** "Finishing…" once the last program is in, not that program's name for minutes more. *Seen in an emulated Mac.*
- Fixed: **Menus:** A menu that gets more entries while it's open grows with them. *Seen in an emulated Mac.*
- Fixed: **Launchpad:** Opened from the Dock, it's whole at once. *Seen in an emulated Mac.*
- Fixed: **Programs:** One that's open already comes to the front when it's opened again. *Seen in an emulated Mac.*
- Fixed: **Programs:** Words that can be copied aren't all selected as soon as a window opens. *Seen in an emulated Mac.*
- Fixed: **Password question:** The menu bar names the program that asks. *Seen in an emulated Mac.*
- New: **Start-up menu:** Safe graphics stays, if you installed with it, and with a GeForce 4 MX after a minute's use. *Seen in an emulated Mac.*
- New: **System Information:** It shows the cache of processor cards whose firmware doesn't name its size. *Seen in an emulated Mac.*
- New: **System Information:** It shows how many processors are in use. *Seen in an emulated Mac.*
- Fixed: **Login window:** It offers no Sleep on a Mac that can't sleep. *Seen in an emulated Mac.*
- Fixed: **Setup Assistant:** Without a Wi-Fi card, the page that says so comes once, not twice. *Seen in an emulated Mac.*
- Faster: **Shutdown:** The compressed swap is left alone, whatever order the services stop in. *Seen in an emulated Mac.*
- New: **Rage 128:** Its own driver, to try, draws films at large screen sizes too. *Seen in an emulated Mac.*
- New: **Help:** A report says how large the disks are, what a GeForce's firmware knows, and which processor does what. *Seen in an emulated Mac.*

## Update 13

- Fixed: **Calendar:** While a search's results are shown, Delete and Edit Event are for the highlighted result, not for an event hidden behind them.
- Fixed: **Calendar:** Letters typed right after New Event all go into its name.
- Fixed: **Mail:** After a search, Delete, Junk, Archive, Flag and Move take the message that was found, not the one chosen before.
- Fixed: **Mail:** Reply and Forward are for the message you searched for, not for the one that was open before.
- Fixed: **Mail:** In a conversation, Delete during a search takes only the message that was found.
- Fixed: **Mail:** A search typed and left at once for another mailbox no longer hides messages there.
- Fixed: **Notes:** Delete Note, Print or a style right after a search is for the note you searched for, and so are the letters you type.
- Fixed: **Reminders:** Delete, Flag and Mark as Completed right after a search aren't done to the reminder chosen before it.
- Fixed: **Reminders:** What you type into a new reminder right after a search isn't lost.
- Fixed: **Files:** After a search, Move to Trash, Rename, Copy and Open take what was found, not what was chosen before.
- Fixed: **Files:** A search typed and left at once for another folder no longer hides files there.
- Fixed: **Contacts:** Edit, Delete, Print and Export right after a search are for the person you searched for.
- Fixed: **Contacts:** A search while you're changing a card doesn't lose what you type next.
- Fixed: **Contacts:** Choosing a picture for a card right after a search doesn't end the program.
- Fixed: **Passwords:** Delete, Copy, Change and Show are for the password that was found, never for one that nobody chose.
- Fixed: **Photos:** Delete, Rotate, Print and Share right after a search are for the photos that were found.
- Fixed: **Photos:** A delete that's being asked about takes exactly those photos, also while many new pictures come in.
- Fixed: **Voice Memos:** Delete, Rename and Trim are only for a recording in the list, and after a delete the next one there is shown.
- Fixed: **App Store:** Get, Remove and Open are always for the program whose page is open, also once a newer list has been loaded.
- Fixed: **App Store:** XBoard can be installed; something it needs had been missing.
- Fixed: **System Settings:** Delete Printer deletes the printer it asked about, however long the question is on the screen.
- Fixed: **Files:** Empty Trash erases what was in the Trash when it asked, not what came later or with another disk.
- Fixed: **Files:** Delete Immediately leaves a file alone if another one has taken its place while it asked.
- Fixed: **Files:** Renaming on the Desktop and opening many items are for the files you chose, also when others change meanwhile.
- Fixed: **Books:** A book's menu stays open and works while another book is copied in.
- Fixed: **Music:** Get Album Info writes only to the songs it has shown you, also when songs change while it asks.
- Fixed: **Music:** Changing a song's info no longer fails when Music happens to be reading the library.
- Fixed: **Dock:** Quit in a program's menu never goes to another program, also when its last window closes meanwhile.
- Fixed: **Menu bar:** With two programs of the same name, Quit goes to the one in front.
- New: **Browser:** 144 more certificate authorities that some servers forget to send, so more websites open.

## Update 12

- Faster: **Login:** The desktop comes first and everything that can wait after it: the menu bar and the Dock are there after 0.87 seconds, not 1.75.
- Faster: **Menu bar:** The Programs menu is filled when you open it, not while the desktop starts.
- Faster: **Dock:** Each icon is made once, straight from its own picture, not from one that was already made smaller.
- Faster: **Dock:** The glass behind it is blurred by AltiVec, straight from the wallpaper: 0.022 seconds each time, not 0.171.
- Faster: **Notes:** With 600 notes, the window is there after 1.2 seconds, not 5.3, and a search is done after 1, not 2.6.
- Faster: **Contacts:** With 700 people, the window is there after 1.1 seconds, not 3.3.
- Faster: **Notes, Contacts:** Scrolling a long list passes over the rows that aren't in sight: 100 pictures in 1.75 seconds, not 2.23, in Notes.
- Faster: **Notes:** A letter typed in the middle of a 400-character paragraph is on the screen after 0.022 seconds, not 0.050.
- Faster: **Programs:** A theme's rules come ready-made instead of being read anew: every program's first picture comes about 0.05 seconds sooner.
- Faster: **Programs:** What's in the rows of a list shares its looks, as the rows themselves do.
- Faster: **Programs:** Of a set of icons, only the folders that are really there are looked through.
- Faster: **Programs:** A window's icon in all its sizes is made after the window's first picture, not before it.
- Faster: **Programs:** A text field that hides nothing no longer tries out four kinds of dot for passwords.
- Faster: **Programs:** A font is found with less work.
- Faster: **Programs:** The average width of a font's letters is measured only when somebody asks for it.
- Faster: **Programs:** A PNG picture is recognised by its first bytes, without a list of all kinds of files.
- Faster: **Programs:** Seven libraries that most of them use no longer look up their own functions by name.
- Faster: **Secure connections:** Checking a website's signature of the usual kind takes 6.6 thousandths of a second, not 7.4, a stronger one 15.0, not 17.1.
- Faster: **Pictures:** Those that are made smaller in the best quality go through AltiVec, too, and take less than half the time.
- Faster: **Screen:** Without a driver for the graphics chip, as with a Rage 128, what changes in a window reaches the screen up to 1.6 times as fast.
- Faster: **Browser:** Tabs behind load one after another: with eight pages opened at once, a program opens after 1.2 seconds meanwhile, not 6.6.
- Faster: **Browser, Mail:** They no longer set up OpenGL, which their pages never use. *Seen in an emulated Mac.*
- Faster: **Browser:** A news page shows its first text and pictures after 4.6 seconds, not 5.5, and is complete after 5.6, not 6.6. Many of the steps below add up to that.
- Faster: **Browser, Mail:** Of the 70 to 100 libraries they need, those with the most names are looked through first: the Browser and each page's process start 0.035 seconds sooner.
- Faster: **Browser:** A page's text, scripts and values are read many characters at a time.
- Faster: **Browser:** Fewer style rules are tried for every element of a page.
- Faster: **Browser:** A web font that arrives restyles only the text it's for, not the whole page.
- Faster: **Browser:** The same question about a font is asked once, not again for each language on the page.
- Faster: **Browser:** Letters that stand alone skip the search for combined ones.
- Faster: **Browser:** Words with letter or word spacing are measured once, not each time anew.
- Faster: **Browser:** Pictures with the same colour profile share one conversion, and those that are sRGB already aren't converted.
- Faster: **Browser:** Where a page offers a picture in several forms, the Browser passes over AVIF, which takes a G4 about 13 times a JPEG's work.
- Faster: **Browser:** The list that blocks ads and trackers looks at an address in 0.05 thousandths of a second, not 0.22.
- Faster: **Browser:** A page no longer has a helper of its own to speak with the desktop. Remote controls for players no longer see a film in a page.
- Faster: **JavaScript:** The interpreter does more by itself: 33 test programs take 11 % less time in all, and four of them 1 to 2 % longer.
- Faster: **JavaScript:** With one processor, clearing out 133 MB of objects takes 1.2 seconds, not 2.1.
- Faster: **Programs:** The first number written in somebody's language takes 0.025 seconds, not 0.105.
- Faster: **Browser:** Typing repaints a line from the changed word on, not the whole line. *Seen in an emulated Mac.*
- Faster: **Kernel:** With one processor, the desktop is there 27.9 seconds after the kernel begins, not 32.6. With a disc in the drive, it's 28.1, not 33.5.
- Faster: **Kernel:** A page of memory that two programs shared, and one now changes, is copied in 14.2 millionths of a second, not 15.7, on the later G4s: 7447, 7448, 7457 and later 7455.
- Faster: **Energy Saver:** With "Automatic", full speed also comes at once for work that begins without a key or a click, such as a page that goes on loading.
- New: **Software Update:** It has its own line in the G4 menu, with the number of updates that are waiting.
- New: **Browser:** When memory gets short, tabs that nobody has looked at for a while go to sleep, and load again when they're clicked. *Seen in an emulated Mac.*
- New: **Screen:** On battery, its light goes down to about a quarter after two minutes at rest, and comes back at the first touch. Not during a film with sound.
- New: **Kernel:** A Mac with one processor can start from a FireWire disk. An owner's Power Mac G4 does, with a trial kernel.
- New: **Kernel:** At the start, it waits for a disk that takes long to answer. *Seen in an emulated Mac.*
- Fixed: **Browser:** Websites that leave out one of their certificates open, such as Macintosh Garden.
- Fixed: **Browser:** Words beside Chinese or Japanese characters, and text without kerning, have their own width. *Seen in an emulated Mac.*
- Fixed: **Browser:** When a script replaces a page's style, the page hears of it once, when the new one is there. *Seen in an emulated Mac.*
- Fixed: **Browser:** A page's own Print button uses the same settings as the menu's Print, and a PDF gets the page's name. *Seen in an emulated Mac.*
- Fixed: **Browser:** After a link from Mail or a page from Files, the space bar and Page Down scroll the page at once, without a click on it first.
- Fixed: **Browser, Videos:** The screen stays on during a film with sound, however it's drawn, and goes to sleep as usual once it's paused.
- Fixed: **Screen:** On a Power Mac G4 or Cube with a Rage 128 and a monitor on VGA, the desktop comes up in the size the monitor asks for.
- Fixed: **Screen:** On PowerBooks with a light sensor, it no longer goes dark for a moment as the Mac starts. *Seen in an emulated Mac.*
- Fixed: **Screen:** A brightness key that wakes the screen no longer leaves it nearly dark. *Seen in an emulated Mac.*
- Fixed: **Login:** After an automatic login, the start picture stays until the desktop is there, without a blue screen in between. *Seen in an emulated Mac.*
- Fixed: **Login:** Files, Calendar, Today, the sticky notes and the lock screen show their text as full as every other program.
- Fixed: **Programs:** Labels and fields in Hindi, and in other scripts whose letters come from a second font, are no longer too narrow.
- Fixed: **Terminal:** After text has come in a tab behind, the scroll bar stands in the right place when you go to that tab.
- Fixed: **Window switcher:** A program that gives its own icon a moment late, or a better one later, is shown with it.
- Fixed: **Disks:** A drive that needs up to 35 seconds to answer after a start or sleep gets them. No Mac with such a drive has tried it yet.
- Fixed: **Trackpad:** On the PowerBooks and iBooks of 2005, a sensor that has drifted is no longer taken for a finger. None has tried it yet.
- Safer: **Browser:** A page that fills all the memory until nothing answers is ended, with a word in its place, before the whole Mac stands still. *Seen in an emulated Mac.*
- Safer: **Lock screen:** Before the Mac sleeps, it makes sure that everybody who's logged in has their lock screen in front. *Seen in an emulated Mac.*
- Safer: **Lock screen:** While the Mac is locked, no window behind it gets the keyboard, not even if the lock screen's program had to start again.

**What it costs:** scrolling through a whole list of 600 notes, a window's height at a time and right after Notes opens, takes 8.9 seconds instead of 5.2. Opening and scrolling together take 10.0 instead of 10.5. The End key still gets there in under a tenth of a second.

**A Mac with two processors** keeps its kernel for now: the new one hasn't been tried on one yet. If you have such a Mac and would like to, tell us in Help Improve G4 Linux.

## Update 11

- Fixed: **Screen:** On aluminium PowerBooks with a 15- or 17-inch screen, the light sensor no longer makes the screen so dark that it looks black after logging in.
- Fixed: **Screen:** On PowerBooks and iBooks with a Radeon chip, the screen no longer goes black on battery after a minute without a key, even during a film.

## Update 10

- Faster: **Browser:** A page's display gets its turn while messages are still waiting: a newspaper's front page shows its contents after 5.6 seconds, not 10.5, a long article after 3.8, not 4.6.
- Faster: **Browser:** A video's controls are built after the page's first picture: such a page shows its contents after 1 second, not 1.9.
- Faster: **Browser:** A step of scrolling no longer lays out the page again: a newspaper's front page takes 0.1 seconds a step, not 0.27.
- Faster: **Browser:** A letter in a long text field is on the screen after 0.05 seconds, not 0.09, in a formatted one after 0.08, not 0.15.
- Faster: **Start:** The Mac no longer waits twice for random numbers that were on its disk all along: about 8 seconds less.
- Faster: **Start:** The login screen and the desktop come before the services they don't need: with the step before, the desktop begins after 26 seconds, not 41.
- Faster: **Secure connections:** The web's most common encryption, AES, is undone with AltiVec: 48 MB a second, not 8.6, and its stronger kind 40, not 8.
- Faster: **Secure connections:** ChaCha20, which most websites use with a G4, goes through AltiVec as well: 62 MB a second, not 36.
- Faster: **Programs:** GTK is built without its own developers' checks: Notes, Mail and Text open about a tenth sooner, Files and System Settings a twentieth.
- Faster: **Programs:** A new window is told at once that it's in front, so none works out its look twice, as 22 of 48 did, for up to 125 thousandths of a second.
- Faster: **Terminal:** The window comes first and the shell after it: it's there after 0.7 seconds, not 1.3, and a second one after 0.15, not 0.31.
- Faster: **Terminal:** The greeting keeps the answers that only change with an update: in a second window you can type after 0.6 seconds, not 1.0.
- Faster: **Terminal:** A letter you type has only its own row drawn again: on the screen after 8 thousandths of a second, not 40.
- Faster: **Files, Photos:** The small pictures of progressive JPEGs, a kind many websites use, are made about five times as fast.
- Faster: **Files, Photos:** A large photo's small picture is ready after 0.19 seconds, not 0.30 in Files and 0.35 in Photos, with the next three steps.
- Faster: **Photos in JPEG:** A look into a table passes several of a large photo's codes at once.
- Faster: **Photos:** A photo is read in pieces of 64 KB, not 4.
- Faster: **Files, Photos, Pictures, Videos, Dock:** Small pictures are kept with less compression, which takes a third to half of the time.
- Faster: **Pictures:** One that's shown smaller than it is goes through AltiVec: three to four times as fast. The Dock's growing icons are drawn that way too.
- Faster: **PNG pictures:** AltiVec undoes their filters: a photograph is read a fifth faster.
- Faster: **Contacts:** It no longer makes its list twice when it starts, which counts most with many people. *Seen in an emulated Mac.*
- New: **Force Quit:** If the menu bar and the Dock ever hang, they're in the list and start again by themselves. *Seen in an emulated Mac.*
- New: **Help:** For the PowerBooks and iBooks of 2005, a help session can now record how the trackpad sees a finger, and nothing that's typed. *Seen in an emulated Mac.*
- Fixed: **Browser:** A page you've visited comes from a sleeping hard disk again, not from the network: 5.2 seconds, not 9.7, with 68 photos. The disk's sleep was played.
- Fixed: **Browser:** Without a network at that moment, such a page didn't come at all. Now it does.
- Fixed: **Browser:** A page made of frames no longer stops when its script adds rows or columns.
- Fixed: **Browser:** A page with text in columns whose lines are cut off with "…" no longer stops.
- Fixed: **Browser:** What's in a table's cell no longer slips out of its row after something in the row has changed.
- Fixed: **Browser:** A box that a page puts at a fixed place stays there when text appears before it.
- Fixed: **Browser:** A shadow or blur on text in several columns no longer makes a part of the text disappear.
- Fixed: **Browser:** On a Mac with two processors, blurred pictures no longer have strips that are one line too high. *Seen in an emulated Mac.*
- Fixed: **Browser:** A page can be saved as a PDF again, named after its title. *Seen in an emulated Mac.*
- Fixed: **Printing:** A very long name or subject no longer stops Print to File in Calendar, Contacts, Mail, Notes, Photos, Pictures and Text.
- Fixed: **Letters:** They keep their edges when only a part of a window is drawn again, in every program. That was still open in update 9.
- Fixed: **Letters:** The first and the last one of a label keep their coloured edges too.
- Fixed: **Pictures:** The name under the first small picture stands in its place at once. *Seen in an emulated Mac.*
- Fixed: **Menu bar and Dock:** Closing a window that doesn't answer a second time no longer makes both disappear for a moment. *Seen in an emulated Mac.*
- Fixed: **Terminal:** A program in a zoomed window is told the window's true size from the start.
- Fixed: **Mail:** If the part that shows a letter with pictures has ended, you see the letter's text, not an empty place. *Seen in an emulated Mac.*
- Fixed: **Today:** The weather comes as soon as the network does. After a start it could stay empty for five minutes. *Seen in an emulated Mac.*
- Fixed: **Wi-Fi:** If you've turned its service off, the menu bar no longer starts it again.
- Fixed: **Programs:** After an unlucky moment during the installation, each one started a little slower than it had to. The update finds that and mends it. *Seen in an emulated Mac.*
- Fixed: **FireWire:** A Mac whose system is on a FireWire disk no longer starts a kernel that can't read it. *Seen in an emulated Mac.*
- Safer: **Secure connections:** Browser, Calendar, Contacts, Music, Podcasts and others refuse a certificate that was given out for another use, such as signing mail.
- Safer: **Secure connections:** A server can no longer make a program use more and more memory, and a session is only resumed with the certificate it began with.
- Safer: **Secure connections:** AES takes the same time whatever the key is, so its time gives nothing away about it.
- Safer: **Browser:** A page that brings a broken font no longer ends: only the letter is missing. *Seen in an emulated Mac.*
- Safer: **Printing:** Letters are checked more strictly when something is printed or saved as a PDF. *Seen in an emulated Mac.*
- Safer: **Memory:** When all of it is used, a web page is closed, not the program with your work in it. The page's place says so. *Seen in an emulated Mac.*
- Safer: **Firewall:** It's up before the Mac joins a Wi-Fi, not a moment after.
- Safer: **Lock screen:** A window that opens while the Mac is locked can't be seen any more. Without the effects it could show for an instant.
- Safer: **Lock screen:** Closing the lid locks the Mac even while you're being logged in, if you've asked for that. *Seen in an emulated Mac.*
- Safer: **Lock screen:** If the program that shows it ever hangs, the Mac stays locked and the password still opens it.

**What it costs:** the first Terminal window after an update takes a little longer until you can type, because the greeting's answers are asked for anew. Wi-Fi comes about 6 seconds later in a start. In the Browser, a letter in a simple editor without scripts takes 3 to 7 % more of the processor, and a video's controls are complete 0.15 seconds later than before.

**On again:** the Browser's own way of scrolling, which update 9 had switched off, now that no letter loses its tips.

**Still open:** a page that fills a Mac with 512 MB still makes it slow for minutes before it's closed.

## Update 9

- Faster: **Browser:** Small style sheets that arrive late restyle only what they're about; with the next two steps, a long Wikipedia article loads in 8.9 seconds, not 14.3.
- Faster: **Browser:** It no longer works out the look of ornaments that a page leaves empty, which nobody could ever see.
- Faster: **Browser:** Text in a page's drawings no longer has the whole page styled and laid out a second time.
- Faster: **Browser:** Animations that nobody can see no longer keep the processor busy: a saved newspaper page with 46 moving placeholders took 94 % of it, now 0.2 to 0.3 %.
- Faster: **Browser:** Spinners and shimmering placeholders take less work for each picture: the page's rules aren't all searched again.
- Faster: **Browser:** It no longer asks for AVIF pictures, by far the most work to unpack, so websites that offer a choice send WebP or JPEG. *Seen in an emulated Mac.*
- Faster: **Browser:** Keeping a page's scripts for the next visit takes less work, above all when they're large. *Seen in an emulated Mac.*
- Faster: **Disk:** While something large is being written, a program that needs a little waits 16 thousandths of a second on average, not 24, measured with an SSD.
- Faster: **Notes:** A letter you type has only its line drawn again: with 200 lines, 17 to 30 thousandths of a second of processor time, not about 100.
- Faster: **Browser:** Scripts take a shortcut: at its slower steps, the engine finds its place in a script with one subtraction, not three calls. *Seen in an emulated Mac.*
- New: **Benchmark:** After each whole test, it asks whether you'd like to send the figures to G4 Linux, and can show you all that would go out.
- New: **Benchmark:** A result also notes which update was installed, so you can tell later what was measured.
- Fixed: **Browser:** WebP pictures with see-through parts no longer stay blank, or too dark, when they arrive slowly. *Seen in an emulated Mac.*
- Fixed: **Browser:** Text on some pages no longer disappears for good when a script or the pointer changes something around it. *Seen in an emulated Mac.*
- Fixed: **Browser:** After a page has crashed, the window shows the notice about it, and no longer the dead page. *Seen in an emulated Mac.*
- Fixed: **Browser:** Gaps between blocks are no longer left out or counted twice, which put the rest of some pages too high or too low. *Seen in an emulated Mac.*
- Fixed: **Trackpads of the PowerBooks and iBooks of 2005:** Slow fingers and taps count almost anywhere on the pad, and no longer only near its top. *Seen in an emulated Mac.*

**What it costs:** writing something large takes about 4 % longer. On those trackpads, a wide palm resting low can now make the pointer tremble a little, and the lowest seventh still leaves out taps and slow fingers.

**Changed back:** the Browser's new engine can scroll a page without laying out again what's fixed to the window. That left the tips of some letters missing, so we switched it off before the update went out. The Browser and Mail scroll such pages as they did before.

**Still open:** at the edge of some letters, a column one pixel wide can be missing until that part of the page is painted again. That was so before this update as well.

## Update 8

- Faster: **Browser:** Some large pages are no longer read thousands of times over for Reader: one of 700 KB shows its first picture after 4.9 seconds, not 7.4.
- Faster: **WebP pictures:** They're decoded with AltiVec: photos 47 % faster, pictures with see-through parts 44 %, and lossless ones 18 %.
- Faster: **Secure connections:** The list of certificate authorities is read once, not twice; with the next step, a program's first connection is ready after 0.13 seconds, not 0.20.
- Faster: **Secure connections:** Five libraries for encryption find their own functions at once, where a program's other libraries used to be searched for each one first.
- Faster: **Secure connections:** Programs ask first for the encryption that suits a G4, about a fifth of the work for each byte; the website decides.
- Faster: **Text:** The first letter of each font in a program takes half the time.
- Faster: **Windows:** One that a program hides and shows again is drawn once, not twice, and is back after 0.50 seconds, not 0.59.
- Faster: **Menus:** One that opens over a list no longer has the list drawn twice: 148 thousandths of a second of processor time, not 329.
- Faster: **Files:** Each step of resizing its window draws the window once, not twice. *Seen in an emulated Mac.*
- Faster: **Font Book:** Each step of resizing its window draws the samples once, not twice. *Seen in an emulated Mac.*
- Faster: **Scrolling, with 768 MB of memory or more:** The screen's program uses the same memory again for each picture; with the next step, icons scroll about a tenth faster.
- Faster: **Scrolling, with NVIDIA graphics:** The driver uses the same buffers again; with the step above, a whole window is drawn in 28 thousandths of a second, not 35.
- Faster: **After a click or a key:** If there's work to do, the processor is at full speed after 0.15 seconds, not after about one second.
- Faster: **Dock:** With the effects on, it sends the graphics chip less for each picture as it magnifies. *Seen in an emulated Mac.*
- New: **Help Improve G4 Linux:** Its report names the Mac's screen, by type, size and resolution, without a serial number.
- Fixed: **Help Improve G4 Linux:** Its report finds the fan controller, the temperature sensors and the keyboard light's controller, where it used to say that there were none.
- Fixed: **Software Update:** If you've changed the encryption settings yourself, your files stay as they are, and no question is left over about them. *Seen in an emulated Mac.*
- Safer: **Secure connections:** GnuTLS 3.8.14 mends three faults that could end a program when memory ran out; we don't know of any attack.

**What it costs:** the new GnuTLS is stricter about certificates. Of 77 websites that we tried because this could concern them, one no longer opens. And where scrolling uses the same memory again, the screen's program keeps some 20 MB more of it.

## Update 7

- Safer: **Browser:** A different website can no longer get at a page that the Browser had kept on the disk, even one you had signed in to see. *Seen in an emulated Mac.*

**What it costs:** the copies kept until then were thrown away once, so most websites took a little longer the first time after the update.

## Update 6

- Safer: **Browser:** A specially made link that you drag onto another page can no longer run its script there. *Seen in an emulated Mac.*
- Safer: **Browser and Mail:** Files from the disk and windows opened by another site no longer send a site's cookies along; no letter's pictures keep any for the next. *Seen in an emulated Mac.*
- Safer: **Browser:** Keys for encryption that aren't valid are no longer accepted from web pages. *Seen in an emulated Mac.*
- Safer: **Browser:** When memory runs out while a script replaces text, it gets an error, and no longer a wrong text. *Seen in an emulated Mac.*
- Safer: **Browser:** The scripts it remembers are kept apart for each website, so that no site can find out from them where else you've been. *Seen in an emulated Mac.*
- Fixed: **Browser:** Scripts that search a text with emoji in it no longer miss a match or find a wrong one. *Seen in an emulated Mac.*
- Fixed: **Browser:** A search pattern that was used on plain text first no longer misses a match in a text in another alphabet. *Seen in an emulated Mac.*
- Fixed: **Browser:** A part of a search pattern that had no share in the match no longer claims to have found something. *Seen in an emulated Mac.*
- Fixed: **Browser:** A script that looks for one of several words at the start of a line gets the right one. *Seen in an emulated Mac.*
- Fixed: **Browser:** A search pattern with tens of thousands of nested groups gives the page an error, and no longer ends it. *Seen in an emulated Mac.*

**What it costs:** a web page saved on your disk no longer shows what needs a login elsewhere.

## Update 5

- New: **ATI Rage 128 graphics:** A driver with which the chip itself moves and scrolls windows, as a trial that you start yourself in Terminal. *Seen in an emulated Mac.*
- Fixed: **PowerBook G3 of 2000 with a G4 upgrade:** The installer, the Setup Assistant and Help know its name, and that it's a laptop.

**What it costs:** with that driver, text may be drawn a good deal more slowly.

## Update 4

- New: **Help Improve G4 Linux:** You choose how long a help session may last: 4, 8, 12, 24 or 48 hours.
- New: **Help Improve G4 Linux:** Alt+S starts a help session from the keyboard.

## Update 3

- New: **Help Improve G4 Linux:** If the menu bar and the Dock have stopped, its report says when and how.
- Fixed: **Browser:** A right-click on a web page opens its menu, where it used to end the Browser, on every computer.
- Fixed: **Menu bar and Dock:** They're always started again; after stopping several times in a row, they used to stay away until you logged in again.
- Fixed: **Building your own programs:** `-static` works again, as the C library's static files are back.

All three faults were found in reports sent with Help Improve G4 Linux. Thank you!

## Update 2

- New: **Help Improve G4 Linux:** A page called Take Part says what helps G4 Linux most right now.
- New: **Help Improve G4 Linux:** You can send us an idea in a few lines, without an account.
- New: **Help Improve G4 Linux:** A list shows what's being looked at, what's being built and what's done, and you can say which you'd like too.
- Fixed: **Software Update:** A service that you switched off, printing for instance, stays off after an update.

## Update 1

- Faster: **Browser:** Scrolling a long encyclopedia page in big steps takes 63 thousandths of a second a step, not 99.
- Faster: **Effects:** What a window hides, the wallpaper included, isn't drawn beneath it: with one window open, the whole screen takes 26 thousandths of a second, not 33.
- Faster: **Start-up screen, with GeForce graphics:** Each step sends the display only what changed, about 60 KB, not nearly a megabyte; the shutdown screen sends less too.
- Fixed: **Menu bar:** It no longer shows half of one program's name and half of another's while a window opens, closes or goes into the Dock.
- Fixed: **Start-up:** Esc brings up the text at any moment, not only in the first seconds. *Seen in an emulated Mac.*
- Fixed: **Help Improve G4 Linux:** A help session carries on after an answer that got lost or broken on the way.
- Fixed: **Help Improve G4 Linux:** From this version on, a help session carries on through an update too.
- Fixed: **Help Improve G4 Linux:** If the website's address looks wrong, it says so in plain words.
- Fixed: **Help Improve G4 Linux:** It says that a report was sent only when it has arrived.
- Fixed: **Browser:** In Dark, the chosen tab's name can be read.
- Fixed: **Videos:** There are no black corners behind the controls any more.
- Fixed: **Software Update:** Your own changes to the settings files of the firewall, sudo, Wi-Fi, Bluetooth, memory and keyboard light stay, where each update used to undo them.
- Fixed: **Software Update:** No question is left over about settings files that G4 Linux looks after itself.
- Fixed: **Software Update:** When it's done, it says 27, not 2027.
- Fixed: **Wallpapers:** Tōtaranui and Tokangawhā are spelled as they should be, in Settings and in the Wallpaper menu.
- Safer: **Help Improve G4 Linux:** It talks only to the address it was given, and no longer lets a website send it on to another.

## G4 Linux 27

Release 27 is a whole new system, set here beside the release before it, 2026.12.5. A new program has one line, and a few more for what it can do. What was only broken while we worked on 27 isn't counted, since nobody ever had it.

Where an update has changed something again, it stands here as it is today, or up there with that update. *Seen in an emulated Mac* means here that the gain or the cure had only been seen there when 27 came out.

### Browser

- Faster: JavaScript runs on an interpreter written for the G4; with the next step, the SunSpider test takes 5.3 seconds, not 6.5.
- Faster: Searching text for patterns, as scripts often do, runs as the G4's own code: one test takes 88 thousandths of a second, not 1,158.
- Faster: The engine looks up a script's next step earlier; with the next three steps, scripts run 1.2 times as fast, over 33 tests of the engine alone.
- Faster: Numbers with a fraction are loaded in one step, not in two halves that the processor had to wait for.
- Faster: Storing something into a list skips an address that's hardly ever needed.
- Faster: The engine remembers where it has just found something, and doesn't work it out again.
- Faster: The engine no longer keeps notes that only help on other processors: 5 to 13 % fewer instructions in seven tests. *Seen in an emulated Mac.*
- Faster: The engine finds its own functions at once, so each page's process starts with less work. *Seen in an emulated Mac.*
- Faster: Calling a function in a script takes fewer steps. *Seen in an emulated Mac.*
- Faster: Large scripts are kept on the disk, ready to run: the 30 biggest of a news site load in 2 seconds, not 10. *Seen in an emulated Mac.*
- Faster: Scrolling moves the part of the page that stays in view, and draws only the new strip.
- Faster: While a page moves, its pictures are drawn in a simpler way; as soon as it stops, they're sharp again.
- Faster: A scroll step redraws only the part of the scroll bar that moves, which takes 11 to 13 % off each picture of the page.
- Faster: The window no longer moves its own copy of the page, 2.2 MB, at every scroll step. *Seen in an emulated Mac.*
- Faster: The shadows round a page's boxes are drawn once and kept, not blurred again for every picture. *Seen in an emulated Mac.*
- Faster: Pictures that a page paints itself are converted a dot at a time, not a colour at a time. *Seen in an emulated Mac.*
- Faster: A page's first drawing (SVG) no longer starts everything for films and sound. The whole page had to wait for that.
- Faster: Photos are unpacked at the size they're shown in, and kept so, not at their full size.
- Faster: Its blocker of ads and trackers is stronger: 54 % fewer requests over six real pages, counted on another kind of computer.
- Faster: Its window is there after 1.9 seconds, not 2.6.
- Faster: A key typed in the address box takes 12.8 thousandths of a second, not 43.5.
- Faster: A start no longer writes your whole history to the disk again, and no longer waits for it.
- Faster: While a page loads, only what has changed in the toolbar is drawn, not the whole window laid out at every step.
- New: Reader shows only the article, without the rest of the page.
- New: Reader shows a recipe with its ingredients and its steps, where the page describes them.
- New: Open Link in Reader, in the right-click menu, goes straight to the article.
- New: You can turn the blocker off for one website that needs it.
- New: You can ask a website for its lighter version.
- Fixed: Closed while it was still starting, it could crash: 5 times in 14 tries. Now it ends well.
- Fixed: Some photos had the wrong colours, orange turned to red. Their colour profiles are read the right way round now.
- Fixed: Scripts that read the same data both as bytes and as numbers got nonsense. They get the right numbers now.
- Fixed: Pages that make their own sound with a script hand over the right numbers too.
- Fixed: How much memory a page may take goes by how much there is; it was 400 MB on every computer.
- Safer: Its engine has dozens of security fixes from newer versions.

### Mail, Calendar and Contacts

- New: **Mail,** a new program, reads and sends your email, in conversations, and searches it.
- New: **Mail:** Without internet, what you send waits in the Outbox and goes when you're online.
- New: **Mail:** You can make, rename and delete mailboxes, and drag messages into them.
- New: **Mail:** Invitations can be answered in the message, and go into Calendar.
- New: **Mail:** A message's pictures are fetched from the internet only when you ask, since fetching them tells the sender that you've read it.
- New: **Calendar,** a new program: day, week, month and year, events that repeat, and alerts.
- New: **Calendar:** What you change can be undone, and redone.
- New: **Calendar and Contacts** work alone, or in step with a server that speaks CalDAV and CardDAV.
- New: **Contacts,** a new program: your address book, whose birthdays show in Calendar.

**Still open:** Outlook.com and Hotmail can't sign in to Mail yet, and neither can Google's calendars and contacts. Calendar and Contacts haven't been tried with an iCloud or Fastmail account.

### Files

- Faster: The list scrolls with less work: 150 clicks of the wheel over 2,000 files take 3.2 seconds of processor time, not 4.2.
- New: What you do can be undone, and redone.
- New: A folder can be merged with another of the same name, not only replace it.
- New: Tabs: several folders in one window.
- New: Tags in seven colours, and a place at the left for each.
- New: Gallery shows one large picture, with the others in a strip below.
- New: A pane at the side shows what a file looks like, and what's known about it.
- New: Recents lists the files that you've used last.
- New: Files can be grouped, by kind or by date for instance.
- New: Rotate Left turns a photo without opening it, and a JPEG without losing any quality.
- New: The files in your Desktop folder, and the disks you plug in, show on the desktop.
- New: Stacks tidy the desktop's files into piles by kind.
- New: Its settings have a window of their own.
- New: View Options sets how large the icons and their names are, for one window or for all.
- New: Compress makes a zip of what you've chosen.
- New: Send a file with Mail from the right-click menu.
- New: Write and draw on a picture or a PDF, straight from Files.
- New: Connect to Server opens folders on other computers, over SFTP, FTP or WebDAV.
- New: Go to Folder takes a path that you type, and offers the names that fit.
- New: The hidden half of old Mac files (the resource fork) stays with them when they're copied, renamed, moved or thrown away.
- New: Get Info shows an old Mac file's type, its creator and its hidden half.
- New: When you copy from an old Mac disk, it says once what the copies may lack, before you erase the disk.
- New: The list at the left has your favourite folders and every disk, with simple pictures.
- New: Its window can be made much narrower, so it fits half or a third of the screen.
- New: Clicked in the Dock while it's in front, it opens another window.
- New: WebP pictures show as small pictures too.
- Fixed: Open in New Window and other choices in the right-click menus did nothing. They work again.
- Fixed: Moving to another disk removes the original only once its whole copy is there and still matches.
- Fixed: A copy appears only when it's whole. One that was cut short no longer looks finished.
- Fixed: After Put Back, nothing of the file stays behind in the Trash, which could hide a later one of the same name.
- Fixed: If Replace can't be finished, the old file is put back where it was, not left in the Trash.
- Fixed: If part of a folder can't be read, on an old disk for instance, it says so. The copy used to look complete.
- Fixed: Closing the Get Info window of a folder could end Files, and whatever it was copying.
- Fixed: Closing a window in Columns just as you chose something could end Files.
- Fixed: A copy no longer waits for ever when the window with its question is closed. It stops.
- Fixed: Programs written in C++, Go, Rust, CSS, JavaScript or Python open in Text with a double-click, not in whatever came first.

### Music, sound and films

- Faster: **Films and sound:** The first in a new account starts after 0.23 seconds, not 3.1: a long list now comes ready made.
- New: **Music:** Playlists of your own.
- New: **Music:** Up Next shows what will play, and you can change it.
- New: **Music:** A song's details can be edited.
- New: **Music:** A visualiser: light that moves with the music, in the window or over the whole screen, with a calmer choice.
- New: **Videos,** a new program, plays films, DVDs and your screen recordings, and goes on where you stopped.
- New: **Videos:** The desktop's effects stand aside for a film: a DVD in a window takes 55 % of the processor.
- New: **Podcasts,** a new program, follows shows, keeps episodes on the disk, and plays them faster or slower.
- New: **Voice Memos,** a new program, records from the microphone, and plays, trims and names what you've recorded.
- New: **Voice Memos:** It makes quiet voices louder, since the built-in microphone hardly hears them.
- New: **Sound:** The built-in microphone is ready from the first start.
- Fixed: **Music:** Importing a second CD whose name nobody knows no longer writes over the first one's songs.
- Fixed: **Music:** Importing the same CD again brings only the songs that are missing.
- Fixed: **Music:** A CD with a very long name in Japanese, Chinese or Korean can be imported.
- Fixed: **Music:** How an import ended can be read, that the disk was full for instance. The message was gone at once.
- Fixed: **Music:** The arrow keys work on the page it opens with, without a click first.
- Fixed: **Music:** Its first window is never wider than the screen, however long your folder's name is.
- Fixed: **Music:** Told to quit while it's asking you something, it waits for the answer.
- Fixed: **Radio:** Closed while its stations are still arriving, it no longer crashes.
- Fixed: **Sound:** On desktop computers, the sockets for speakers and headphones are switched on at the first start.
- Fixed: **Sound:** A computer without a sound chip, such as the Cube, no longer loads anything for one.

### Photos and pictures

- New: **Photos,** a new program: your pictures by year, month and day, with favourites and albums.
- New: **Photos** brings in pictures from a camera, or from its card.
- New: **Photos:** What you delete waits in Recently Deleted, and can be put back until the Trash is emptied.
- New: **Pictures** opens PDFs too, with their contents at the side; you can search them and copy their words.
- New: **Pictures:** Draw, highlight, and put arrows, words and your signature on a picture or a PDF.
- New: **Pictures:** Crop a picture, change its size, turn it, and save it.
- New: **Pictures and Photos** show WebP pictures.
- New: **Camera,** a new program: photos and short videos with a webcam or a FireWire camera, with a countdown, a mirror and effects.
- New: **Scan,** a new program: pages into a PDF, or photos, from a scanner on your network that needs no driver.

**Still open:** Camera and Scan have only been tried with a stand-in for the camera and the scanner.

### Writing, reading and sums

- Faster: **Text** stays ready for five minutes after its last window closes, so it opens again in 0.6 seconds, not 0.94.
- New: **Text:** Documents with fonts, sizes, colours, lists and a ruler, saved as RTF.
- New: **Notes,** a new program: notes in folders, with checklists, tables and pictures.
- New: **Reminders,** a new program: lists in colour, with an alert when something's due. Each can repeat, and have smaller ones under it.
- New: **Stickies,** a new program: coloured notes that stay on the desktop, and come back when you log in.
- New: **Books,** a new program, reads EPUB books, keeps your PDFs beside them, and remembers your page.
- New: **Books:** Sepia and Night colours, bookmarks, and letters as large as you like.
- New: **Dictionary,** a new program: meanings, pronunciation and a thesaurus. Its English words are a free download of 9 MB.
- New: **Look Up**, in every program, shows what the word you've chosen means.
- New: **Calculator** is G4 Linux's own now, with a scientific side, one for programmers, and a paper tape.
- New: **Spelling** is checked as you write in Mail, Notes, Stickies, Reminders, Calendar and Contacts, and never changed by itself.
- New: **Spelling** goes by the English of where you live. New Zealand's has te reo Māori's words.
- Fixed: **Text:** Saving asks before it goes over what another program has changed in the file meanwhile.

### Tools

- New: **Lathe,** a new program, is for writing programs: whole folders, several cursors at once, building and running, and Git.
- New: **Passwords,** a new program, makes and keeps your passwords and secure notes, encrypted, and opens with the password you log in with.
- New: **Backups,** a new program: copies of your files on a USB or FireWire disk, made each day that it's connected.
- New: **Backups:** Go back to any day's copy, of one file or of everything.
- New: **Backups:** Restore an Earlier Version, in Files, shows the days on which a file was different.
- New: **Disk Utility,** a new program, checks, erases and divides disks, and says how a disk is wearing.
- New: **Disk Utility** makes and burns disc images, and reads a burned disc again to be sure of it.
- New: **Activity Monitor,** a new program: every program that's running, and how hard the processor, memory, disks and network work.
- New: **Activity Monitor** shows which programs use the G4's AltiVec unit, and how much.
- New: **Console,** a new program: what the system is saying, with a search. It opens, saves and copies logs.
- New: **Font Book,** a new program: see every font, install your own, and turn any of them off.
- New: **Benchmark,** a new program, times the processor, memory and disk, compares two results, and says when a difference isn't real.
- New: **Archive Utility,** a new program, opens and makes zip files, and opens tar, 7z, RAR and encrypted zips.
- New: **Archive Utility** opens old Mac archives itself: StuffIt, Compact Pro, BinHex, MacBinary and HFS disk images.
- New: **The Guide,** a new program: nineteen pages on the computer itself, and every program's Help menu opens it at the right one.
- Fixed: **Terminal:** The scroll bar keeps its colours in countries that write decimals with a comma.
- Fixed: **Terminal:** The greeting fits a new window. The ends of its longest lines were cut off.
- Fixed: **Terminal:** In the greeting, long names of models leave out their last details instead of being cut off.
- Fixed: **Terminal:** When G4 Linux runs from a disc, the greeting's first line comes too. *Seen in an emulated Mac.*

**Still open:** the copies that Backups makes aren't encrypted, and it hadn't been tried with a disk of its own. Burning a disc hadn't been tried for real either. Keep another copy of anything that matters.

### Windows and desktops

- New: Windows have a manager of G4 Linux's own, made to work with the menu bar, the Dock and the effects.
- New: Drag a window to a side for half the screen, or to a corner for a quarter.
- New: Keys put a window in a half, a third or a quarter of the screen, or in its middle.
- New: Two windows side by side share an edge: drag it, and both change.
- New: With one window in a half, your other windows are offered for the rest.
- New: ⌘ Tab goes between programs, and can quit or hide one on the way.
- New: ⌥⌘ Esc lists the programs, says which one isn't answering, and stops it.
- New: If a window won't close because its program is stuck, you're asked whether to stop the program.
- New: A window can fill the whole screen; the menu bar and the Dock slide in when you go to an edge.
- New: Desktops can be added and taken away.
- New: Some windows go without a title bar, with their three buttons beside the tools, which leaves more room.
- New: Showing the desktop works without the effects too.
- New: Showing the desktop leaves your Stickies where they are.
- New: With a second display, the menu bar and the Dock stay on the main one, and each has its own wallpaper. *Seen in an emulated Mac.*
- New: Unplug a display, and its windows come to the one that's left. *Seen in an emulated Mac.*
- Fixed: After a game has changed the screen's size, every window goes back to its place.
- Fixed: If the window manager has to start again, your windows stay as they were.

### Effects

- Faster: A window pours into the Dock, and out of it, at a steady 30 frames a second; the pace used to be uneven.
- Faster: Only what has changed on the screen is drawn again: 7 to 10 thousandths of a second for a picture, not 22.
- Faster: The cube turns back to a desktop full of large windows at 29 frames a second.
- Faster: Turned by hand, the cube draws only the sides that you see, and runs at 29 frames a second.
- Faster: Programs on other desktops needn't draw their windows anew when you come back.
- Faster: At rest, the effects never wake the processor.
- Faster: The effects leave 3 MB more of the graphics chip's memory free, and take less where there's little.
- Faster: A game that asks may draw straight to the screen: Chromium B.S.U. in a window takes 15 % of the processor, not 24.
- Faster: Every window at a glance runs at 30 frames a second: what stands still behind the windows is kept as two pictures.
- New: Frosted glass lies under the menus, the Dock and the panels.
- New: All Windows has a row of your desktops at the top. Drag a window to one to move it there.
- New: The effects turn themselves off if the graphics chip can't draw them right.
- New: They stay off where the screen is too large for the graphics chip, as two displays can be.
- Fixed: A window that's dragged is hardly ever torn now: in 8 of 321 pictures, against 215 of 310.
- Fixed: A new window shows once its program has drawn it. The wallpaper could be seen inside its frame, for over a second.
- Fixed: After some games, each picture took two seconds, because the graphics chip had stopped keeping time. The effects go by the clock then.

### Menu bar

- Faster: At rest, it wakes the processor less than once a second.
- New: The menus of G4 Linux's programs are in the menu bar.
- New: The menu with a program's name can hide it, hide the others, or quit it.
- New: The G4 menu has what you've used last, Force Quit and Lock Screen.
- New: Its keys: ⌃⌥M goes to the menus, and the arrows move between them.
- New: The clock can go by 24 hours, and its date and the battery's percentage can be left out.
- New: Bluetooth has its place there, with what's connected.
- New: A green camera shows while any program has a camera open, and which one it is.
- New: A small disk shows while a backup is being made, or when one needs looking at.
- New: Programs from the App Store show their own names.
- New: It grows with larger text.
- New: Its menus and questions name the computer that you have: About This iMac, for instance.
- New: The brightness keys show the level on the screen, as the volume keys do.
- Fixed: The item with the load and the temperature has room for its degree sign.
- Fixed: About This Mac names the graphics chip plainly; its line used to be cut off in the middle of a word.

### Dock

- Faster: As it grows under the pointer, each picture of it is drawn in 8.5 thousandths of a second.
- Faster: Its corners, dots and badges are kept as pictures too, so moving the pointer along it is less work.
- Faster: It asks each window for its details once: changing desktops four times takes 14 such questions, not 126.
- Faster: It always has the same width inside, so a program that opens or ends no longer makes it stutter.
- Faster: It stays at rest beside a window that's shown here from another computer. That kept the whole desktop busy.
- New: Documents and Downloads open in place, as a fan or a grid. Drop another folder on the Dock to add it.
- New: Two styles, Modern in light frosted glass and Classic, and how dark the glass is.
- New: A red number on an icon says that something waits, new mail for instance.
- New: Drop files on the Trash to throw them away, or a disk to eject it.
- New: It can be used from the keyboard: ⌃⌥D, then the arrows or a first letter.
- Fixed: Without the effects, icons that grow stand in front of your windows, no longer on squares of wallpaper.

### Launchpad, Search and Today

- New: **Launchpad** shows every program you have. Type a few letters to find one.
- New: **Launchpad:** Drop one icon on another to make a folder, and give it a name.
- New: **Launchpad** fades in and out at about 30 frames a second.
- New: **Search** (⌘ Space) finds programs, files and settings.
- New: **Search** does sums, and converts units.
- New: **Search** finds words in Dictionary, once its words are there.
- New: **Today** slides in from the right, with your events, your reminders, the weather and other cities' time.
- New: **Notices** come from G4 Linux itself, and Today keeps those of today and yesterday.
- New: **Do Not Disturb** holds notices back, and keeps them for later.
- New: **Hot Corners:** Push the pointer into a corner to see every window, Launchpad, Today or the desktop, or to lock the screen.
- New: **The Applications folder** has what you've installed, and lets go of what you've removed.

### The look

- New: **Light, Dark or Auto,** which changes at sunrise and sunset.
- New: **Eight accent colours** for buttons, switches and what's chosen.
- New: **Folders and the Trash** can take the accent colour, and so can the programs' icons.
- New: **Nine wallpapers:** photographs of Tasman, the region, and of other places named after Abel Tasman.
- New: **Icons** of G4 Linux's own.
- New: **A welcome film** at the first start, with "Welcome" in eighteen languages.
- New: **Programs that bring their own title bars** get the same three buttons as all the others.
- New: **In Dark,** other people's programs have icons that can be seen.
- Fixed: **Japanese** is written with Japanese shapes, and no longer with Chinese ones.
- Fixed: **Programs that ask for the system's own font** get the one that the desktop has.

### Opening programs and drawing

- Faster: **Opening programs:** They read the look's rules with much less work; with the next three steps, Calculator opens in 0.8 seconds, not 1.1.
- Faster: **Opening programs:** What a rule sets is read only once something needs it. Notes opens in 1.2 seconds with these four, not 1.5.
- Faster: **Opening programs:** Icons are looked for only where they can be: some 770 fewer questions to the disk for each program.
- Faster: **Opening programs:** Only the rules for fonts that are in use are read, not another 45 files each time.
- Faster: **Opening programs:** Small icons come ready drawn: 0.8 thousandths of a second for each, not 8 to 14.
- Faster: **Opening programs:** The look's rules are shorter, with only what's needed.
- Faster: **Scrolling:** Programs move what stays in view, and draw only the new strip: with the next step, icons take 41 thousandths of a second, not 102.
- Faster: **Scrolling:** What a program keeps ready is moved in place, without a second copy: a list takes 105 thousandths of a second, not 130.
- Faster: **Text, shadows and see-through pictures** are drawn 16 dots at a time with AltiVec: text from memory at 62.3 million dots a second, not 38.7.
- Faster: **Pictures drawn larger or smaller** come from memory nearly three times as fast.
- Faster: **Gradients** no longer need sums that a G4 has to do in many steps: 34 million dots a second, not 22.2.
- Faster: **Moving things about in memory** uses AltiVec: scrolling and copying a window there takes 23 % less time.

### Pictures of the screen, and screen savers

- New: ⇧⌘3 takes a picture of the screen, ⇧⌘4 of a part of it, or of one window.
- New: Hold Control as well, and the picture is ready to paste instead of being saved.
- New: ⇧⌘5 lets you choose what to take, after a few seconds if you like.
- New: The screen can be recorded, with the microphone and with rings where you click.
- New: Stop a recording in the menu bar. Its saving shows as it goes on.
- New: Four screen savers made for the G4's graphics chips: Aurora, Southern Cross, Glass G4, and your own photos.
- New: They run at 30 frames a second on a GeForce FX, and draw less by themselves where that's too much.

### Logging in and locking

- New: The login window shows your own wallpaper, blurred, and can be used from the keyboard.
- New: The lock screen looks the same, with the time, the battery and Wi-Fi. While it waits, it never wakes the processor.
- New: When something needs your password, the question says which program is asking.
- New: Logging in opens your saved passwords too. You aren't asked again.
- Fixed: **NVIDIA graphics:** The screen no longer goes dark for half a second or more as the desktop ends or starts again.
- Fixed: **The first 17-inch PowerBook:** Closing the lid locks the screen.

### System Settings

- New: All settings are in one window, with a search.
- New: A ? on every page opens that page's own help.
- New: Settings for everyone are behind a lock: it asks for the password once, and keeps it for a few minutes.
- New: Choose your picture, change your password, or have the computer log in by itself.
- New: **Displays:** Night Tint makes the colours warmer after dark.
- New: **Displays:** Two displays can be put in order by dragging them, or show the same. *Seen in an emulated Mac.*
- New: **Keyboard:** How fast a held key repeats, how fast the pointer goes, and which way a page scrolls.

### Accessibility

- New: Larger text, up to twice the size.
- New: A larger pointer, and more contrast.
- New: Reduce Motion: windows, the Dock and Launchpad change without moving.
- New: Zoom makes the whole screen larger, by keys that work on every keyboard, or by Control and scrolling.
- New: Sticky keys: press Command, then C, one after the other.
- New: The keypad can move the pointer.
- New: A clear ring shows which button or field the keyboard is on.
- New: Words on the accent colour can be read, whichever colour you choose.
- New: Buttons with only a picture have a name, ready for a screen reader.

**Still open:** there's no screen reader yet.

### Keyboards, trackpad and mouse

- New: Hold Control and click for a right click, with the trackpad or any mouse. It can be switched off.
- New: Command and a click add to what's chosen already.
- New: Command with X, C, V or A works in every program's text fields. It used to type the letter.
- New: On laptops with a British, French, German, Italian, Portuguese, Spanish or Swiss keyboard, the small Enter key types signs such as @ and €.
- New: Portuguese, Swiss German, Swiss French and Japanese keyboards.
- New: Taps click on the older trackpads too, those from before 2005.
- New: On those older trackpads, taps don't count while you type.
- Fixed: **Spanish keyboards** typed the signs of the U.S. one. Now they type what's printed.
- Fixed: **Italian keyboards** were an old typewriter's, with the digits behind Shift. Now they type what's printed.
- Fixed: **New Zealand keyboards** type macrons with the Option key: ā ē ī ō ū.
- Fixed: **Text screens:** French, German and British keyboards type the signs that are printed on them there too, so a password is the same everywhere.
- Fixed: **Desktop computers:** The Enter key by the digits is Enter again, and the right Command key is Command. They clicked the mouse's buttons.
- Fixed: **Laptops of 2005:** Typing keeps the trackpad still there too. The keyboard wasn't known as the laptop's own.

### Printing and Bluetooth

- New: **Printing** without drivers, to printers that speak IPP Everywhere, AirPrint or Mopria. Those on your network show up by themselves. *Seen in an emulated Mac.*
- New: **Printing** from Text, Notes, Photos, Pictures, Mail, Calendar, Contacts and the Browser. *Seen in an emulated Mac.*
- New: **Printing:** What you can print, you can also save as a PDF. *Seen in an emulated Mac.*
- New: **Bluetooth** headphones and speakers, whose volume follows the keys. *Seen in an emulated Mac.*
- New: **Bluetooth** keyboards and mice. *Seen in an emulated Mac.*
- New: **Bluetooth:** A phone's internet connection. *Seen in an emulated Mac.*

**Still open:** no printer and no Bluetooth device had been tried for real. Printers that need a driver of their own can't be used yet.

### Processor and memory

- Faster: Memory that a program uses for the first time is ready after 8.4 millionths of a second, not 15.1.
- Faster: Whole pages of memory are copied with AltiVec: after a program starts another, 9.98 millionths of a second for each, not 17.07.
- Faster: A file that's in memory already is read twice as fast.
- Faster: What programs hand each other through a pipe goes 1.7 times as fast, in pieces of 64 KB.
- Faster: With one processor, the system's kernel no longer waits for a second one that isn't there.
- Faster: With 256 or 384 MB of memory, more of it holds what's set aside, packed small, and the effects don't start by themselves.
- New: A kernel of its own for the desktop computers with two processors. The installer picks the right one. *Seen in an emulated Mac.*
- New: **The first Power Mac G4s and the Cube:** The processor's own temperature is shown.

**What it costs:** small network packets take up to 2 % longer. With two processors, most of these steps stay switched off, since nobody has tried them there.

### Disks, cards and cameras

- New: Encrypted USB disks from another Linux (LUKS) open. *Seen in an emulated Mac.*
- New: USB webcams and FireWire cameras are recognised.
- New: **Power Mac G4:** The usual ATA and Serial ATA cards work, and G4 Linux can start from a disk on one.
- New: **Power Mac G4:** Adaptec and LSI cards for SCSI disks have their drivers.
- New: **Power Mac G4:** Intel's gigabit Ethernet cards have their driver, and so have VIA's USB 2 cards.
- New: **The first Power Mac G4 (PCI Graphics):** Its own disk controller and Ethernet have their drivers.
- New: **Cinema displays:** Their brightness can be changed, where it goes over USB.
- New: **Xserve:** The lights on the front show how busy the processors are.
- Fixed: **FireWire** gets three tries at each start. Once in a while its chip answered too late, and it was missing until the next one.

### Graphics chips

- Faster: **GeForce:** A program that draws no longer has every page of its pictures looked through for nothing.
- New: **When the screen goes wrong,** the start-up menu has choices for it: without effects, without 3D, or safe graphics.
- New: **Mac mini:** A choice in the start-up menu for a DVI screen that stays dark.
- Fixed: **Radeon 9600 and 9700:** What left PowerBooks with a black screen is mended. Reports from two 15-inch ones of 2004 have confirmed it since.
- Fixed: **Radeon 9000 and 9200:** No more missing triangles in 3D, as checked on a real Radeon 9200.
- Fixed: **Rage 128,** in the first Power Mac G4s and the Cube: its driver never started. Now it does. *Seen in an emulated Mac.*
- Fixed: **Safe graphics** reaches the desktop. On screens that start with 256 colours, it showed nothing. *Seen in an emulated Mac.*
- Fixed: **eMac:** Its own screen lights up when it doesn't say what it is. Nobody has tried it on one yet.
- Fixed: **GeForce FX:** Glows and see-through shapes in games are no longer solid squares.
- Fixed: **Chromium B.S.U.:** What you can collect is drawn whole, no longer as a plain square.

### Heat, power and sleep

- Fixed: **15- and 17-inch PowerBooks:** The fans start 5 °C later, nearer to where the laptop's firmware has them.
- Fixed: **15- and 17-inch PowerBooks:** What looks for the keyboard's light runs only where there is one.
- Fixed: **Power Mac G4 (Mirrored Drive Doors):** Its fan is looked after by a driver of its own, and the temperature is shown.
- Fixed: **Sleep** in the menu, or closing the lid, could freeze a laptop. Sleep is grey now, and the lid only turns the screen off.

**Still open:** laptops don't sleep yet. With the lid closed, the screen is off, but the computer stays on and warm.

### Network

- Faster: **Wi-Fi and USB Ethernet:** The sums that check each packet are done with AltiVec, 16 bytes at a time.
- New: **AirPort Extreme** works from the disc. You don't need to turn it on first.
- New: **PowerBook G4 Titanium:** The Setup Assistant says why its own Wi-Fi card can't join, and what to use instead.
- Fixed: **A flat clock battery:** The date is right as soon as you're online. Secure websites, Mail and the App Store had to wait for it.
- Fixed: **Firewalls:** Two of the kernel's parts for them were missing, since only capital letters tell their names from two others.

### Installing, and the first start

- New: The installer has windows and pictures now, and asks one thing: which disk.
- New: It shows how far it is and how much time is left, and keeps the screen on.
- New: It shows every disk, and which ones the computer couldn't start from.
- New: If the disks couldn't be looked at, Try Again looks once more.
- New: It can use a second disk inside a Power Mac G4, which then starts by itself. *Seen in an emulated Mac.*
- New: **Disks over 128 GB in models from before 2003:** The system goes where the computer can start it, and your files get the rest. *Seen in an emulated Mac.*
- New: **Beside Mac OS X:** Press X as the computer starts, and Mac OS X starts instead. *Seen in an emulated Mac.*
- New: **The Setup Assistant** asks for your country, keyboard, Wi-Fi and account at the first start, then how the desktop should look.
- New: **The Setup Assistant** brings your files in, from a backup or from a home folder that you copied to a disk.
- New: Every G4 is called by its own name, from the Cube to the Xserve.
- Fixed: 'Install in the free space' formats only the partitions that it has just made. It could have taken those of an older G4 Linux.
- Fixed: How much has been copied no longer goes past 100 %.
- Fixed: **The text installer** takes your password with the keyboard that you've chosen. On some, you couldn't log in with it afterwards.
- Fixed: A card or a disk that you add later no longer keeps the computer from finding the disk that it starts from. *Seen in an emulated Mac.*
- Fixed: Formats for the dates and money of 843 languages and regions took 233 MB of the disk. The 22 that are offered take 9.8 MB.
- Safer: The whole disc is read before anything on your disk is changed, so a bad spot on it can't leave you with half a system.
- Safer: It writes only to the very disk that you agreed to, even if disks are plugged in or out meanwhile.
- Safer: Only one installation runs at a time.

### The disc

- Faster: It's unpacked with a third less work for the processor: 40 blocks of it take 2.03 seconds, not 3.10.
- Faster: The sums that check what's read from it are done four bytes at a time, not one by one.
- New: It fits on a CD-R.
- New: It's found in a FireWire drive too. *Seen in an emulated Mac.*
- New: If the start-up menu doesn't come, there's a second way to start it from the firmware's own prompt. *Seen in an emulated Mac.*
- Fixed: It starts whichever way it was burned.
- Fixed: On a USB stick, the list of its parts is also where some models may look for it.
- Fixed: If an older G4 Linux disc is still in the drive, a new USB stick no longer starts the old one. *Seen in an emulated Mac.*
- Fixed: If no disc was found, "exit" looks for it once more, and doesn't go on without one. *Seen in an emulated Mac.*

### Starting up and shutting down

- Faster: The index of all the manuals isn't made anew each day. That kept the processor busy for a quarter of an hour.
- Faster: From the disc, the G4 is on the screen after 8 seconds, not 67. *Seen in an emulated Mac.*
- New: Shutting down has a screen of its own: the G4 that fills with colour at the start empties again.
- New: The G4 fills with the accent colour that you've chosen.
- New: If a disk check can't mend a disk, plain words say what has happened and what to do.
- New: If a start takes very long, the screen says that the computer is still at work, and with what.
- Fixed: The start-up picture stays as long as something is still starting. It used to give up after five minutes in all.
- Fixed: If a disk needs you, the start-up picture makes way for the messages at once.
- Fixed: A quiet start no longer shows stray lines from the system.
- Fixed: The start-up picture comes on computers whose screen starts with 256 colours, and stays until the login window is there. *Seen in an emulated Mac.*
- Fixed: **Radeon graphics:** The start-up picture goes on filling when the graphics driver takes over. It could stand still, or go black. *Seen in an emulated Mac.*
- Fixed: When you shut down, each part of the system gets 20 seconds to end, not 5, so there are no red messages when it's slow. *Seen in an emulated Mac.*
- Fixed: **iBook G4 of 2004:** What stopped some of them in the firmware, before the start-up menu, is mended. *Seen in an emulated Mac.*
- Fixed: Two more faults that could have stopped a computer before the start-up menu are mended. *Seen in an emulated Mac.*

### Software Update

- New: From 27 on, each year's release comes through Software Update, and your files and settings stay. *Seen in an emulated Mac.*
- New: If the login window doesn't come up after such a release, the system from before comes back by itself. *Seen in an emulated Mac.*
- New: You can also go back to the system from before, for 14 days. *Seen in an emulated Mac.*
- New: Updates can install by themselves, if you like.
- Fixed: It opens in front of Welcome and About, no longer behind them.
- Fixed: An administrator's password that you've set (root's) stays after an update.

### App Store

- Faster: The first time you install a big program such as Gnumeric, it's ready to begin after 45 seconds, not 241.
- New: It's new inside: rows for making, working, playing and more, and a page with pictures for each program.
- New: Search finds a program by what it's for.
- New: It says how large the whole download is, before you begin.
- New: Stop ends an install, and never leaves half a program behind.
- New: When something goes wrong, it says so in plain words, and Try Again tries once more.
- New: Three free MSX games: The Menace from Triton, The Sword of Ianna, and Mutants from the Deep, at full speed at 1 GHz.
- New: **openMSX** has the MSX home computers of the eighties, for games that you own.
- New: **Mednafen** plays the games that you own for the Mega Drive and six other consoles.
- New: **HomeBank** keeps an eye on your accounts and your spending.
- New: **Xfburn** burns files, music and disc images.
- New: **Grsync** keeps two folders the same.
- New: **Remmina** shows another computer's screen in a window, in the right colours.
- Fixed: **Gnumeric** shows 23.1 as 23.1, not as 23.2, and works with very large numbers. *Seen in an emulated Mac.*
- Fixed: **XBoard** brings GNU Chess with it. It used to come as a board with nobody to play. *Seen in an emulated Mac.*
- Fixed: Programs from the App Store remember their settings. Gnumeric forgot them each time. *Seen in an emulated Mac.*
- Fixed: If something else still needs a program that you remove, it says so.

**No longer on the disc:** Git, Vim, tmux, htop, WeeChat and WireGuard's tools are in the App Store now. VLC, Audacious, cmus, MuPDF, NetSurf and Galculator made way for G4 Linux's own programs.

### Help Improve, and the licence

- Faster: **Help Improve G4 Linux:** While somebody helps you, it takes less than 1 % of the processor.
- Faster: Its window adds only what's new, and no longer lays out everything again.
- New: It's on every computer from the start, and no longer only in the App Store.
- Fixed: Stop also ends what a session has started in the background.
- Fixed: Stop never leaves a program half installed.
- Safer: Its report leaves out names, addresses and serial numbers.
- New: **The licence:** G4 Linux's own programs are under the GNU GPL, version 2 or later: free to use, to change and to pass on.
