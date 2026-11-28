#!/usr/bin/env python3
"""Writes the movie chains of the 2026-11-18 integration run: movies_<A..E>[_ach].txt.
usage: gen_movies_1118.py ACH   (ACH is the settings added to every line, e.g. "Achievements=3 AchievementSpectator=1", or "")"""
import sys
ach = sys.argv[1] if len(sys.argv) > 1 else ""
suffix = "_ach" if ach else "_off"
G = {  # name: (vblanks, movie file, settings, folder, cue)
 "ape": (7200, "ape_escape_play", "ControllerType=1", "Ape Escape", "Ape Escape [U] [SCUS-94423].cue"),
 "ape_l1": (14167, "finish_lvl1_play", "ControllerType=1 PadType2=1", "Ape Escape", "Ape Escape [U] [SCUS-94423].cue"),
 "ape_l1w": (7861, "finish_lvl1_wii_play", "ControllerType=1 GpuTiming=1 FrameRate=1 PadType2=1", "Ape Escape", "Ape Escape [U] [SCUS-94423].cue"),
 "cbash": (7200, "crash_bash_play", "ControllerType=0", "Crash Bash", "Crash Bash [U] [SCUS-94570].cue"),
 "cbash2": (7200, "crash_short_play", "ControllerType=0 PadType2=1", "Crash Bash", "Crash Bash [U] [SCUS-94570].cue"),
 "bomb": (14160, "bomberman_party_edition_usa_play", "ControllerType=0 PadType2=1", "Bomberman - Party Edition (USA)", "Bomberman - Party Edition (USA).cue"),
 "crash3": (10800, "crash_bandicoot_3_warped_play", "ControllerType=0", "Crash Bandicoot 3 - Warped", "Crash Bandicoot 3 - Warped [U] [SCUS-94244].cue"),
 "ff7": (7200, "final_fantasy_vii_1_play", "ControllerType=0", "Final Fantasy VII/Final Fantasy VII 1", "Final Fantasy VII [U] [Disc 1] [SCUS-94163].cue"),
 "gex2": (7200, "gex2_quest_pointer_play", "ControllerType=0 PadType2=1", "Gex 2 - Enter the Gecko", "Gex 2 - Enter the Gecko [NTSC-U] [SLUS-00598].ccd"),
 "gt2": (14400, "gran_turismo_2_simulation_mode_v1_2_play", "ControllerType=0 PadType2=1", "Gran Turismo 2 (Simulation Mode) (v1.2)", "Gran Turismo 2 (Simulation Mode) (v1.2).cue"),
 "sr": (14161, "legacy_of_kain_soul_reaver_u_play", "ControllerType=0 PadType2=1", "Legacy of Kain - Soul Reaver [U]", "Legacy of Kain - Soul Reaver [U] [SLUS-00708].cue"),
 "spyro": (14400, "spyro_the_dragon_play", "ControllerType=0", "Spyro the Dragon", "Spyro the Dragon [NTSC-U] [SCUS-94228].cue"),
 "spyro_t": (14400, "spyro_tornado_play", "ControllerType=0 PadType2=1", "Spyro the Dragon", "Spyro the Dragon [NTSC-U] [SCUS-94228].cue"),
 "spyro2": (14163, "spyro_the_dragon_2_ripto_s_rage_play", "ControllerType=0 PadType2=1", "Spyro the Dragon 2 - Ripto's Rage", "Spyro the Dragon 2 - Ripto's Rage [NTSC-U] [SCUS-94425].ccd"),
 "spyro3": (14400, "spyro_the_dragon_3_year_of_the_dragon_usa_rev_1_play", "ControllerType=0 PadType2=1", "Spyro the Dragon 3 - Year of the Dragon (USA) (Rev 1)", "Spyro - Year of the Dragon (USA) (Rev 1).cue"),
 "vagrant": (14400, "vagrant_story_usa_play", "ControllerType=0 PadType2=1", "Vagrant Story (USA)", "Vagrant Story (USA).cue"),
 "ctr": (14400, "crash_team_racing_play", "ControllerType=0 PadType2=1", "Crash Team Racing", "Crash Team Racing [U] [SCUS-94426].cue"),
 "tiger": (14760, "tiger_temple_play", "ControllerType=0 PadType2=1 gpuPlugin=2", "Crash Team Racing", "Crash Team Racing [U] [SCUS-94426].cue"),
 "dino2": (28800, "dino2_readback_play", "ControllerType=0 PadType2=1", "Dino Crisis 2 (USA)", "Dino Crisis 2 (USA).cue"),
 "crash3l": (35835, "crash3_long_play", "ControllerType=0 PadType2=1", "Crash Bandicoot 3 - Warped", "Crash Bandicoot 3 - Warped [U] [SCUS-94244].cue"),
 "ctr4": (35761, "ctr_vs4_play", "ControllerType=0 PadType1=4 PadMirror=1 PadAutoAssign=0 PadType2=0 PadType3=1 PadType4=0 PadType5=0 PadType6=0", "Crash Team Racing", "Crash Team Racing [U] [SCUS-94426].cue"),
 "spyro_l": (36000, "spyro_long_play", "ControllerType=0 PadType2=1", "Spyro the Dragon", "Spyro the Dragon [NTSC-U] [SCUS-94228].cue"),
}
SETS = {"A": ["ape", "ape_l1", "ape_l1w", "cbash", "cbash2"],
        "B": ["bomb", "crash3", "ff7", "gex2", "gt2"],
        "C": ["sr", "spyro", "spyro_t", "spyro2", "spyro3"],
        "D": ["vagrant", "ctr", "tiger", "dino2"],
        "E": ["crash3l", "ctr4", "spyro_l"]}
for s, names in SETS.items():
    out = ["CHAIN", f"# 2026-11-18 integration: every recorded movie, set {s}, achievements: {ach or 'off'}"]
    for n in names:
        v, mv, st, folder, cue = G[n]
        if "PadAutoAssign=0" not in st:
            st = "PadAutoAssign=1 " + st
        out += [f"{v} sd:/wiistation/{mv}.txt {st} {ach}".rstrip(), f"sd:/wiistation/isos/{folder}", cue]
    open(f"movies_{s}{suffix}.txt", "w", newline="\n").write("\n".join(out) + "\n")
