# D1: Warpdrive

Descent 1 with portals, made from [D1X-Redux](https://github.com/dxx-redux/dxx-redux) 1.1. You have one pair: two round
openings you put on walls, joined to each other. Anyone can fly through anyone's, but **you only ever see your own**.

## Playing

- **C** fires the blue one, **V** the orange one: a bolt from under the middle of your ship, and the portal opens where it
  hits. They're "Fire portal 1" and "Fire portal 2" under Options > Controls, on the Keyboard, Joystick and Mouse
  screens.
- Once both are up you see the other side through them, live, portals within portals included.
- Firing one is free, takes a second to recharge, and moves that end if it's already somewhere. Only you see and hear it
  fired and landing: nobody else knows it's there. It goes through portals itself.
- An open one hums, louder the nearer you are. That's only for you too.
- They go on flat, solid wall with room for a ship in front. Near an edge, one moves over to fit. "The portal won't
  stick there" can mean the wall, or somebody's portal you can't see.
- You come out the way you went in: the same speed, at the same angle to the wall, facing the same way relative to it.
- Every weapon goes through anyone's portals, flares included. Homing missiles, megas and smart missile blobs see targets
  through them and steer for the opening.
- When a ship goes through, both ends flash for everyone, with the sound of Descent 2's teleporter. That's read from your
  own copy of Descent 2 (next to Descent's folder, or `-d2dir <folder>`); without one it's the sound of a ship appearing.
- When you die, or leave, your pair is gone. They don't last from one level to the next.
- They work in single-player too.

Everyone needs this build: it doesn't see or join other ports' games, and they don't see its. New games are off the
public tracker unless you turn "Track this game" on, so join by address.

## Not done yet

- The blast of an explosion doesn't reach through a portal.
- With "Classic Depth Ordering" on (single-player), portals stay shut: you can fly through but not see through.
- Robots and powerups don't go through.
- Recorded demos don't show portals.

## Building (Windows)

    pwsh tool/build.ps1          # build\main\d1x-redux.exe
    pwsh tool/build.ps1 -Test    # the same with the portal test in it, in build\test\main
    pwsh tool/test.ps1           # two games that fly through portals by themselves, and what went wrong
    pwsh tool/test.ps1 -Show     # pictures of portals, in build\test\show\screenshots
    pwsh tool/test.ps1 -Shots    # every weapon, homing, and portals fired as a player does
    pwsh tool/test.ps1 -Keys     # binds portal keys on the controls screens and presses them
    pwsh tool/test.ps1 -Hum -Sound  # records an open portal from further and further off
    pwsh tool/test.ps1 -Quick    # two games, straight to one shooting the other through a portal

Tests run on a hidden desktop and leave the mouse, keyboard and focus alone.

In `d1/main`: `portal.c` is where they go and flying through, `portaldraw.c` how they look, `portalsound.c` how they sound
and `portaltest.c` the test. The fire, impact and open portal sounds are in `d1/sounds` and built into the .exe.

`-pilot <name> -host <mission>` goes straight into a game of your own on that mission (anarchy, level 1, the usual settings); others can join as it goes.
