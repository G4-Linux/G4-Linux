# G4 Linux in your language

G4 Linux's own programs, its desktop, the installer and the Setup Assistant can speak any language. Every text is in
one file for each language, `languages/po/LANGUAGE.po` (`de.po` is German). To correct a translation or add a
language you need only that file: no programming, and no G4.

## Translating

1. Open the `.po` file in [Poedit](https://poedit.net) or any text editor. Each entry has the English (`msgid`) and
   its translation (`msgstr`). For a new language, copy `languages/g4linux.pot` to `languages/po/LANGUAGE.po` and
   fill in the first entry as `de.po` has it, with your language's `Plural-Forms`.
2. **Entries marked `# unreviewed`** were written by Claude and wait for someone who speaks the language from
   birth. Read each one, put it right, and delete that line: it then counts as reviewed.
3. Keep these exactly: `%s`, `%d` and the like, `<b>…</b>`, and spaces or `\n` at the ends. If your language wants
   the values in another order, number them: `%2$s … %1$s`. If a sentence is better without one, leave it out and add
   the flag `may-omit` (`#, c-format, may-omit`).
4. Send the file as a pull request, or attach it to an issue.

**How it should sound.** Short and friendly, as the English is. Use the words people know from other computers in
your language. Address the reader the same way all through (German *Sie*, French *vous*, Dutch *je*). Leave names as
they are: G4 Linux, Tasman, PowerBook, Wi-Fi, Launchpad. A button says what it does (*Löschen*, not *OK*). Aim for no
more than a third longer than the English on buttons and menus: a G4's screen may be only 1024 pixels wide.

**Try it.** `python3 languages/g4tr.py check languages/po/de.po` finds slips. On a Mac with G4 Linux:

    python3 languages/g4tr.py compile languages/po/de.po ~/try/de/LC_MESSAGES/g4linux.mo
    LANG=de_DE.UTF-8 LANGUAGE=de G4_LOCALEDIR=~/try g4-calculator

## For those who write the programs

Once for each program, on your own copy: put `languages/g4tr.h` beside the source, then

    python3 languages/g4tr.py mark apps/NAME      # puts _("...") and N_("...") round the texts; safe to run again
    python3 languages/g4tr.py scan apps/NAME      # what's left for you to see to

Read the diff. Then:

- `g4_tr_init();` is the first thing in `main`. (`g4menu.h` calls it too, and translates its menus by itself.)
- A text in a table is only marked, `N_("Blue")`: translate it where it's shown, `_(c->name)`.
- `scan` lists single words as `word?`. For those people see: `g4tr.py mark --also "Copy,Paste" apps/NAME`.
- Whole sentences, never pieces. Plurals: `g_strdup_printf(P_("%d disk", "%d disks", n), n)`.
- A word with two meanings gets a context, `C_("verb", "Open")`. A hint for translators is a comment on the line
  before: `/* TR: %s is the Mac's name */`.
- Never translate what a program reads: settings, CSS, file names it looks for, log lines, anything compared with
  `strcmp`. `/* no-tr */` on a line keeps the script off it.
- Dates: `g4_date(t, G4_DAY_YEAR)`. Numbers for people: `g4_num(v, 1)`, and
  `g4_count(n)` for one with thousands separators (not `%'d`). All follow the person's region; in New
  Zealand they read exactly as before. Everything else keeps the full stop, since `LC_NUMERIC`
  is `C` in our programs. (Programs of others that we start follow the region.)
- Give labels room: `gtk_label_set_line_wrap`, or an ellipsis, not a fixed width that just fits the English.
- Update the dependencies in the Makefile if it lists headers.

The coordinator then runs `g4tr.py extract` and `merge`; a text nobody has translated yet is shown in English.
