# Building Descent Warpdrive

## Windows

With the Visual Studio 2022 build tools, their vcpkg and PowerShell 7:

    pwsh tool/build.ps1          # build\main\d1x-redux.exe
    pwsh tool/build.ps1 -Test    # the same with the portal test in it, in build\test\main
    pwsh tool/package.ps1        # both games zipped up for players, build\Descent-Warpdrive-Windows.zip
    pwsh tool/test.ps1           # two games that fly through portals by themselves, and what went wrong
    pwsh tool/test.ps1 -Show     # pictures of portals, in build\test\show\screenshots
    pwsh tool/test.ps1 -Shots    # every weapon, homing, and portals fired as a player does
    pwsh tool/test.ps1 -Keys     # binds portal keys on the controls screens and presses them
    pwsh tool/test.ps1 -Hum -Sound  # records an open portal from further and further off
    pwsh tool/test.ps1 -Pics     # pictures for the readme; -Film for the moving one
    pwsh tool/test.ps1 -Quick    # two games, straight to one shooting the other through a portal
    pwsh tool/test.ps1 -Rules 16,23,9,30  # two games for each of these, checking what a host's portal options do

For Descent 2, add `-D2` to `build.ps1` and `test.ps1`; it all goes in `build\d2`.

Tests run on a hidden desktop and leave the mouse, keyboard and focus alone.

The portals are in `warpdrive`, which both games are built with: `portal.c` is where they go and flying through,
`portaldraw.c` how they look, `portalsound.c` how they sound and `portaltest.c` the test. The fire, impact and open portal
sounds are in `warpdrive/sounds` and built into the program. The version is in `warpdrive/version.h`; `update.c`
compares it with GitHub's latest release, for the main menu to say there's an update.

An installed Windows game updates itself with the new release's `Descent-Warpdrive-Setup.exe`, if that's signed under the
same name as the game is. If the new version can't be put there or started, the installer (`tool/installer.nsi`) puts the
old one back. A game you built isn't signed, so it opens the download page, as the zip's, the Mac's and Linux's do.
If the name on the certificate ever changes, players have to download that one version themselves.

`-pilot <name> -host <mission>` goes straight into a game of your own on that mission (anarchy, level 1, the usual settings); others can join as it goes.

## Linux and Mac

`.gitlab-ci.yml` makes every download and lists the packages they need. The same by hand:

    bash tool/package-linux.sh   # build-linux/Descent-Warpdrive-Linux.tar.gz
    bash tool/package-mac.sh     # build-mac/Descent-Warpdrive-Mac.dmg, for both kinds of Mac

The Windows installer is made on Linux too, from the zip: `bash tool/package-installer.sh`, with `nsis` and `unzip`.

The logos and icons are in `branding`.

## Releasing

1. Give the version its number in `warpdrive/version.h`, and its notes a heading in `CHANGELOG.md`: `## 0.8 (2026-12-25)`.
2. Push `warpdrive` to GitLab. In that commit's pipeline, start `windows`, `mac` and `linux`, and try what they made.
3. Start `release` in the same pipeline. It makes the tag, `v0.8`, on GitLab and GitHub, and puts those same files on
   GitHub's Releases page with the notes. Games start offering the update then.

`sh tool/release.sh notes` shows what the release will say.

## Other ways

These are DXX-Redux's own instructions.

### Visual Studio

- [Install vcpkg](https://vcpkg.io/en/getting-started.html)

- Set the VCPKG_ROOT environment variable to the vcpkg folder with Start > search Environment >
  Environment Variables > New...

- Open the d1 or d2 folder in Visual Studio with 'Open a local folder' or Open > CMake...

- Wait until CMake generation finishes

- Select Startup Item main/d1x-redux.exe

- Optionally select Debug > Debug and Launch Settings for d1x-redux and add
  below the line starting with "name":
  `"args": [ "-hogdir", "c:\game-data-folder" ]`

### msys2 / Linux

- Install the required packages

  - msys2 (use the 'MSYS2 MINGW64' entry in the Start menu)

    `pacman -S git mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake
    mingw-w64-x86_64-physfs mingw-w64-x86_64-SDL mingw-w64-x86_64-SDL_mixer
    mingw-w64-x86_64-libpng mingw-w64-x86_64-glew`

  - Debian/Ubuntu

    `apt install build-essential git cmake libphysfs-dev libsdl1.2-dev libsdl-mixer1.2-dev libpng-dev
    libglew-dev`

  - Fedora

    `dnf install make gcc-c++ git cmake physfs-devel sdl12-compat-devel SDL_mixer-devel libpng-devel
    glew-devel`

  - Arch Linux

    `pacman -S base-devel git cmake physfs sdl12-compat sdl_mixer libpng glew`

- Get the source code from github

  `git clone https://github.com/blackf0rk/descent-warpdrive`

- Enter the descent-warpdrive directory

  `cd descent-warpdrive`

- Enter the d1 or d2 directory

  `cd d1`

- Set the build options

  `cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo`

  (see `cmake -B build -L` for more options)

- Build the code

  `cmake --build build`

  (add `-j4` to use 4 cores)
