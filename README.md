# Fallout 1 Realtime

**Fallout 1 in realtime for Steam Deck and PC.**

<!-- TODO: a screenshot or a short GIF of a fight goes here -->

Fallout 1 where nobody waits for their turn. You walk with the stick, hold the left trigger to lock onto an enemy and pull the right one to shoot, while the raiders and mutants come at you at the same time. Action points are still there. They refill as you fight, faster when the enemy is close, so kiting does not pay.

It is made for a controller, from the first screen to the ending, and you can play it from start to finish.

You need your own copy of Fallout from [Steam](https://store.steampowered.com/app/38400) or [GOG](https://www.gog.com/game/fallout).

> [!CAUTION]
> **BACK UP YOUR SAVES BEFORE YOU PLAY.** The game uses save slots 1 to 5 for its quick save and autosaves and **overwrites whatever is in them**. If you have your own saves there, save them again into slot 6 or later, or copy the `SAVEGAME` folder somewhere safe. See [Saves](#saves).

## What is new

- Realtime combat. Everyone moves and attacks at the same time, and you can shoot and keep moving.
- Every shot flies. Bullets travel at their real speed, each calibre its own, with tracers in a burst. Rockets and plasma you can see coming and step out of, lasers hit at once.
- Shots are drawn as a soft, see-through blur. Rockets, plasma, laser bolts and thrown items drag a fading blur behind them (MODS **Shot trails**).
- Aiming (LT) and walking away from the target, the Vault Dweller backs away facing it, a little slower.
- Throwing an unlit flare lights it first, so it lands burning.
- Enemies fight smarter. They wait for each other and come round a corner together, cover the door you are holding, shoot from where they can see you, reload out of your sight, jump clear of grenades and step out of your line of fire.
- Enemies see you only with a clear line of sight. When they lose you, they search where they last saw you.
- Your stats decide how fast you swing, aim and reload. Agility brings your action points back faster.
- A stimpack heals over the next few seconds in a fight, so hits still hurt while it works. Hold the button and you inject one after another.
- With the Awareness perk, red dots on the ground show how far a grenade or a rocket will blast, while you aim and while it flies.
- New perk, Perfect Dodge (level 9, Agility 7): dodge an attack at the last moment and time slows down, and the dodge costs nothing.
- The damage floats up over whoever was hit, in the game's own floating text, white to red by how hard. A critical hit shakes and pulses, and the use icon steps aside so a number is never hidden behind it. It can be switched off in MODS.
- Wild Wasteland, a joke you can switch on in MODS: every tenth death rewinds like a video tape, back to your last save.
- **Turn-based combat (work in progress).** Switch between real time and turns with X in the pause menu or MODS **Combat**, also in the middle of a fight. Expect rough edges.
- In turn-based fights, lines on the ground show how far you can walk and from where you can still attack, and a strip at the top shows who is next.
- The whole game plays on a gamepad: fighting, looting, barter, dialogue, the Pip-Boy, the character screen.
- With a pad, the screens show which pad button does what: the interface bar, the use icon, dialogue, the inventory, character selection and the character screen.
- Two quick slots: LB for a stimpack or any drug or tool, RB for a grenade. Radial menus for skills, weapons, ammo and drugs.
- On the road, as in Fallout 2, Outdoorsman can spot an encounter before it starts, and you choose whether to go.
- RT on an empty gun reloads it, and a gun reloads the ammo type it had, as in Fallout 2.
- What you threw comes first in the use prompt. A locked door offers the lockpick only after it has refused you, as in Fallout 2.
- With the Awareness perk, wounded companions show their hit points beside the bar during a fight.
- Orders for your companions, as in Fallout 2 Realtime. LT + D-pad: they go for whoever you aim at, follow you, hold their ground or charge. LT + A slows the world to a stop and opens the squad command, which stays open until you press B. Pick who with LB and RB, then send them to a spot to hold it, at anyone not on your side or to heal you. Point at a companion (R3 jumps to the next one) to choose their weapon or have them put on their best armour. X tells them to hold fire, L3 to keep their distance, and Y switches off their healing of you.
- Hold BACK and you run to the nearest exit. Where the exits lead to more than one place, a wheel lets you pick where to go.
- The pad rumbles when you are hit, harder for a bigger hit, and when something blows up near you.
- Autosaves when you reach a new place or a quest moves on, and a quick save on the controller.
- Save opens on your own slots, from slot 6 down, and names the save after the place. Slots 1 to 5 are the automatic saves.
- A pad that drops out pauses the game.
- On the Steam Deck it starts straight from the Steam library, in Game Mode.
- Widescreen at the original scale, smooth movement and VSync. The wider view stops at the edge of the map, using the map edges of the High Resolution Patch that comes with the Steam version.
- A MODS page in the options, where most of this can be switched back toward the original. To open it, pause the game, open Preferences and press X (M on the keyboard).
- The first time the game starts, it asks how you want to play: **Vanilla**, the original game in real time (dodge and flying shots stay), or **Enhanced**, with everything this build adds. The **Preset** row at the top of the MODS page switches between the two later.

## Install

Download the latest zip from [Releases](../../releases) and unzip it.

Before it changes anything, the installer copies `fallout.cfg`, `f1_res.ini` and your whole `SAVEGAME` folder into a new dated folder in `Fallout1-Realtime-backup`, inside the game folder. It does this on every install and every update, and if the copy fails, nothing is installed. To get your saves back, copy `SAVEGAME` from the oldest dated folder into the game's `DATA` folder.

### Steam on a PC

1. Run `Fallout1-Realtime-Setup.exe` and click **Install** (**Update** over an older version). It finds your Steam copy of Fallout by itself.
2. Press **Play** on Fallout in Steam.

### Steam Deck

1. Switch to Desktop Mode and unzip the download.
2. Open the `steamdeck` folder, right-click inside it, choose **Open Terminal Here** and type `bash install-steamdeck.sh`.
3. Go back to Game Mode. On Fallout's page open the controller settings, pick **Templates** and choose **Gamepad with Mouse Trackpad**. Steam's default layout for Fallout turns the buttons into keyboard keys, and the game then never sees a controller.
4. Press **Play** on Fallout.

### GOG or a CD copy

Run `Fallout1-Realtime-Setup.exe`, click **Browse...**, choose your Fallout folder and click **Install**. Then start `fallout1-realtime.exe` from that folder.

### Uninstall

Run the installer again and click **Uninstall**. On the Deck it is `bash install-steamdeck.sh uninstall`. Steam's **Verify integrity of game files** brings the original back as well. Your saves, `fallout.cfg`, `f1_res.ini` and the backups stay. **Screen resolution** and **Internal resolution** on the MODS page write to the High Resolution Patch's `f1_res.ini`, so to undo them after you uninstall, copy `f1_res.ini` back from the oldest backup.

## Controls

| Button | What it does |
|---|---|
| Left stick | Walk |
| Right stick | Look, aim, a cursor on your turn in a turn-based fight (A clicks) |
| D-pad | Next action, scroll |
| Hold Up | Pip-Boy |
| Hold Down | Character |
| Hold Left | Automap |
| Hold Right | End combat |
| LB / RB | Quick slots |
| LT | Aim |
| RT | Shoot |
| L3 | Skills |
| R3 | Called shot |
| A | Confirm, action |
| B | Cancel |
| B hold | Drugs, items |
| B + stick | Dodge |
| X hold | Run |
| Y | Swap hands |
| Y hold | Weapons, ammo |
| LT + X | Reload |
| LT + Y | Firing mode |
| LT + D-pad | Squad orders |
| LT + A | Squad command |
| BACK | Inventory |
| BACK hold | Run to exit |
| START | Pause |
| START hold | Quick save |

The same list is in the game: press Y on the pause menu (START). On a Steam Deck that list calls the buttons L1, R1, L2, R2, VIEW and MENU.

Other screens show their pad buttons on them. In the inventory B closes it when the pointer is not on an item, in a talk LB opens REVIEW, and LB / RB pick a character on New Game and turn the tabs of the character screen.

## Saves

The save format is unchanged, so saves from the original game and from Fallout Community Edition should load and you can carry on where you left off.

The first five slots on the save screen are used by the game itself:

| Slot | What goes there |
|---|---|
| 1 | Quick save, when you hold START |
| 2, 3, 4 | Autosave each time you enter a new place, taking turns, so the last three places are kept |
| 5 | Autosave each time a quest moves on |

An autosave waits until the fight is over. Holding START quick-saves whenever you are out in the world, in a fight too.

If you play on more than one machine, Steam Cloud can deliver a slot only partly when the other machine syncs while an upload is still running. The game checks for that: Continue offers the last complete save instead, and the load screen asks before it loads one. Saves made by this version also carry your companions, so one that a half-copied slot would have lost comes back.

> [!CAUTION]
> **Your own saves in slots 1 to 5 WILL BE OVERWRITTEN.** Save them again into slot 6 or later before you start, or back up the `SAVEGAME` folder.

## Status

Version 0.2.0, an early release, so expect some rough edges. Most of the playtesting was done on the Rough combat difficulty. If something breaks, please open an [issue](../../issues). It helps a lot if you put `trace_log=1` under `[preferences]` in `fallout.cfg`, play until it happens again and attach the newest `trace_*.log` from the game folder.

Known: on some PCs (seen with an AMD graphics card) the Steam overlay does not show. On the Steam Deck it works.

## What's next

- Polish, everywhere it still feels rough.
- New hand-made animations, starting with reloading.
- The Steam overlay on the PCs where it does not show yet.

## Building

Windows, with Visual Studio 2026 and CMake:

```
cmake -S . -B build-release -G "Visual Studio 18 2026" -A x64 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DFALLOUT_RELEASE=ON
cmake --build build-release --config Release --target fallout1-realtime-setup
```

That builds `fallout1-realtime.exe` and the installer. Leave out `-DFALLOUT_RELEASE=ON` for the development build, which keeps every diagnostic on.

## Credits

Fallout 1 Realtime is a modified version of [Fallout Community Edition](https://github.com/alexbatalov/fallout1-ce) by Alexander Batalov, which re-implements the original engine. Everything changed after upstream commit `0609bcf` is the work of c1v1-m.

It uses [SDL2](https://www.libsdl.org) under the zlib license, the YUV conversion code in SDL2 under a BSD license, and adecode by Alexander Batalov under the MIT License. Their notices are in `NOTICE.txt` in the release zip.

Fallout is a trademark of Bethesda Softworks. This project contains no game data.

## License

The source code is available under the [Sustainable Use License](LICENSE.md), the same as Fallout Community Edition: free, non-commercial use and distribution only.
