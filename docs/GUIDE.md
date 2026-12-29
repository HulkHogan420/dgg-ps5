# DGG for PS5: full guide

[← Back to the main page](../README.md)

- [Chat](#chat)
- [Whispers](#whispers)
- [Polls and pinned messages](#polls-and-pinned-messages)
- [Who's in chat](#whos-in-chat)
- [Highlights](#highlights)
- [Ignoring people](#ignoring-people)
- [Emotes and settings](#emotes-and-settings)
- [The login key](#the-login-key)
- [Building](#building)
- [If something goes wrong](#if-something-goes-wrong)

## Chat

**R1** opens the keyboard. As you type a word, emotes and people in chat whose names start with those letters appear above the keys. Names have an @. Start the word with @ for names only.

| Button | On the keyboard |
|:---:|---|
| **D-pad up**, then left or right and **✕** | Choose a suggestion and use it |
| **R1** | Use the first suggestion straight away |
| **○** | Close the keyboard |

Names have the same colors and badges as on destiny.gg.

## Whispers

Whispers work while DGG is open and are kept only in memory. Older ones, and any that come while DGG is closed, are on destiny.gg.

- A pop-up shows only who wrote, not what, because other people may see the TV.
- `/w name message` also sends a whisper.
- Apart from `/me`, `/ignore` and `/unignore`, other commands that begin with `/` are not sent at all, so a private answer can't end up in chat.

## Polls and pinned messages

A running poll is shown at the top of chat. Open the menu with **L1** to vote.

A long pinned message is cut short in chat. The menu shows all of it, and can hide it from chat until a new one is pinned.

## Who's in chat

**Who's in chat** in the menu lists everyone, with moderators first and what each person is watching. **△** searches and **L1** and **R1** turn the page. **✕** opens a person, to mention, whisper to, highlight or ignore them.

## Highlights

Messages with your name always stand out. Under **Highlighted words and people** in the menu you can add your own words. For a person, choose one of their messages with **D-pad up** and press **R1**.

A message a moderator put a spotlight on has a gold line and their name. Posts on X that chat announces are shown too.

## Ignoring people

Choose a message with **D-pad up**, then press **△** twice to ignore whoever wrote it. `/ignore name` does the same.

- Their messages, whispers and donations are hidden. A line that several people wrote together, such as an emote with a count, stays.
- What they write while ignored doesn't come back later.
- To undo it, open **Ignored people** in the menu, or write `/unignore name`.
- The names are kept only on this PS5, in a file called `ignored`. The list on destiny.gg is separate.

## Emotes and settings

**Emotes** in the menu, or on the keyboard, shows all of them. **△** searches, **L1** and **R1** turn the page, and **✕** puts the chosen one in your message. **□** stars one, and starred ones come first the next time.

Emotes play for a moment, and again for as long as their message is chosen with **D-pad up**. They can also be set to move all the time.

That, the chat's side, width and text size, and the pop-ups are in the menu under **Chat settings**. You can also hide messages marked NSFW or NSFL there, and have bad words starred out.

**New versions:** about once a day, DGG asks GitHub for the newest version number. If there's a newer one, a pop-up says so once, and the bottom of the menu keeps saying it. Nothing is downloaded or installed by itself, and nothing about you is sent.

Stars, highlights and settings are kept only on this PS5. The ones on destiny.gg are separate.

## The login key

You paste the key into a page that DGG opens for your phone or laptop. The page answers only devices in the home that know the code on the TV, and it closes when the login screen does.

The key is saved on the PS5 in a file called `login`, in `/download0` or the app's folder.

- Anyone who can reach the PS5's open FTP server can read the key.
- The key crosses the home Wi-Fi without its own encryption.
- Deleting the key on destiny.gg stops it working.
- **Log out** on the keyboard deletes the file.

## Where things are

All in `src`:

| Files | What they do |
|---|---|
| `main`, `app` | Start everything and keep it going |
| `buttons`, `screens` | What the controller does, and what is drawn |
| `column.h`, `text`, `keyboard.h` | The chat column, letters and the keyboard |
| `chat`, `events` | Chat: sending and remembering, and understanding what arrives |
| `streams`, `sites` | Following a stream, and what each site says about one |
| `player` | Video and sound |
| `emotes`, `avif`, `thumbs` | Pictures |
| `phone` | The page for logging in, and streams sent from a phone |
| `net`, `json` | The internet, and reading what sites answer |
| `kept` | Settings and lists saved on the PS5 |
| `update` | Finding out about newer versions |

## Building

| Command | What it makes |
|---|---|
| `tools/build-tile.sh` | The home screen app, in `dist/PPSA93947` |
| `tools/send.sh <PS5 address>` | Copies that app to `/data/homebrew` and checks the copy |
| `tools/pack.sh` | Packs that app and the licences into `dist/PPSA93947.zip` |
| `tools/build.sh` | A version for the websrv launcher |
| `tools/build.sh laptop` | A copy for testing on this computer |
| `tests/run.sh` | Builds that copy and runs the tests |

These need to be in folders beside this one:

| Folder | What it is |
|---|---|
| `../ps5-toolkit` | The PS5 payload SDK, unpacked. `PS5_PAYLOAD_SDK` can point somewhere else |
| `../ps5-template` | The packing tools from ps5-native-app-boilerplate (GPL-3.0) |
| `../dav1d` | [dav1d](https://code.videolan.org/videolan/dav1d) 1.5.5, which opens AVIF emotes (BSD licence, copyright VideoLAN and dav1d authors). `tools/build-dav1d.sh` builds it |

DGG uses the [GPL-3.0 licence](../LICENSE), so sharing the app means sharing its code too. The work of others inside it is listed in [credits and licences](../THIRD_PARTY_NOTICES.md).

## If something goes wrong

The app writes what happened in `dgg.log`, in its own folder or in its `/download0` storage.
