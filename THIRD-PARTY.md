# Parts by others in the release

pop-unsealed itself is under the GNU GPL, version 3 (`LICENSE`), with an additional permission (`LICENSE-EXCEPTION.md`). The release zip also has these programs, which run on their own and keep their own licenses:

| Part | Where | License | Text |
|---|---|---|---|
| Python 3.14, © Python Software Foundation | `python/` | PSF License 2 | `python/LICENSE.txt` |
| - with bzip2, libffi and the Microsoft Visual C++ runtime | `python/` | BSD-like, MIT, Microsoft's terms for its runtime | `python/LICENSE.txt` |
| FFmpeg 9.0.2, © the FFmpeg developers | `ffmpeg/ffmpeg.exe` | LGPL 2.1 or later | `ffmpeg/ffmpeg-LICENSE.txt` |
| - with libvorbis 1.3.7 and libogg 1.3.6, © Xiph.Org Foundation | `ffmpeg/ffmpeg.exe` | BSD, 3 clauses | `ffmpeg/libvorbis-LICENSE.txt`, `ffmpeg/libogg-LICENSE.txt` |
| - with the MinGW-w64 runtime | `ffmpeg/ffmpeg.exe` | several free licenses | `ffmpeg/mingw-w64-runtime-LICENSE.txt` |

**Source code of FFmpeg, libvorbis and libogg:** `ffmpeg-source.tar`, on the same releases page as the zip. It has the unchanged sources and `build.sh`, which builds the same `ffmpeg.exe`;
to use another one, replace the file.

Python is unchanged; its standard library is compiled and packed into a zip, without the parts that are not needed.
Licenses of everything inside Python: <https://docs.python.org/3.14/license.html>

## Sounds of the game

`data/sfx-gaps.zip` has a few sounds of the game, © Ubisoft Entertainment, that the Epilogue plays but that the PC game does not have:

* two short whispers (about 3 seconds each, in five languages) from the Xbox 360 version of Prince of Persia. The Epilogue's files lack them on both consoles.
* three sounds of a clash (about 1 second each) from the PlayStation 3 version. Only the PlayStation 3's Epilogue lacks them.

They are not covered by this project's license. Without the file Setup still works and these sounds are silent.

## Button icons of the game

`files/unsealed/buttons/PlayStation` has twelve small pictures of controller buttons and one of the controller from the PlayStation 3 version of Prince of Persia, © Ubisoft Entertainment; the button symbols are trademarks of
Sony Interactive Entertainment. They are used only with `ButtonIcons=PlayStation` or when the player copies them into another folder, and are not covered by this project's license.

`files/unsealed/buttons/Xbox` has twelve small pictures of controller buttons and one of the controller from the Xbox 360 version of Prince of Persia, © Ubisoft Entertainment; the button symbols are trademarks of
Microsoft. They are used only with `ButtonIcons=Xbox`, with `ButtonPrompts=auto` or `controller`, or when the player copies them into another folder, and are not covered by this project's license.

## Knowledge from other projects

The layout of Ubisoft's IMA ADPCM, a sound format in the PS3's Epilogue, is known from [vgmstream](https://github.com/vgmstream/vgmstream)'s decoder. `tools/ubi_ima.py` and
`tools/native/ubi_ima.c` are written for this project and contain no code of vgmstream.

The layout of PS3 packages and the key that all of them share are public knowledge; [RPCS3](https://github.com/RPCS3/rpcs3) has both ([key](https://github.com/RPCS3/rpcs3/blob/726ef09504caf7c6f39311bfaccc845e7862b69b/rpcs3/Crypto/key_vault.h#L71-L73),
[layout](https://github.com/RPCS3/rpcs3/blob/726ef09504caf7c6f39311bfaccc845e7862b69b/rpcs3/Crypto/unpkg.h#L103-L145)). `tools/ps3pkg.py` is written for this project and
contains no code of RPCS3.

## Research only, not in the release

`research/recomp/` is built with the [ReXGlue SDK](https://github.com/rexglue) and `tools/native/xexdelta.c` with libmspack. Neither is part of this repository. The layout of Xbox 360
textures in `tools/x360tex.py` was understood with the help of [Xenia](https://github.com/xenia-project/xenia)'s description of it.
