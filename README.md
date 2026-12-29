<p align="center">
  <img src="docs/images/banner.webp" alt="DGG for PS5: Destiny's stream with live chat beside it on a TV" width="100%">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-1.14-5aaeff?style=flat-square" alt="Version 1.14">
  <img src="https://img.shields.io/badge/PS5-jailbroken-003791?style=flat-square&logo=playstation&logoColor=white" alt="For a jailbroken PS5">
  <img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="Written in C++17">
</p>

<p align="center">
  <a href="https://github.com/HulkHogan420/dgg-ps5/releases/latest/download/PPSA93947.zip"><img src="https://img.shields.io/badge/Download-PPSA93947.zip-5aaeff?style=for-the-badge" alt="Download PPSA93947.zip"></a>
</p>

<p align="center">
  <b><a href="#what-it-does">What it does</a> · <a href="#buttons">Buttons</a> · <a href="#install">Install</a> · <a href="#log-in-to-chat">Log in</a> · <a href="docs/GUIDE.md">Full guide</a></b>
</p>

DGG puts Destiny's stream and the destiny.gg chat side by side on your TV. You can read, write, vote and whisper with the controller, without opening a browser.

## What it does

<table>
  <tr>
    <td width="50%" valign="top"><img src="docs/images/streams.webp" alt="A list of streams with how many people from chat are watching each"><br><b>See what chat is watching</b><br>Browse live streams and jump to any on Kick, Twitch, YouTube, linkers.ooo or AngelThump.</td>
    <td width="50%" valign="top"><img src="docs/images/write.webp" alt="The on-screen keyboard suggesting emotes"><br><b>Write in chat</b><br>The keyboard suggests emotes and names as you type, and there's a searchable list of every emote.</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/people.webp" alt="A list of everyone in chat and what they are watching"><br><b>See who's in chat</b><br>Find anyone, see what they're watching, then mention, whisper to or highlight them.</td>
    <td valign="top"><img src="docs/images/emotes.webp" alt="The list of emotes with starred ones first"><br><b>Star your favorite emotes</b><br>Press □ on an emote to keep it at the top of the list.</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/vote.webp" alt="A poll with three choices"><br><b>Vote in polls</b><br>Running polls sit at the top of chat, with live results.</td>
    <td valign="top"><img src="docs/images/full.webp" alt="Full screen video with a small pop-up"><br><b>Go full screen</b><br>Hide chat and get a small pop-up when someone says your name.</td>
  </tr>
  <tr>
    <td valign="top"><img src="docs/images/menu.webp" alt="The menu with replies, mentions, whispers and settings"><br><b>Replies, mentions and whispers</b><br>Everything is one press away in the menu.</td>
    <td valign="top"><img src="docs/images/settings.webp" alt="Chat settings"><br><b>Make it yours</b><br>Choose chat's side and size, hide messages marked NSFW, star out bad words, and more.</td>
  </tr>
</table>

<sub>The pictures use a made-up chat and drawn stand-ins for the streams.</sub>

## Buttons

| Button | What it does |
|:---:|---|
| **✕** | Pause, or go back to the live moment |
| **△** | Hide or show chat |
| **□** | Picture quality |
| **L1** | Menu |
| **R1** | Write in chat, or log in first |
| **D-pad left or right** | What chat is watching |
| **D-pad up** | Choose a message, then ✕ to reply, □ to whisper, △ to ignore or R1 to highlight |
| **Right stick** | Scroll chat |
| **○** | Back to the newest message |
| **Touchpad** | Show or hide the title and buttons, which go away after a few seconds |
| **Options**, twice | Close |

## Install

You need a jailbroken PS5 with an FTP server and **ShadowMount** running.

1. Download [`PPSA93947.zip`](https://github.com/HulkHogan420/dgg-ps5/releases/latest/download/PPSA93947.zip) and unzip it.
2. Copy the `PPSA93947` folder to `/data/homebrew/` on the PS5 with an FTP app such as [FileZilla](https://filezilla-project.org).
3. Open **DGG** from the home screen. ShadowMount adds the tile by itself.

To update, close DGG and copy the new folder over the old one.

To build it yourself, see [the guide](docs/GUIDE.md#building).

## Log in to chat

You can watch and read chat without logging in. To write:

1. Press **R1**. The TV shows an address and a code.
2. Open that address on a phone on the same Wi-Fi and type the code.
3. On destiny.gg, open your profile, then **Developer**, and make a login key. Paste it into the page on your phone.

> [!IMPORTANT]
> The key is stored on the PS5, where anyone who can reach its open FTP server can read it. Only use DGG on a home network you trust. [More about the login key](docs/GUIDE.md#the-login-key).

## Play from your phone

[DGG for Android](https://github.com/HulkHogan420/dgg-app) can send streams to the TV while DGG is open here.

1. On the PS5, press **L1** and choose **Play from your phone**.
2. On the phone, open **You**, then **Play on PS5**, and type the address and code from the TV.
3. In the phone's **Streams** tab, hold a stream and choose **Play on PS5**.

You only need the code once. The phone can choose what plays and nothing else. △ on that screen forgets every phone.

## Not possible yet

- YouTube videos that aren't live can't be played. Live ones can, but YouTube sometimes asks for proof that you're not a bot, and then DGG has to try again later.
- Twitch usually shows a "Commercial break" screen for about 30 seconds when you open a stream.

## More

The [full guide](docs/GUIDE.md) covers whispers, emotes, the login key, building and fixing problems.

## License

[GNU General Public License v3.0](LICENSE). See [credits and licences](THIRD_PARTY_NOTICES.md) for the work of others inside the app.

<sub>A personal fan project, not made by or connected to destiny.gg, Kick, Twitch, YouTube, linkers.ooo, AngelThump or Sony. Homebrew for a jailbroken console, at your own risk.</sub>
