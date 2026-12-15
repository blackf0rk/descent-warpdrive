# Descent Warpdrive

**Descent 1 with portals.** It's the latest version of [DXX-Redux](https://github.com/dxx-redux/dxx-redux) (1.1) with
portals added. That's it: same game, same controls, same settings.

![Firing a portal and flying through it](docs/images/fly.webp)

## [Download for Windows](https://github.com/blackf0rk/descent-warpdrive/releases/latest/download/Descent-Warpdrive-Windows.zip)

You need Windows 10 or 11, and your own copy of Descent 1 ([GOG](https://www.gog.com/en/game/descent) sells it).

## Setup

1. **Unzip the download** anywhere you like.
2. **Copy two files from your Descent 1 folder into it:** `descent.hog` and `descent.pig`.
   - *GOG Galaxy:* right-click Descent > Manage installation > Show folder.
   - *Steam:* right-click Descent > Manage > Browse local files.
3. **Double-click `Descent Warpdrive`,** type a name for your pilot, and play.

If Windows says it protected your PC, that's because the program isn't signed. Click **More info**, then **Run anyway**.

If the picture is blurry, pick your screen's size under **Options > Screen resolution**.

Already have maps? Put them in the `missions` folder.

## Portals

| Key | |
| --- | --- |
| **C** | Fire the blue portal |
| **V** | Fire the orange portal |

Put one on a wall, put the other on another wall, and fly through.

- You see the other side through them, live.
- Your shots go through too, and homing missiles chase through them.
- **Anyone can fly through your portals, but only you can see them.**

To use other keys, or a mouse or joystick button, go to **Options > Controls**, open Customize Keyboard, Mouse or Joystick,
and set **Fire portal 1** and **Fire portal 2**.

| | |
| --- | --- |
| ![Your own ship and the other portal, seen through a portal](docs/images/laplace.jpg) | ![Your own ship from the side, through a portal around the corner](docs/images/mydeka.jpg) |
| ![Two portals facing each other, with your own ship repeated between them](docs/images/flea.jpg) | ![Your own ship from the side, through a portal](docs/images/logic.jpg) |

That's your own ship in there: put the two portals near each other and you can watch yourself.

## Playing with friends

Everyone needs Descent Warpdrive. It can't join games hosted in other versions of Descent.

- **Host:** Multiplayer > Host Game. Over the internet, forward UDP port 42424 on your router and give your friends your IP
  address.
- **Join:** Multiplayer > Join Game Manually, and type the host's address. On the same network, use Find LAN/Online Games.

## More

- [How portals work, and what they can't do yet](docs/PORTALS.md)
- [Building it yourself](docs/BUILDING.md)
- [License](COPYING.txt)

Made from [DXX-Redux](https://github.com/dxx-redux/dxx-redux). The maps in the pictures are Laplace, Mydeka, Flea and Logic.
