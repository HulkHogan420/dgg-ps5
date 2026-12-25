# Credits and licences

DGG for PS5 is licensed under the [GNU General Public License v3.0](LICENSE). It is built with and contains the work of others, who keep their own copyright and terms. The download has their licence texts in its `licenses` folder.

## Inside the app

| Part | What it does | Licence |
|---|---|---|
| [FFmpeg](https://ffmpeg.org) (built with GPL parts) | Plays the video | GPL-3.0-or-later |
| [x264](https://www.videolan.org/developers/x264.html) | Comes with FFmpeg | GPL-2.0-or-later |
| [SDL2](https://www.libsdl.org) | Screen, sound and controller | Zlib |
| [curl](https://curl.se) | Internet connections | curl |
| [OpenSSL](https://www.openssl.org) | Secure connections | Apache-2.0 |
| [libpsl](https://github.com/rockdaboot/libpsl) | Comes with curl | MIT |
| [FreeType](https://freetype.org) | Draws text | FreeType Licence |
| [dav1d](https://code.videolan.org/videolan/dav1d) | Opens AVIF emotes | BSD-2-Clause |
| [libwebp](https://chromium.googlesource.com/webm/libwebp) | Opens WebP emotes | BSD-3-Clause |
| [libpng](http://www.libpng.org) | Opens PNG pictures | libpng |
| [zlib](https://zlib.net), [bzip2](https://sourceware.org/bzip2/), [xz](https://tukaani.org/xz/), [zstd](https://facebook.github.io/zstd/) | Compression | Zlib, bzip2, 0BSD, BSD-3-Clause |
| [libiconv](https://www.gnu.org/software/libiconv/) | Text formats | LGPL-2.1-or-later |
| [LLVM](https://llvm.org) runtime | Needed by C++ | Apache-2.0 with LLVM exception |
| [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk) | Lets the app run on a PS5 | GPL-3.0-or-later |
| [ps5-native-app-boilerplate](https://github.com/BlackBearReloaded/ps5-native-app-boilerplate) by BlackBearReloaded | Packing tools and `libc.prx` | GPL-3.0-or-later |
| [Noto fonts](https://fonts.google.com/noto) | Text and emoji | SIL Open Font License 1.1 |
| [DejaVu Sans](https://dejavu-fonts.github.io) | Text | DejaVu Fonts License |

The prebuilt libraries come from the [pacbrew](https://github.com/ps5-payload-dev/pacbrew-repo) packages for the PS5 payload SDK. That project has the source address and build recipe of each one.

FreeType: portions of this software are copyright The FreeType Project (www.freetype.org). All rights reserved.
