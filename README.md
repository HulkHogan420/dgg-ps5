# DGG for PS5

Destiny's stream on Kick with the live chat beside it, for a jailbroken PS5. Version 0.1.

## Buttons
| Button | What it does |
|---|---|
| ✕ | Pause, or go back to the live moment |
| △ | Hide or show chat |
| □ | Picture quality: 1080p, 720p, 480p |
| ◀ ▶ | Destiny, or the other Kick streams chat is watching |
| ▲ ▼ or right stick | Scroll chat |
| ○ | Back to the newest message |
| Touchpad | Show the title and buttons when chat is hidden |
| Options, twice | Close |

## Putting it on the PS5
With the PS5's FTP server and ShadowMount running:
1. `tools/build-tile.sh` makes the app in `dist/PPSA93947`.
2. `tools/send.sh <PS5 address>` copies it to `/data/homebrew` and checks the copy.
3. ShadowMount adds a DGG tile to the home screen by itself.

The app writes what happened in `dgg.log`, in its own folder or in its `/download0` storage.

## Can't do yet
YouTube-only streams, emotes as pictures, logging in and sending messages.

## Building
`tools/build-tile.sh` makes the tile app, using the packing tools from ps5-native-app-boilerplate (GPL-3.0) in `../ps5-template`. `tools/build.sh` makes a version for the websrv launcher. `tools/build.sh laptop` makes a copy for testing on this computer.
The video library inside uses the GPL licence, so sharing the app means sharing its code too.
