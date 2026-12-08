# Cheats

WiiStation runs PlayStation cheat codes (GameShark codes) from DuckStation's cheat files.
No cheats come with WiiStation.

## 1. Put the cheat files on the card

1. Get the cheat files from https://github.com/duckstation/chtdb (Code > Download ZIP).
2. Copy the files of its `cheats/` folder to `sd:/wiistation/cheats/` (or `usb:/wiistation/cheats/`).
   You can copy only the games you have.

Each file has the name of the game's serial: `SLUS-01251.cht` is Final Fantasy IX disc 1.
Current ISO > Show ISO Info shows the serial of the game. WiiStation looks on the USB device first,
then on the SD card. A game with more discs has one file for each disc.

## 2. Turn cheats on

1. Load the game.
2. Open the menu, then **Current ISO > Cheats**. The page shows the name of the game, with its disc ID
   under it.
3. The first row, **Cheats**, is the switch for all cheats. Push A to set it to **On**.
   To keep it on after a restart, use Save Settings.
4. The rows below are the cheats of the game, in groups. Push A on a group to open or close it.
5. Push A on a cheat to turn it on or off.
   - A cheat with options shows its options under it when it is on. Push A on an option to choose it.
     The chosen option shows **Selected**.
   - A cheat with a number shows a **Value** row. Push A on it to open the Value page: push A on - or +
     to change the number by 1, and hold A to change it faster. B or **Done** keeps the number.
6. The strip at the bottom shows the cheat's description, its state, its choices and how it runs
   (every frame, or once).

WiiStation keeps the cheats that you turned on in `wiistation/cheats/enabled/SERIAL.txt`, one line for
each cheat. They run each time you play that game while the Cheats switch is On.

When cheats run, the status box of the main menu says **Cheats on**, and a save state that you make
then is marked as made with cheats.

A row that says **Can't run** uses a code type that WiiStation does not run yet.

## 3. Cheats and achievements

- With **Achievements = Official** (RetroAchievements with your account), no cheat runs. The first row of
  the Cheats page and the status box say **Cheats off: Official achievements**. You can still turn
  cheats on and off in the list: they run when you change to another achievements mode.
- To let cheats run in Official mode, set `OfficialCheats = 1` in `wiistation/settings.ini`.
  This setting is only in the settings file, not in the menu. WiiStation uses Casual rules in Official
  mode.
- No cheat runs while RetroAchievements Hardcore is on, also with `OfficialCheats = 1`.
- In the Custom, Test and Local modes, cheats run as usual.

When you change the achievements mode in the menu, the cheats stop or start when the game continues.

## 4. Settings

| Key | Values | Default | What it does |
|---|---|---|---|
| `Cheats` | 0, 1 | 0 | The switch on the first row of the Cheats page. 1 = the cheats that you turned on run. |
| `OfficialCheats` | 0, 1 | 0 | Settings file only. 1 = cheats also run in Official achievements mode (never in Hardcore). |

Both are in `wiistation/example_settings.ini` and in SETTINGS.md.
