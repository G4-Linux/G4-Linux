# Mail and accounts

Mail reads and sends your email. With most accounts your messages stay on your provider's server too, so you can read them on your other computers and your phone.

## Adding an account {#account}

The first time you open Mail, it asks who your mail is with. To add another account later, choose Add Account from the File menu.

- Choose your provider, or Other Mail Account if it isn't listed.
- Type your name, your email address and your password.
- Click **Sign In**. Mail looks up the provider's settings for you.

If Mail can't find the settings, it asks for the incoming (IMAP or POP3) and outgoing (SMTP) servers. Your provider's help pages have them.

## IMAP and POP3 {#pop3}

Mail uses **IMAP** wherever it finds it. Your mail stays on the server, and looks the same on all your devices.

Some older accounts only have **POP3**. If Mail finds nothing else, it asks you before it uses it. Mail then copies new messages to this computer. Your mailboxes, drafts and sent messages are only here, so [back up](backups) this computer. You can also choose POP3 yourself, next to Account Type, when you add an account.

**Mail leaves your messages on the server.** Deleting one here doesn't delete it there. If the mailbox there gets full, empty it at your provider's website. If a message doesn't come whole, Mail keeps what came and asks for it again.

If Mail tells you that it has put something aside, nothing is lost: they're spare copies of your mail, or a message Mail can't read. Mail says which folder they're in.

## App passwords {#app-passwords}

Some providers don't let mail programs use your usual password. They give you an **app password** instead: a long one, made only for Mail.

Mail tells you when your provider needs one. It shows the steps, and has a button that opens the right page in Browser. Copy the app password there and paste it into Mail.

If Mail can't sign in to your provider yet, it says so. Until then, read your mail on the provider's website in Browser.

## Reading

| To do this | Press |
|---|---|
| Get new mail | {Shift-Command-N} |
| Reply | {Command-R} |
| Reply to everyone | {Shift-Command-R} |
| Forward | {Shift-Command-F} |
| Search the mailbox | {Option-Command-F} |

Mail doesn't fetch a message's pictures from the internet until you ask, because fetching them tells the sender you've read it. Click **Load Remote Content** in the message to see them.

## Writing

Press {Command-N} for a new message, and {Shift-Command-D} to send it. To add a file, press {Shift-Command-A}.

Mail saves a draft as you write. You'll find it in Drafts if you close the window before you've finished.

## Checking your spelling {#spelling}

Mail, Notes, Stickies, Reminders, Calendar and Contacts put a red line under a word they don't know. Right-click the word for other spellings, or choose **Learn Spelling** to keep it.

G4 Linux checks English as it's written where you live. Nothing is changed by itself. To turn it off, right-click where you write and choose **Check Spelling While Typing**.

## Mailboxes {#mailboxes}

A mailbox is a place to keep messages together, such as Bills or Family.

- **To make one,** choose New Mailbox from the Mailbox menu. Choose where it goes and type its name.
- **To put a message in it,** drag the message to the mailbox at the left of the window.
- **To rename or delete one,** right-click it. The Mailbox menu can do it too.

Mailboxes are kept on your mail server, so your other devices show the same ones. Those of a POP3 account are only on this computer.

> Deleting a mailbox deletes it from your other devices too. Mail says where its messages go before you agree.

## Invitations {#invitations}

When a message invites you to something, the event is shown above the message.

- **Accept** or **Maybe** puts it in Calendar.
- **Decline** keeps it out, or takes it out if it was there.

Mail sends your answer to the organizer. You can change it later with the same buttons. Nothing is put in your calendar or sent until you click one.

The organizer's address is always shown, because anyone can write any name. If you don't know the address, don't answer.

If an event is cancelled, the message has a button to take it out of Calendar.

## When mail doesn't arrive

- Check that this Mac is [online](network).
- Open Preferences from the Mail menu and click **Accounts**. It says whether each account is connected.
- If your password has changed, click **Change Password** there.
- If Mail says it can't open a file, the file may belong to `root`, because Mail was once started with `sudo`. In Terminal, `sudo chown -R "$USER" ~/.local/share/g4linux/mail` gives it back to you.
