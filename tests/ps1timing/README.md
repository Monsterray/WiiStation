# PS1 timing test disc

Measures how long a PlayStation really takes: frames, instructions, memory, transfers, the drive, the sound chip,
and a game-like load of everything at once. Run it on a real console and in an emulator, and compare. `tests.def`
lists the 98 measurements. Written with PSn00bSDK; the registers are driven directly with the interrupts masked, so
no library is timed.

## On a console

1. `bash tests/ps1timing/build.sh` makes `build/ps1timing/ps1time.bin` + `.cue` (275 MB: the seek tests need the room).
2. Burn the **.cue** to a CD-R (74 or 80 minutes) at a low speed. It has a data and an audio track. Needs a console that
   runs burned discs.
3. Turn the TV down (the disc and sound tests play tones), start the disc and leave it alone for about 4 minutes.
4. It then shows its results as QR codes, 2 seconds each, over and over. Film two rounds with a phone, the code
   filling most of the picture. Nothing is written to a memory card.
5. Start (controller 1) runs the everything-at-once test for 10 more minutes; film the new codes after it.

Read the film: `python scripts/ps1timing.py film.mp4 --save tests/ps1timing/ref/scph9001.txt`. Run the disc three
times: a drive never takes the same time twice.

## In WiiStation

`bash scripts/ps1timing.sh NAME --dol X` runs it in Dolphin and prints it beside every file in `ref/`; `*` marks a
row that differs from the first one. `ref/duckstation.txt` is DuckStation 0.1-12442 (SCPH-1001 BIOS): a second
opinion, not the truth.

## What is known already (2026-12-22)

From github.com/AngryEmpathPS1/ps1-console-tests (`findings/`, real SCPH-9001 logs, pressed discs). Its author says an
AI wrote the tests and the analysis; the logs are the consoles' own output. In CPU cycles:

| Row | Real SCPH-9001 | Note |
|---|---|---|
| VID_FRAME_240P | 566,108 (59.827 Hz) | 263 lines of 3412.5 GPU clocks |
| VID_HBL_480I | 263 and 262 in turn | |
| CD_SECTOR_1X / 2X | 451,584 / 225,792 on average | single sectors +-32,000 |
| CD_INIT_1 | 70,560-77,174 | |
| CPU_NOP256_COLD | 5 more cycles for each 4 instructions | |
| CPU_LW_RAM / LW_ROM / LBU_CD | 5.1 / 24.9 / 8 more than a nop, each | |
| CD Pause | refused for up to 80 ms after ReadN | the disc tries again |

A first run on a console should agree with these; if it does not, suspect this program first.
Do not read a CPU_ row without taking CPU_EMPTY off.
