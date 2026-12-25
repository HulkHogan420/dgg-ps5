# DGG for PS5

Destiny's stream on Kick with the live chat beside it, for a jailbroken PS5. Version 1.2.

## Buttons
| Button | What it does |
|---|---|
| ✕ | Pause, or go back to the live moment |
| △ | Hide or show chat |
| L1 | Menu: polls, streams, replies, your mentions, whispers, settings |
| □ | Picture quality |
| R1 | Write in chat, or log in first |
| ◀ ▶ | What chat is watching, with how many people from chat are there |
| ▲ | Choose a message, then ✕ to reply or □ to whisper to that person |
| Right stick | Scroll chat |
| ○ | Back to the newest message |
| Touchpad | Show the title and buttons when chat is hidden |
| Options, twice | Close |

## Logging in
R1 shows an address and a code. Open the address on a phone on the same Wi-Fi, type the code, and paste a login key made on the Developer page of your destiny.gg profile. 

That page is also a live chat with emotes. A device needs the code once and is then remembered. The page answers whenever DGG is open, only to devices in the home, and only to ones that were let in. New devices can join only while the panel is open. "Log out" forgets the key and every device.

The key is saved on the PS5 in a file called `login` (let-in devices are in `phone`), in `/download0` or the app's folder, so anyone who can reach the PS5's open FTP server can read it. It also crosses the home Wi-Fi without its own encryption. Deleting the key on destiny.gg stops it working. "Log out" on the keyboard deletes the file.

## Writing in chat
R1 opens the keyboard. As you type a word, emotes and people in chat whose names start with those letters appear above the keys; names have an @. Start the word with @ for names only. Press ▲ to reach them and ◀ ▶ to choose one, then ✕ to use it. R1 uses the first suggestion straight away. ○ closes the keyboard.

## Whispers, polls and settings
Whispers work while DGG is open and are kept only in memory: older ones, and any that come while DGG is closed, are on destiny.gg. A pop-up shows only who wrote, not what. "/w name message" also sends a whisper. Other commands that begin with / are not sent at all, so a private answer can't end up in chat.

A long pinned message is cut short in chat; the menu (L1) shows all of it, and can hide it from chat until a new one is pinned. A running poll is shown at the top of chat. Emotes play for a moment, and again for as long as their message is chosen with ▲. They can also be set to move all the time. That, the chat's side, width and text size and the pop-ups are in the menu under "Chat settings".

## Putting it on the PS5
With the PS5's FTP server and ShadowMount running:
1. `tools/build-tile.sh` makes the app in `dist/PPSA93947`.
2. `tools/send.sh <PS5 address>` copies it to `/data/homebrew` and checks the copy.
3. ShadowMount adds a DGG tile to the home screen by itself.

The app writes what happened in `dgg.log`, in its own folder or in its `/download0` storage.

## Can't do yet
Twitch and YouTube streams (they are listed, but can't be played). Polls and whispers aren't on the phone page yet.

## Building
`tools/build-tile.sh` makes the tile app, using the packing tools from ps5-native-app-boilerplate (GPL-3.0) in `../ps5-template`. `tools/build.sh` makes a version for the websrv launcher. `tools/build.sh laptop` makes a copy for testing on this computer.
AVIF emotes are opened by [dav1d](https://code.videolan.org/videolan/dav1d) 1.5.5 (BSD licence, copyright VideoLAN and dav1d authors), unpacked in `../dav1d` and built by `tools/build-dav1d.sh`.
The video library inside uses the GPL licence, so sharing the app means sharing its code too.
