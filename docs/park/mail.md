# Mail (g4-mail): status 2026-12-17

Mail is a working email program in three columns, with our own icons and words. It
builds with no warnings for x86-64 (the VM) and for PowerPC (the build root, WebKitGTK 2.52.6,
OpenSSL 4.1.1). The 83 unit tests pass on both. It has been tested end to end against a local Dovecot and
submission server. Nothing is committed (the engine is in f165010; everything since is uncommitted).

## Files
- **apps/mail:** about 15,000 lines of C.
  - The engine: util, mime, build, tls, imap, pop, smtp, store, popbox, sync, account.
  - The window: main, icons, window, viewer, compose, prefs, notify, contacts.
  - The tests: test.c. The program files: g4-mail.desktop and the Makefile (`WEBKIT=0|1`, `LIBSECRET=0|1`,
    `make check`).
- **overlay/g4linux/mail:** mail-1.ebuild (`IUSE="+webkit keyring"`) and metadata.xml. forge/overlay.sh has a
  pack line after g4-dm's.
- **scripts/tests:**
  - mail-server.sh: a private Dovecot 2.4 on 10143/10993, submission on 10465/10587, a bad-certificate
    IMAPS on 11993 and a stand-in ISPDB on 10443, all under /tmp/g4mail/srv.
  - mail-submit.py: the submission server.
  - mail-gen.py: the test mailboxes, all fictional: a small lifelike one and 20,000 messages.
  - mail-app.sh: the GUI harness, on its own display :161, which it refuses to share.
- **Scratch scripts:** overlay/.shchk/mail (ppc.sh, ppc-server.sh, servertest.sh, ui-*.sh, privacy.sh).
- **Screenshots:** out/mail/01–36.

## Verified
- **IMAP:**
  - TLS 1.3 with X25519MLKEM768 (post-quantum), on IMAPS and STARTTLS, x86 (OpenSSL 3.5) and PowerPC
    (OpenSSL 4.1.1).
  - A bad certificate is refused before anything is sent and described in the sheet. Connect works only
    after "Always trust" is ticked, which pins that SHA-256 for host:port in a 0600 file. Tested in the
    window.
- **SMTP:** 465 and 587 STARTTLS. A reply sent from the window is well-formed: RFC 2047 names, the
  References chain, quoted-printable.
- **Account setup through the sheet:** Other, then the stand-in ISPDB, which skips the plain-text server.
  It logs in with a non-ASCII password and stores the password at 0600.
- **IDLE:** new mail shows within about a second. A notification goes to org.freedesktop.Notifications
  (sender and subject only). The Dock badge goes out as com.canonical.Unity.LauncherEntry "Update"
  (count, count-visible).
- **20,000 messages:**
  - On x86, all headers took 2.8 s (the first 400 in 0.27 s), and grouping into conversations took 11 ms
    in the engine.
  - In the window, the list of 13,986 conversations takes 27 ms to build, End and draw takes 0.44 s, and a
    search over 20,000 takes 21 ms.
  - Mail uses 91 MB resident without WebKit.
  - On PowerPC under qemu, the sync took 13.7 s (the first 400 in 0.75 s).
- **HTML:**
  - In WebKit, JavaScript is off (both settings) and the meta refresh and the link were never followed.
  - The remote-content filter let 0 requests through until Load Remote Content, then exactly the
    stylesheet, pixel and background.
  - cid: pictures are served from the message.
- **Attachments:** they open from a 0700 runtime folder and Save All writes to Downloads, correctly
  decoded. Programs and scripts are only ever saved, never opened.
- **Writing:** reply, `--attach` handed to the running Mail, and `mailto:` (subject and body taken;
  attach= ignored). Drafts are saved to the server (Ctrl-S, autosave every 30 s, on close) and open again
  with Edit. Address completion works from Contacts' vCards.
- **The window:** threads, search (local, plus the server's TEXT search), delete to Trash, flags, dark
  appearance, and Preferences (five tabs).

## App passwords (2026-12-18)
Google, Yahoo, iCloud and Fastmail take only app passwords from mail programs. Mail now says so before
anything is tried, and again whenever one of them refuses:
- **Adding an account:** once the address (or the provider chosen) is one of those, the form shows why ("Google
  needs an app password for Mail. Your normal Google password won’t work here."), three steps, a button that
  opens the provider's page in the default browser (Google's: https://myaccount.google.com/apppasswords), and
  the field becomes App Password. An address at your own domain whose mail Google keeps switches to the same
  form after the first refusal.
- **Later refusals:** `password_sheet()` shows the same sheet for those accounts, whatever the refusal: Gmail's
  `[ALERT] Application-specific password required`, `[AUTHENTICATIONFAILED] Invalid credentials`,
  `[ALERT] Please log in via your web browser`, SMTP's 534 5.7.9 and 535 5.7.8, and Yahoo's equivalents.
  An "other" account typed in by hand at imap.gmail.com counts as Google's.
- **Pasting:** the spaces Google shows the password with (and non-breaking ones) are taken out; Google's and
  Fastmail's must then be 16 characters, else the sheet says it isn't an app password.
- **IMAP:** `[ALERT]` with words about logging in now counts as a sign-in problem (MAIL_ERR_AUTH).
- **Tests:** scripts/tests/mail-fake-provider.py answers logging in as Gmail does, word for word (and as
  Yahoo does); scripts/tests/mail-app-password.sh runs `mail-test apppw` against it (25 checks, by IMAP,
  SMTP and the worker). In the window (mail-app.sh with `G4MT_CA`): the sheet, a pasted normal password
  caught, the app password with spaces signing in, and the button opening Google's page.

## Signing in with Google and Microsoft (2026-12-18)
Built and tested against stand-ins; waiting only for G4 Linux's own registrations, which the maintainer makes
(docs/park/mail-oauth.md has the steps and how it works).
- **What it is:** OAuth 2.0 in the default browser, with PKCE and a 127.0.0.1 loopback (oauth.c).
  - Tokens come over Mail's own TLS. The refresh token goes in the login keychain; access tokens stay in
    memory.
  - XOAUTH2 for IMAP and SMTP, and OAUTHBEARER where only that is offered.
- **Adding an account:** "Sign in with Google…" and "Sign in with Microsoft…", then the "Finish signing in
  in Browser…" sheet, which has Cancel.
- **When a sign-in ends:** "Sign in to Google again".
- **oauth.conf ships empty:**
  - Google accounts keep the app-password sheet.
  - Outlook.com says its sign-in "arrives in an update".
- **Fixed on the way:**
  - imap_connect emptied the capability list before logging in, so Mail always used LOGIN and never
    AUTHENTICATE PLAIN or SASL-IR.
  - A sign-in thread's answer could run on that thread, which then joined itself; it is now always queued
    on the main loop.
- **Tests:** scripts/tests/mail-app-password.sh test runs `mail-test oauth` (43 checks) and
  `mail-test oauth-off` (4). The window's sheets are in out/mail/oauth-*.png.

## Mailboxes made, renamed and deleted (2026-12-22)

- `sync_mailbox()` queues J_MAILBOX; the server is asked first, and EV_MAILBOX says how it went (its text: why not).
- Renaming changes the path here too, with those inside it (`store_folder_renamed`): ids, messages and waiting moves stay.
- Deleting moves the messages to the Trash by UID and deletes only once the server says the mailbox is empty. Refused with
  a mailbox inside it, or with a change to it still to be sent. On Gmail (X-GM-EXT-1) only the label goes.
- Dragging: the list keeps several chosen messages chosen until the button is let go; one account's own mailboxes only.
- Without UIDPLUS a plain EXPUNGE takes every message marked deleted. `imap_expunge_uids` takes the mark off the others
  first and puts it back after; cut off in between, they lose the mark, not the message. `G4_MAIL_TEST_PLAIN_IMAP=1` makes
  Mail treat a server as one without MOVE and UIDPLUS, for the tests.
- `mail-test boxes HOST PORT USER` (password in G4_MAIL_TEST_PASSWORD) runs it against a test server. Not tested: Gmail.

## POP3 (2026-12-31)

- Mail only ever reads a POP3 server. pop.c hasn't got the command that removes a message (DELE) at all, and there's no setting for
  it; mail-pop3.sh looks for the word in what's built. The code that can remove them is on the branch u25/pop3-remove. The keys
  `LeaveOnServer`, `RemoveAfterDays` and `RemoveWhenDeleted` of an account made while that was tried are ignored.
- pop.c talks to the server; popbox.c keeps the account's mail, and its head says how (the files, the store, what's fetched). sync.c
  gives such an account two threads: the worker does what's changed here (no network), the visitor looks at the server every few
  minutes and holds no connection in between.
- A message is a file, `~/.local/share/g4linux/mail/local/ACCOUNT/NUMBER.eml`, and keeps its number wherever it's moved. Backups
  copies those and the store. The words to search are in `~/.cache/g4linux/mail/words.db`, made again from the files.
- An account stays IMAP or POP3 as it was made (`IncomingType=pop3`).
- Which kind: IMAP, unless POP3 was chosen. POP3 is looked for only where nobody at all answers at 993 and 143 (refused, or no such
  name; not slow, busy or hanging up), or where the published settings have nothing else and no IMAP server was found; and then it's
  asked first. While an account is set up the hosts of a domain are asked side by side, each no further once it has timed out;
  Cancel closes the sheet at once, and the thread's answer is thrown away.
- With a removed account its files go into the Trash as a folder of .eml files.
- What can't be read isn't taken for what isn't there: a list out of the store that breaks off says so (`uids_from`), and then
  nothing is taken for a stray or for missing; a file that can't be read stays where it is. `popbox_prepare` then says so, and is
  done again after 1, 2, 4... minutes, up to an hour; the window shows the error until it has gone well.
- Mail's start removes no message file: one that seems to be a double, and what was here of a message that came again, goes into
  `found-again/` in the account's folder, as NUMBER-DAY.eml, for 30 days on which Mail has seen the server (`popboxes.days`, one a
  day at most: a clock can jump). A better copy takes the old one's place only once that one has a second name there (`link`). A box
  says so, again at each start until it has been closed (`popboxes.told`, `popped.told`).
- A number is never used twice: the next one is above every file, every row and all that's in `popped`. No file is named over
  another (`name_file`).
- A message that comes shorter than LIST says (counting line ends as they're sent, or as two bytes) is kept, and asked for again
  (`popped.part`): at the next two visits, then once an hour, and after ten times once a day. Only a longer copy takes its place, or
  one as long that's whole; in the same row. One with parts whose last line says that it's the end is believed. Where more than ten
  messages and more than a quarter of all come short, that's how the server counts: only one a day is asked for again, and if that
  comes whole, the others are too, and for the next 30 days this server is taken for one that cuts (`popboxes.cuts`). It's said if
  messages are short by more than 4 KB and a quarter, however many are. Not noticed: a server that counts line ends as one byte and
  cuts a message by less than that makes.
- What's known of a message and what comes of it are weighed in one place, `take_message`. A file that was found (the store was
  lost) isn't known to be all of a message, nor to be undamaged: a longer copy takes its place, or one as long that differs, and
  until that's saved it counts as short (`popped.part`), so that nothing is concluded if Mail is stopped in between. A copy that
  comes short never settles that. A name whose message has another length than before: the same headers make it the same message,
  and more of it than is here takes its place. Not covered: a damaged file of a message without Message-ID and Received; the
  server's copy then comes as a second message.
- A server's names (UIDL) are believed if the length is the same too, and, where it has TOP, if the last known message still has the
  headers it had, or at least its Message-ID. Not covered: an old message's name given to a new one of exactly the same length, by a
  server without TOP, or while the last known message stays as it was. The new one isn't shown then; it stays on the server. Names
  that go by the message's place are noticed by the lengths (`compare`: whatever had the name is looked for by its headers and
  contents too). After a change of server or user what was fetched is remembered for ten years, by its contents.
- A letter that ends Mail: its number is in `reading`, in the account's folder, while it's being read. At the next start a second
  Mail (`g4-mail --try-message FILE`) reads it first, for at most three minutes. If a fault of the program ends that one (SIGSEGV,
  SIGBUS, SIGILL, SIGFPE; not a kill, or too little memory), or if Mail has ended over the same letter three times in a row though
  that went well, the file goes into `set-aside/` for good, and a box says so. Until it's there and written down, nothing of the
  account is read or fetched. When Mail quits by itself, `reading` is cleared (`popbox_leave`).
- A store that can't be opened (too many files, no memory): `store_open` gives an empty one in memory, and `store_on_disk` tells.
  The threads of every account, IMAP as well, and the window try again every five seconds; nobody asks a server meanwhile, and the
  window says that the mail can't be opened just now. After a minute it names the file and the reason (`store_away`), and it's tried
  once a minute: it may be root's, after Mail was started with sudo. There's no going on without it: each thread would have an empty
  store of its own, and the window would show none of what the others fetch.
- What's out of sight (F_GONE) though nothing that's to be done says so is shown again at every start (`store_show_hidden`).
- One Mail at a time has an account's files (a lock on its folder); a second one can read them, and waits.
- After a store was damaged, messages that were on their way somewhere are shown where they were.
- `scripts/tests/mail-pop3.sh`: a make-believe server that goes wrong, the line cut after every byte, a full disk, damage, kill -9,
  and every call to SQLite and to the disk failing once, one after another (`faults`; what's here has to be here afterwards).
  Letters that end the program are made with a wrapped `mime_parse`. `BROKEN=1` breaks the code's rules one at a time: each has to
  be noticed. Not tested: any real provider, and Microsoft's sign-in for POP3.

## A damaged store, and one thread for the window's (2026-12-22)

- `on_main()` queues what a thread has for the main loop. Never `g_main_context_invoke`: when nobody holds the main context
  it runs the function at once, on the calling thread. The sender's last step then used `ui_db` (NOMUTEX) from its own
  thread while the test's main thread used it too, and SQLite's memory was damaged: crashes, or "file is not a database",
  with the file on the disk unharmed. In Mail itself `g_application_run` holds the context for as long as it runs.
  `prep()` now says so (g_critical) if the window's store is used by a second thread.
- SQLite's log tells of damage on any thread: it's noted in `cache.db.check`, and the person is told once. The next start
  reads the whole store if it's noted (else only its first page), and puts a damaged one aside as `cache-damaged-DATE.db`.
  The new name is written in the mark before the store and its log are moved, so that a start that's stopped in between is
  finished by the next (the newest messages can be in the log alone).
  What can be read of the Outbox, and drafts and copies on their way, goes in the new one. Messages from the Outbox are
  never sent by themselves then: Mail asks about each. Flags and moves still to be sent are lost.
- `mail-test breaks` (a connection cut in a big message, over and over) and `mail-test damaged`; mail-faults.sh runs both.

## Bugs found and fixed while testing
- Unpadded base64 lost its end.
- UTF-16 with no BOM was read in the host's byte order.
- The certificate wasn't available to the sheet.
- WebKit's content rules can't use "|".
- A use-after-free in Load Remote Content.
- A prepared statement left mid-step kept a stale WAL snapshot (new mail wasn't visible).
- An account with no id yet crashed `account_by_id`.
- GTK passes NULL size pointers.
- Scroll position was lost on background updates.
- GLib's figure-space padding of hours.

## Not done / not checked
- **OAuth2:** built (above). What's left is G4 Linux's registrations with Google and Microsoft, which are
  the maintainer's to make (docs/park/mail-oauth.md), and Google's verification, including a CASA assessment, before
  it's open to everyone. Yahoo's OAuth isn't done: app passwords work there.
- **The ebuild isn't test-built:** that needs `bin/forge overlay` (it rewrites every package's tarball and
  Manifest) and an emerge, neither of which I ran in the shared build root.
- **Not run on a G4:** neither real hardware nor the emulated G4. The memory of WebKit's web process on
  512 MB Macs needs looking at.
- **Untested paths:**
  - LIBSECRET=1;
  - clicking a notification (no notification server in the test);
  - servers without UIDPLUS (old drafts would stay) or without CONDSTORE (flags synced for the newest
    3,000 only);
  - sending from a provider that keeps its own Sent copy.
- **Missing features:**
  - rich-text writing and spelling;
  - rules, junk filtering, VIPs, muting;
  - no moving messages between accounts;
  - a stacked conversation view (one message at a time with a strip of the others).
- **Accounts:** Mail keeps its own (~/.config/g4linux/mail/accounts.conf), separate from apps/dav's
  accounts.ini.

## Invitations

`invite.c` shows the bar and sends the answer through the Outbox; Calendar does the reading (calendar-contacts.md). The
calendar is changed first, then the answer is queued: if queuing fails, Mail says so. The organizer's address is always
shown beside the name, since anybody can write any name.
