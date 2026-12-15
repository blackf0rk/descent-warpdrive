# D1: Warpdrive

Descent 1 with portals, made from [D1X-Redux](https://github.com/dxx-redux/dxx-redux) 1.1. You have one pair: two round
openings you put on walls, joined to each other. Anyone can fly through anyone's, but **you only ever see your own**.

## Playing

- **C** puts the blue one on the wall you're pointing at, **V** the orange one. Change them, or use joystick or mouse
  buttons, under Options > Controls > Weapon keys (the last two rows).
- Placing one is silent and free, takes a second to recharge, and moves that end if it's already somewhere.
- They go on flat, solid wall with room for a ship in front. Near an edge, one moves over to fit. "The portal won't
  stick there" can mean the wall, or somebody's portal you can't see.
- When a ship goes through, both ends flash for everyone.
- When you die, or leave, your pair is gone. They don't last from one level to the next.
- They work in single-player too.

Everyone needs this build: it doesn't see or join other ports' games, and they don't see its. New games are off the
public tracker unless you turn "Track this game" on, so join by address.

## Not done yet

- Shots, missiles and explosions stop at a portal as at any wall.
- You can't see through one: it's a colored ring, not a view of the other side.
- Robots and powerups don't go through.
- Recorded demos don't show portals.

## Building (Windows)

    pwsh tool/build.ps1          # build\main\d1x-redux.exe
    pwsh tool/build.ps1 -Test    # the same with the portal test in it, in build\test\main
    pwsh tool/test.ps1           # two games that fly through portals by themselves, and what went wrong

The portals are in `d1/main/portal.c`, the test in `d1/main/portaltest.c`.

`-pilot <name> -host <mission>` goes straight into a game of your own on that mission (anarchy, level 1, the usual settings); others can join as it goes.
