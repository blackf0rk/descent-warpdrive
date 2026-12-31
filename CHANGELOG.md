# Changelog

What changed in each version, newest first. The website's changelog is made from this file. Add to **Unreleased** as
changes land, under New, Improved or Fixed; a release gives them its version and date.

A note is a line starting `- `: its title, in a player's words. Indented lines right under it carry on the title; a body,
if it needs one, is indented lines after a blank line.

## 0.9 (2026-12-31)

### New

- Everything from DXX-Redux 1.2

  Everyone in a game needs this version.
- Hosts can choose a fairer way to pick where you come back

  "Use New Spawn Location Algorithm", under Advanced netgame options. It favors places away from other players and out of
  their sight.
- Descent 2: rebalanced weapons (beta), for hosts to turn on
- "Autoselect only once", under Misc options: after the first weapon you pick up with a ship, others don't switch yours

### Improved

- Sparks on a ship always mean its own game says it was hit: that was an option for hosts
- Up to 16 joysticks

## 0.8 (2026-12-25)

0.8 and 0.7 can play together, but everyone in the game needs 0.8 to get all of these fixes.

### Fixed

- Observers go on to the next level with everyone else

  They were left behind and thrown out when the last players died in the mine.
- An observer who leaves after a level change doesn't close other players' games any more

  It happened in Descent 2. In both games, the host's list of observers was wrong from the second level on.
- When the host is observing, players don't get "Host left the game!" at the end of a level
- With the broadcast delay on, observers don't miss the end of a level or get stuck on the score screen
- Descent 2: hosting with the broadcast delay on doesn't crash the game after a few minutes
- Descent 2: observing doesn't crash when someone joins after the player you were watching left

## 0.7 (2026-12-25)

### New

- Portal options for hosts

  Everyone sees all portals, players can only use their own, no seeing through them, and everyone sees or hears them being
  fired. They're under Advanced netgame options. It's the usual rules until you change them, and then your next game has
  yours. Everyone in a game needs this version.

### Fixed

- Windows: an update that's stopped halfway or goes wrong doesn't break the game

  If a file can't be replaced or the new version can't be started, the old version comes back.
- Windows: a virus scanner that's still checking the download doesn't make the update fail
- Windows: getting an update again after cancelling it doesn't freeze the menu
- Windows: netgames don't drop everyone a minute after the game's started

  Anyone who started the game and was in a netgame within about a minute lost touch with everybody else in it.
- A player's portal doesn't jump back to where it was for a moment when the connection's bad
- Descent 1: joining a game that's already running doesn't freeze yours any more

  It happened on bad connections, on the way in or some seconds later. In both games, some things in the level could also be
  missing or in a wrong state after joining.
- Coming back to a netgame right after a crash works, and nobody else gets thrown out for it

  Before, coming back within 15 seconds could get you removed, and another player with you. Everyone in a game needs this
  version.

## 0.6 (2026-12-18)

### Improved

- Windows: no command prompt window behind the game

## 0.5 (2026-12-16)

### New

- Updates from the main menu

  It says when there's a new version. Press U: on Windows the game updates itself and starts again, on Mac and Linux the
  download page opens.

### Fixed

- Mac: screenshots aren't black any more

## 0.4 (2026-12-15)

### New

- Descent 2 has portals

  Everything goes through, earthshakers and their bomblets included.
- One download, both games

  Warpdrive finds your Descent 1, your Descent 2, or both.

### Improved

- Windows: a desktop shortcut for each Descent you have

### Fixed

- Linux and Mac: finds Descent when its folder is a link
- Hosting with -host and a new pilot name no longer quits the game

## 0.3 (2026-12-15)

### Improved

- The Windows and Mac downloads are signed

## 0.2 (2026-12-15)

### New

- Mac and Linux
- An installer for Windows
- Finds your Descent 1 by itself, from GOG or Steam

### Improved

- Starts at your screen's own size
- A new name, Descent Warpdrive, and new logos

## 0.1 (2026-12-15)

### New

- Portals

  Shoot two holes in the walls and fly through. Anyone can use yours, but only you can see them.
- See the other side, live
- Your shots go through, and homing missiles chase people through
