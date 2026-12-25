# junction-fix 0.7.1

A small ViceHook plugin for GTA VI (build 1.0.2.1), offline story mode only. The traffic lights at Thompson Ave and D St
can stick on red, with the cars stuck in front of them. This mod notices that and tries to get the lights going again.

> **Disclaimer:** This mod was created with [Claude Code](https://claude.com/claude-code), Anthropic's AI coding tool.

## Install
1. You need [ViceHook](https://github.com/0x000NULL/vicehook) 0.32.0 or newer.
2. Download [`junction-fix.asi`](https://github.com/dydrmr/junction-fix/raw/main/junction-fix.asi)
   and, with the game closed, copy it into your mods folder,
   beside `ViceHook.dll`.

To remove it, delete the file. `junction-fix.log` appears beside it, with a line when the lights stick, what the fix did,
and when they moved again.

## What it does
It works within 150 m of the junction. When the countdown of the lights has got nowhere for 20 seconds, it tries these
for 15 seconds each and stops at the first that moves the lights:

1. End a forced light once.
2. End it every frame, in case something forces it again and again.
3. Give the red road green for 15 seconds, then let go.

The next time it starts with the one that worked, or with the one after it when the lights stuck again within a minute.
Other junctions are never changed.

## Debug mode
There's no ini by default. To turn debug mode on, make `junction-fix.ini` beside the `.asi` with this line:

    debug=1

The file is read again when it changes, so the game can stay open. Debug mode draws each node of the junction with its
light and countdown, the four traffic lights, and a small list at the left edge. It also logs every color change there,
and stuck lights at other junctions.

Page Up opens the menu, only in debug mode. It turns the fix and the debug view on and off, and can force a stuck light
to test the fix.

| Key | |
|---|---|
| Num 8, Num 2 | up, down |
| Num 4, Num 6 | off, on |
| Num 5 | select |
| Num 0 | back |

The lamps don't always show what the junction's nodes say, and no native gives a lamp's color. The lamp probe looks for
the place in the game's memory that does. It only reads, and only while it's on:

1. Turn on "Lamp probe" and stay near the junction. It watches all four lights by itself. After about three rounds of the
   lights the panel shows what it found, such as `light 1, node red` and `4 red`.
2. When the northbound lamps show another color than their node, pick the color you see with "Northbound lamps look ... now".
3. Drive about six blocks away and come back. The probe goes on by itself and keeps what it found.
4. "Test: reload the northbound light" takes that light out of the world for a second and puts it back.
5. `junction-fix.log` has the places that follow the nodes, and each time one of them disagrees with its node.

In debug mode the log also has a `SCRIPT` line when one of the game's own scripts forces or frees the lights of a junction.

Keep NumLock on: without it Num 0 is Insert, ViceHook's key to reload all plugins. While the menu is open these keys
don't reach the game or ViceMenu.

## Source
- `src/core`: when a junction is stuck, the fix and the menu; no game code
- `src/vicehook`: calls into the game
- `src/overlay.*`: draws the debug view and the menu
- `src/mod.*`, `src/plugin.cpp`: what happens each frame. To add a menu command, add a line to `Mod::buildMenu`
- `build.sh` runs the tests and builds with zig; `CMakeLists.txt` is for Visual Studio (not tried)

## Credits and license
What the junction natives do was worked out by the [rage.tools](https://github.com/ragetools/vi-natives) project. The
layout of a node's data is from [Wait Your Turn](https://github.com/dydrmr/WaitYourTurn).

MIT, see `LICENSE`. `SDK/` is from [ViceHook](https://github.com/0x000NULL/vicehook) by Ethan Aldrich and keeps its own
terms, see `NOTICE.md`.
