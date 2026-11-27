"""make_cov_probe.py OUT.txt -- writes the coverage probe chain: every candidate input for the
reference set, one short line each, so a PROBES=cov run gives per-game block coverage and
cov_pick.py can choose the smallest set (TEST_METHOD.md section 9)."""
import sys

T = "sd:/wiistation/isos/Tests/"
GAMES = "sd:/wiistation/isos/"
none = "sd:/wiistation/none.txt"
pad = "PadAutoAssign=1 ControllerType=0"
rows = []  # (vblanks, input+settings, folder, file)


def add(v, opts, folder, fil):
    rows.append((v, opts, folder, fil))


# the 10 lines of ref_gate.txt, same settings
spy = (GAMES + "Spyro the Dragon", "Spyro the Dragon [NTSC-U] [SCUS-94228].cue")
add(1800, "sd:/wiistation/spyro_title.txt gpuPlugin=2", *spy)
add(1800, "sd:/wiistation/spyro_title.txt gpuPlugin=0", *spy)
add(1800, "sd:/wiistation/spyro_title.txt gpuPlugin=1", *spy)
add(600, "sd:/wiistation/spyro_title.txt Core=1", *spy)
add(2400, "sd:/wiistation/crash3_long_play.txt PadAutoAssign=1 ControllerType=0 PadType2=1",
    GAMES + "Crash Bandicoot 3 - Warped", "Crash Bandicoot 3 - Warped [U] [SCUS-94244].cue")
add(1800, none, GAMES + "Final Fantasy VII/Final Fantasy VII 1", "Final Fantasy VII [U] [Disc 1] [SCUS-94163].cue")
add(900, none + " " + pad, GAMES + "Rayman (USA)", "Rayman (USA).cue")
add(600, none + " " + pad, GAMES + "Formats/Medievil [CHD]", "Medievil [U] [SCUS-94227].chd")
add(300, none + " PadAutoAssign=1 ControllerType=1", GAMES + "Formats/Frogger (USA) [PBP]", "Frogger (USA).pbp")
add(300, none + " PadAutoAssign=1 ControllerType=1", GAMES + "Formats/Frogger (USA) [ISO]", "Frogger (USA).iso")
# the other disc formats
for tag, fil in (("CBN", "Frogger (USA).cbn"), ("CCD", "Frogger (USA).ccd"), ("MDS", "Frogger (USA).mds"),
                 ("TOC", "Frogger (USA).toc"), ("CUE1", "Frogger (USA).cue")):
    add(300, "", GAMES + "Formats/Frogger (USA) [%s]" % tag, fil)
# CPU, DMA, timers, I/O tests (HLE BIOS, no disc)
for name, exe in (("cop", "cop"), ("code-in-io", "code-in-io"), ("timers", "timers"), ("chain-looping", "chain-looping"),
                  ("chopping", "chopping"), ("dpcr", "dpcr"), ("otc-test", "otc-test"), ("access-time", "access-time"),
                  ("io-access-bitwidth", "io-access-bitwidth")):
    add(600, "", T + "ps1t_" + name, exe + ".exe")
# SPU, MDEC, CD, pad tests
for name, exe in (("spu-test", "test"), ("spu-memory-transfer", "memory-transfer"), ("spu-ram-sandbox", "ram-sandbox"),
                  ("spu-stereo", "stereo"), ("mdec-4bit", "4bit"), ("mdec-frame-24bit-dma", "frame-24bit-dma"),
                  ("mdec-frame-15bit", "frame-15bit"), ("cdrom-getloc", "getloc"), ("cdrom-timing", "timing"),
                  ("cdrom-disc-swap", "disc-swap"), ("input-pad", "pad")):
    add(400, "", T + "ps1t_" + name, exe + ".exe")
# GPU tests under each plugin (a GPU line is 300 vblanks; Soft Fast 0, Soft Timed 1, OpenGX 2)
for name in ("transparency", "triangle", "quad", "rectangles", "lines", "texture-flip", "texture-overflow",
             "uv-interpolation", "clipping", "clut-cache", "mask-bit", "bandwidth", "gp0-e1", "vram-to-vram-overlap"):
    for plug in (0, 1, 2):
        add(300, "gpuPlugin=%d" % plug, T + "ps1t_" + name, name + ".exe")
# GTE on both cores
add(3000, "", T + "ps1t_test-all", "test-all.exe")
add(3000, "Core=1", T + "ps1t_test-all", "test-all.exe")
# memory cards (BIOS file calls, real BIOS and HLE), PadTest DX state save/load
add(1500, "sd:/wiistation/card_io_bios.txt " + pad + " gpuPlugin=0 BiosDevice=1", T + "card_io", "card_io.exe")
add(1500, "sd:/wiistation/card_io_hle.txt " + pad + " gpuPlugin=0 BiosDevice=0", T + "card_io", "card_io.exe")
add(300, "sd:/wiistation/statecheck_padtest.txt " + pad, T + "PadTestDX", "padtest.cue")
# real BIOS boot and a second CCD disc
add(900, none + " " + pad + " BiosDevice=1 BootThruBios=1", GAMES + "Rayman (USA)", "Rayman (USA).cue")

# at most 30 games per chain file: each game leaves a 1 MiB vram_NN.bin and a cov_NN.bin on the SD image
PER = 30
base = sys.argv[1].rsplit(".", 1)[0]
for n in range(0, len(rows), PER):
    with open("%s%d.txt" % (base, n // PER + 1), "w", newline="\n") as f:
        f.write("CHAIN\n# coverage probe part %d: candidate inputs for the reference set (scripts/make_cov_probe.py)\n" % (n // PER + 1))
        for v, o, folder, fil in rows[n:n + PER]:
            f.write("%d%s\n%s\n%s\n" % (v, (" " + o) if o else "", folder, fil))
print(len(rows), "lines in", (len(rows) + PER - 1) // PER, "files")
