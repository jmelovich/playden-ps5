# Spike A: can Valve's own Steam Input run in a Playden game?

Private fork notes, not for upstream. Console: CFI-2015, FW 13.20, Playden 0.12.0, SteamController-PS5 1.6.3-experimental.

## What is already in place

- **The controller reaches Wine as a real HID device.** prospero-win patch 0990: with Controller = *PlayStation
  controller* (`WINE_PS5_PAD=dualshock4`), winebus makes a wired DualShock 4 (054c:09cc) with real input, feature and
  output reports. Steam Input supports exactly this device. In the default *Xbox controller* mode it is an Xbox 360 pad
  (045e:028e, patch 0951).
- **Valve's code runs beside the game.** Steam features = *Online* starts `tools/steam-host` (steam.exe) in a second
  process on the game's Wine server.
- **Playden has its own Steam Input**, but only the offline kind. `src/runtime/steam_input.cpp` feeds a game's
  Steam Input action map to the gbe_fork emulator (setting "Steam Input / Game's own"). It has no remapping and no
  community configs.

## Why the online mode doesn't give us Steam Input

`tools/steam-host/win/host.c` loads **only `steamclient64.dll`**. It signs in and pumps callbacks. It does not run
steam.exe, steamui.dll or steamwebhelper, and Playden's docs say the Steam overlay does not run on the PS5. Steam's
controller configurator is part of the Big Picture/overlay UI, so it is not there.

Still unknown: whether steamclient64.dll does any controller enumeration or ISteamInput mapping by itself without the
full client. If it does, a layout made on a PC (cloud-synced per game and controller type) could apply on the PS5 with
no UI. If it does not, Valve's Steam Input is out of reach without running the whole Steam UI under Zink.

## The test (needs the console free)

Launching a game closes the running one, so this waits until the console is not in use.

1. On a PC with the same account, give a game a distinctive Steam Input layout for a **PS4 controller** (e.g. swap
   Cross and Circle). Choose a game that uses ISteamInput, or one that Steam Input works with through XInput emulation.
2. On the PS5, set that game to Controller = PlayStation controller and Steam features = Online, then launch it.
3. Read, over FTP: the bottle's `C:\playden\steam-host.log`, and any `logs\controller*.txt` in
   `/data/playden/steam-client/client/`.
4. Pass = the swap happens in game, or the controller logs show the DS4 being enumerated. Fail = no controller logs,
   and the game sees the raw DS4.

The same question can be answered on a Linux PC without the console: run host.c's loader under upstream Wine with a
DS4 plugged in.

## Limits even if it passes

- The Steam Controller reaches Wine as a **DualSense/DS4**, because SteamController-PS5 converts it. Steam would offer
  PS4 layouts, not Steam Controller ones. Getting Steam Controller layouts needs the raw controller passed through as a
  28DE HID device: a side channel from the payload into a new winebus device (plan B1).
- There is no in-game UI to configure layouts. They would have to be made on a PC.

So plan B (our own mapper and overlay in the title, reading raw controller state from the payload) is still the
main path. A only decides whether Valve's mapping engine can be reused behind it.
