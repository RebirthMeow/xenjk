# Bots 101: play CTF against the Bot2 bots

Seven bots that strafe jump, run flags, defend, chase and lay mines, in a 4v4 match on your own PC. No server to set up.

**You need:** Jedi **Academy** (not Jedi Outcast) updated to 1.01, 64-bit Windows 10 or 11, a graphics card with a current Vulkan driver, and Microsoft's Visual C++ 2015-2022 Redistributable (x64), which most PCs already have.

## Set it up

1. **Copy your game first.** Copy your whole `Jedi Academy` folder and name the copy `Jedi Academy Bots`. On Steam it is usually in `C:\Program Files (x86)\Steam\steamapps\common`. Everything below goes in the copy, so your old setup stays as it is.
2. **Download the small zip:** [XenJK.zip](https://github.com/RebirthMeow/xenjk/releases/latest/download/XenJK.zip) (about 24 MB). The big one, `XenJK-Moonrise.zip`, adds the Moonrise map and an extra player model. You don't need it for the bots.
3. **Unzip it into `Jedi Academy Bots`**, the folder that has `GameData` inside it. You're in the right place if `Bot2-Kejim.cmd` ends up in `GameData`, next to the `base` folder.
4. **Add the Kejim map.** Put `ctf_kejim.pk3` in `GameData\base`. It's a community map and isn't in the zip.
5. **Double-click `GameData\Bot2-Kejim.cmd`.** In the menu that opens, press **Apply** to stay on red. The bots join and the match starts by itself.

If Windows asks about the network, you can say no. The match stays on your PC.

## Pick your role

Open the console with **Shift + ~** and type one of these. The bot in that role leaves, and another takes the spot you left.

| Type | You are |
|---|---|
| `/playas runner` | the flag runner |
| `/playas base` | the base defender |
| `/playas chase` | the chaser, who hunts whoever has your flag |
| `/playas camper` | the one who waits at the enemy flag (your spot when the match starts) |

`/playas` alone lists who has which role on your team.

## Make it easier

These work during a match. Bigger numbers mean worse bots. They go back to normal the next time you start.

| Type | Normally | What it does |
|---|---|---|
| `/set bot_aimErrorScale 2` | 0.8 | the bots aim less accurately |
| `/set bot_aimMisjudge 2` | 0.8 | they misjudge where you're running when they fire rockets |
| `/set bot_defenderReactMs 500` | 250 | they react later, in thousandths of a second |
| `/g_friendlyFire 0` | 1 | teammates can't hurt each other |

You can also take bots out, for example `/kick Runner_v2` for blue's flag runner. Names are on the scoreboard (Tab).

## Add bots back

The match has 8 spots, so kick one first if it's full. Use `red` or `blue`.

| Type | Adds |
|---|---|
| `/addrunner blue` | a flag runner |
| `/adddefender blue` | a base defender |
| `/adddefender blue chase` | a chaser |
| `/adddefender blue camper` | a camper |

## If something goes wrong

- **It stops at the main menu:** the Kejim map isn't in `GameData\base`.
- **`MSVCP140.dll` or `VCRUNTIME140.dll` is missing:** install the Visual C++ Redistributable (x64) from Microsoft.
- **To remove it:** delete the `Jedi Academy Bots` folder.

More: [how the bots think](bots-how-they-think.md) and [how they strafe jump](bot2-strafe-jumping.md).
