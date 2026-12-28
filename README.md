# CTools

Small Windows tools in one program, written in C++. For Windows 10 and 11.

- **Menu:** one key opens it. Change the volume of each app or mute it with Space, search your PC, open recent folders, switch windows and see your Spotify song.
- **Window hotkeys:** hold a button of your choice (mouse side button 1 at first) and press a letter to open a program on the screen your mouse is on. Press it again to minimize it.
- **Spotify keybinds:** play, pause and skip from anywhere. Only Spotify reacts, never your browser.
- **Swap screens:** swap everything on your two monitors.
- **Screenshots:** every screenshot is saved as a PNG.

## Install

1. Download `ctools.exe` from Releases and open it.
2. Click OK. It installs itself in `C:\ctools` and starts together with Windows.
3. Choose your keybinds in the window that opens and click Save.

Windows may warn you about an unknown publisher, because the program isn't signed. You can read all of the code here, or build it yourself.

To update, open a newer `ctools.exe`. Your settings stay. To remove CTools, use the list of apps in the Windows settings.

## Optional

- **Search bar:** appears if you have [Everything](https://www.voidtools.com) installed.
- **Next 3 songs and your playlists:** needs Spotify Premium and your own free Client ID. Click Connect in the CTools settings and follow the steps.

## Build

You need [MSYS2](https://www.msys2.org) with g++ in `C:\msys64\mingw64`. Then open `build.bat`. The program runs from `C:\ctools`; from any other folder it offers to install itself there.
