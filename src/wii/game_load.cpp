/* game_load.h: loading a game picked in the explorer (moved out of FileBrowserFrame.cpp). */
#include <string.h>
#include "game_load.h"
#include "../core/psxcommon.h"			/* Config */
#include "wiiSXconfig.h"			/* DYNACORE_DYNAREC_OLD */
extern "C" {
#include "../features/disc/database.h"		/* AUTO_FIX_QUADS_AS_2TRIANGLES */
}

int loadISO(fileBrowser_file*);			/* GamecubeMain.cpp */
extern char CdromId[10];

static void CheckGameR3000AutoFix(void)
{
    Config.pR3000Fix = 0;
    if (Config.Cpu != DYNACORE_DYNAREC_OLD)
    {
        return;
    }

    int autoFixR3000Len = 8;
    char autoFixR3000JR[autoFixR3000Len][10] = {
         "SLES00037" // Alone in the Dark - Jack is Back
        ,"SLPS00141"
        ,"SLUS00239"

        ,"SLUS00590" // Need for Speed - V-Rally
        ,"SLES00250"
        ,"SLPS01149"
        ,"SLPS91099"
        ,"SLPS91430"
    };

    int i;
    for (i = 0; i < autoFixR3000Len; i++)
    {
        if (strcmp(CdromId, autoFixR3000JR[i]) == 0) {
            Config.pR3000Fix = 1;
            break;
        }
    }

    autoFixR3000Len = 2;
    char autoFixR3000LW[autoFixR3000Len][10] = {
         "SLUS01005" // Supercross 2000
        ,"SLES02373"
    };
    for (i = 0; i < autoFixR3000Len; i++)
    {
        if (strcmp(CdromId, autoFixR3000LW[i]) == 0) {
            Config.pR3000Fix = 2;
            break;
        }
    }

    autoFixR3000Len = 2;
    char autoFixR3000SRA[autoFixR3000Len][10] = {
         // Hot Wheels Turbo Racing
         "SLUS00964" // for NTSC-U,
        ,"SLES02198" // for PAL
    };
    for (i = 0; i < autoFixR3000Len; i++)
    {
        if (strcmp(CdromId, autoFixR3000SRA[i]) == 0) {
            Config.pR3000Fix = 3;
            break;
        }
    }

    autoFixR3000Len = 2;
    char autoFixR3000SLL[autoFixR3000Len][10] = {
         // Blast chamber
         "SLUS00219" // for NTSC,
        ,"SLES00476" // for PAL
    };
    for (i = 0; i < autoFixR3000Len; i++)
    {
        if (strcmp(CdromId, autoFixR3000SLL[i]) == 0) {
            Config.pR3000Fix = 4;
            break;
        }
    }
}

int gameLoad(fileBrowser_file *file)
{
	int ret = loadISO(file);
	if (!ret)
	{
		// Switches for painting textured quads as 2 triangles (small glitches, but better shading!)
		// This function has been automatically started in soft.c and dwActFixes have been determined in gpu code, so need to set it here
		Config.hacks.dwActFixes |= AUTO_FIX_QUADS_AS_2TRIANGLES;
		// auto recJR => psxJR for some game
		CheckGameR3000AutoFix(); // call to check pR3000A autoFix (Supercross 2000, etc.)
	}
	return ret;
}
