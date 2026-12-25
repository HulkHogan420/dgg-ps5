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
1. Copy the whole `dist/DGG` folder to `/data/homebrew/` on the PS5, or to a `homebrew` folder on a USB stick.
2. Start your homebrew launcher (websrv) and pick DGG.

If something goes wrong, the app writes what happened in `dgg.log` inside that folder.

## Can't do yet
YouTube-only streams, emotes as pictures, logging in and sending messages.

## Building
`tools/build.sh` makes the PS5 app. `tools/build.sh laptop` makes a copy for testing on this computer.
The video library inside uses the GPL licence, so sharing the app means sharing its code too.
