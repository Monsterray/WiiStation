/**
 * Wii64 - CursorManager.cpp
 * Copyright (C) 2009 sepp256
 *
 * Wii64 homepage: http://www.emulatemii.com
 * email address: sepp256@gmail.com
 *
 *
 * This program is free software; you can redistribute it and/
 * or modify it under the terms of the GNU General Public Li-
 * cence as published by the Free Software Foundation; either
 * version 2 of the Licence, or any later version.
 *
 * This program is distributed in the hope that it will be use-
 * ful, but WITHOUT ANY WARRANTY; without even the implied war-
 * ranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public Licence for more details.
 *
**/

#include "CursorManager.h"
#include "InputManager.h"
#include "FocusManager.h"
#include "Button.h"
#include "GraphicsGX.h"
#include "Image.h"
#include "resources.h"
#include "IPLFont.h"
#include "Frame.h"
#include "FocusMarks.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include "../../wii/mem2_manager.h"
}
extern "C" void SysPrintf(const char *fmt, ...);
extern GXTexRegion texCacheRegionS[8];	/* GraphicsGX.cpp: the menu's texture cache region */

namespace menu {

Cursor::Cursor()
		: currentFrame(0),
		  cursorList(0),
		  cursorX(0.0f),
		  cursorY(0.0f),
		  cursorRot(0.0f),
		  hoverOverComponent(0),
		  aHeld(false),
		  bHeld(false),
		  frameSwitch(true),
		  clearInput(true),
		  freezeAction(false),
		  buttonsPressed(0),
		  activeChan(-1),
		  multiMask(0)
{
	for (int i = 0; i < 4; i++)
		multiHover[i] = 0;
	artTried = artOk = fontOk = false;
	memset(&art, 0, sizeof art);
	memset(&font, 0, sizeof font);
	memset(hands, 0, sizeof hands);
}

Cursor::~Cursor()
{
	for (int c = 0; c < MARK_COLORS; c++)
		for (int p = 0; p < PA_POSES; p++)
			for (int v = 0; v < 2; v++)
			{
				delete hands[c][p][v].img;
				if (hands[c][p][v].tex) _mem2_free(hands[c][p][v].tex);
			}
	pa_free(&art);
	pa_font_free(&font);
}

/* HBC saves the System Menu's cursor art at one of PA_MENU_PATHS (PointerArt.h); it is a few KB
 * (8 KB on the consoles seen), so a bigger file is not it. Nintendo's file: read from the user's
 * card, never shipped. */
#define MENU_CURSOR_MAX 65536

/* Once, on the first draw: the Wii Menu's hands from the SD card (HBC 1.16.2's folder, then the
 * old one), else the built-in ones. Any failure is the fallback, with one log line saying why. */
void Cursor::loadArt()
{
	static const char *const paths[PA_MENU_NPATHS] = PA_MENU_PATHS;
	char why[96] = "no cursor.ash in sd:/wiimenu/pointer or sd:/mii";

	artTried = true;
#ifdef POINTER_TEST_NO_ART   /* a test build only (wsx.sh build debug "<light's flags> -DPOINTER_TEST_NO_ART"): the drawn arrow */
	SysPrintf("pointers: no hands (POINTER_TEST_NO_ART): the drawn arrow\n");
	return;
#endif
	for (int k = 0; k < PA_MENU_NPATHS && !artOk; k++)
	{
		FILE *f = fopen(paths[k], "rb");
		if (!f)
			continue;
		u8 *file = NULL;
		size_t size = 0;
		fseek(f, 0, SEEK_END);
		long len = ftell(f);
		fseek(f, 0, SEEK_SET);
		if (len > 0 && len <= MENU_CURSOR_MAX)
		{
			file = (u8*)malloc((size_t)len);
			if (file && fread(file, 1, (size_t)len, f) == (size_t)len) size = (size_t)len;
			else { free(file); file = NULL; }
		}
		fclose(f);
		if (!file)
			snprintf(why, sizeof why, "%s is empty, too big or unreadable", paths[k]);
		else
		{
			char bad[80] = "";
			if (pa_load_menu(&art, file, size, bad, sizeof bad) == 0)
			{
				artOk = true;
				SysPrintf("pointers: the Wii Menu's hands from %s\n", paths[k]);
			}
			else
				snprintf(why, sizeof why, "%s: %s", paths[k], bad);
			free(file);
		}
	}
	if (!artOk)
	{
		char why2[96] = "";
		if (pa_load_builtin(&art, HandArtData, HandArtData_length, why2, sizeof why2) == 0)
		{
			artOk = true;
			SysPrintf("pointers: built-in hands (%s)\n", why);
		}
		else
			SysPrintf("pointers: no hands: %s\n", why2);
	}
	char why3[96] = "";
	fontOk = pa_font_load(&font, SeatFontData, SeatFontData_length, why3, sizeof why3) == 0;
	if (!fontOk) SysPrintf("pointers: no seat labels: %s\n", why3);
}

/* The hand of one seat color in one pose, with the label on its palm. Made on first use (about a
 * millisecond: compose, label, GX tiling of 72x72 pixels), kept, and made again only when the
 * label changes. */
Image* Cursor::handImage(int color, int pose, const char *label)
{
	if (color < 0 || color >= MARK_COLORS) color = 0;
	if (!artTried) loadArt();
	if (!artOk || pose < 0 || pose >= PA_POSES) return NULL;
	if (!label) label = "";
	HandSlot &slot = hands[color][pose][label[0] ? 1 : 0];
	if (slot.img && !strncmp(slot.label, label, sizeof slot.label - 1))
		return slot.img;
	const PaPose &p = art.pose[pose];
	const MarkColor &mc = markColors[color];
	const size_t bytes = (size_t)p.w * p.h * 4;
	u8 *rgba = (u8*)malloc(bytes);
	u8 *tex = (u8*)_mem2_memalign(32, (uint32_t)bytes);
	if (!rgba || !tex)
	{
		free(rgba);
		if (tex) _mem2_free(tex);
		return slot.img;
	}
	pa_hand(&art, fontOk ? &font : NULL, pose, label, mc.r, mc.g, mc.b, rgba);	/* the seat number on its back */
	pa_to_gx(rgba, p.w, p.h, tex);
	free(rgba);
	DCFlushRange(tex, (u32)bytes);
	/* The GP caches texels by address, and the freed one's address can be handed out again: the
	 * menu's convention when a texture's texels change (IPLFont, MessageBox) */
	GX_InvalidateTexRegion(&texCacheRegionS[0]);
	delete slot.img;
	if (slot.tex) _mem2_free(slot.tex);
	slot.tex = tex;
	slot.img = new menu::Image(tex, p.w, p.h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
	snprintf(slot.label, sizeof slot.label, "%s", label);
	return slot.img;
}

void Cursor::updateMulti()
{
	if (hoverOverComponent) hoverOverComponent->setFocus(false);
	hoverOverComponent = NULL;
	cursorX = cursorY = cursorRot = 0.0f;
	activeChan = -1;
	if (frameSwitch)
	{
		for (int i = 0; i < 4; i++) multiHover[i] = NULL;
		frameSwitch = false;
	}
	const Input &in = Input::getInstance();
	multiMask = mark_pointers(in.aimedMask(), 1);
	for (int i = 0; i < 4; i++)
	{
		if (!(multiMask & (1u << i)))
		{
			multiHover[i] = NULL;
			continue;
		}
		const Input::Pointer &p = in.pointer(i);
		Component *hit = NULL;
		for (std::vector<CursorEntry>::iterator it = cursorList.begin(); it != cursorList.end(); ++it)
		{
			float box[4];
			if (currentFrame != (*it).frame || !pointerBox(*it, box))
				continue;
			if (p.x > box[0] && p.x < box[1] && p.y > box[2] && p.y < box[3] &&
			    (*it).comp->getType() == Component::TYPE_BUTTON)
				hit = (*it).comp;
		}
		if (!hit)
			multiHover[i] = NULL;
		else if (hit != multiHover[i] && Focus::getInstance().pointAt(Focus::SRC_WII + i, hit))
			multiHover[i] = hit;
	}
}

void Cursor::updateCursor()
{
	if (!Focus::getInstance().sharedNow())
	{
		Focus::getInstance().setPointer(-1);   /* each remote's pointer is its own focus here */
		updateMulti();
		return;
	}
	multiMask = 0;
	for (int i = 0; i < 4; i++)
		multiHover[i] = NULL;
	if (hoverOverComponent) hoverOverComponent->setFocus(false);
	if(frameSwitch)
	{
		setCursorFocus(NULL);
		clearInput = true;
		frameSwitch = false;
	}

	/* The first remote aimed at the screen runs the cursor; Focus hears of it (setPointer: the focus hides) */
	const Input &in = Input::getInstance();
	const int i = in.firstAimed();
	if (i >= 0)
	{
		const Input::Pointer &p = in.pointer(i);
		/* Buttons already down when a remote takes the cursor, or on the first frame after clearInputData, are no
		 * press */
		if (activeChan != i)
		{
			activeChan = i;
			buttonsPressed = 0;
		}
		else
		{
			buttonsPressed = clearInput ? 0 : p.down;
			clearInput = false;
		}
		cursorX = p.x;
		cursorY = p.y;
		cursorRot = p.rot;
		aHeld = (p.held & Input::PTR_A) != 0;
		bHeld = (p.held & Input::PTR_B) != 0;
		Focus::getInstance().setPointer(Focus::SRC_WII + i);
		if (hoverOverComponent)
		{
			hoverOverComponent->setFocus(false);
			hoverOverComponent = NULL;
		}
		std::vector<CursorEntry>::iterator iteration;
		for (iteration = cursorList.begin(); iteration != cursorList.end(); ++iteration)
		{
			float box[4];
			if (currentFrame != (*iteration).frame || !pointerBox(*iteration, box))
				continue;
			if(	(cursorX > box[0]) && (cursorX < box[1]) &&
				(cursorY > box[2]) && (cursorY < box[3]))
			{
				setCursorFocus((*iteration).comp);
				if (frameSwitch) break;
			}
		}
		if (!hoverOverComponent) setCursorFocus(currentFrame);
		return;
	}
	//if not: clear cursorX, cursorY, cursorRot, tell Focus there is none
	cursorX = cursorY = cursorRot = 0.0f;
	setCursorFocus(NULL);
	Focus::getInstance().setPointer(-1);
	activeChan = -1;
}

void Cursor::setCursorFocus(Component* component)
{
	int buttonsDown = 0;
	//int focusDirection = 0;
	Component* newHoverOverComponent = NULL;

	if (buttonsPressed & Input::PTR_A) buttonsDown |= Focus::ACTION_SELECT;
	if (buttonsPressed & Input::PTR_B) buttonsDown |= Focus::ACTION_BACK;
	if (freezeAction) buttonsDown = 0;
	if (buttonsDown && activeChan >= 0) Focus::getInstance().notePress(Focus::SRC_WII + activeChan);
	if (component) newHoverOverComponent = Focus::getInstance().pressOn(component, 0/*focusDirection*/, buttonsDown, activeChan >= 0 ? Focus::SRC_WII + activeChan : -1);
	if (newHoverOverComponent) 
	{
		if (hoverOverComponent) hoverOverComponent->setFocus(false);
		hoverOverComponent = newHoverOverComponent;
	}

}

/* Shown components only, and for a button only an active one: a hidden button, or one that
 * is not active, is never a pointer target. */
bool Cursor::pointerBox(const CursorEntry &entry, float box[4])
{
	Component *comp = entry.comp;

	if (!comp->isVisible())
		return false;
	if (comp->getType() == Component::TYPE_BUTTON)
	{
		Button *button = static_cast<Button*>(comp);
		if (!button->getActive())
			return false;
		box[0] = button->getX();
		box[1] = button->getX() + button->getWidth();
		box[2] = button->getY();
		box[3] = button->getY() + button->getHeight();
		return true;
	}
	box[0] = entry.xRange[0];
	box[1] = entry.xRange[1];
	box[2] = entry.yRange[0];
	box[3] = entry.yRange[1];
	return true;
}

void Cursor::drawPointer(Graphics& gfx, float x, float y, float rot, int pose, int color, const char* label)
{
	Image *image = handImage(color, pose, label);
	if (!image)
	{
		drawArrow(gfx, x, y, rot, color, label);
		return;
	}
	const PaPose &p = art.pose[pose];

	gfx.enableBlending(true);
	gfx.setTEV(GX_REPLACE);

	gfx.setDepth(-10.0f);
	gfx.newModelView();
	gfx.rotate(rot);
	int hx, hy;
	pa_anchor(&art, &hx, &hy);	/* one hotspot for every pose: the pointer does not jump */
	gfx.translate(-hx * art.scale, -hy * art.scale, 0.0f);
	gfx.translateApply(x, y, 0.0f);
	gfx.loadModelView();
	gfx.loadOrthographic();

	image->activateImage(GX_TEXMAP0);
	gfx.drawImage(0, 0, 0, (int)(p.w * art.scale + 0.5f), (int)(p.h * art.scale + 0.5f), 0.0, 1.0, 0.0, 1.0);
}

/* The arrow, tip at (0,0), in menu pixels: a head and a tail (two triangles), each as a white outline 2 px wide
 * and the seat color inside it. */
static const s8 arrowEdge[3][3][2] = {
	{{-2, -5}, {-2, 27}, {21, 18}},
	{{4, 20}, {12, 16}, {19, 30}}, {{4, 20}, {19, 30}, {11, 34}}
};
static const s8 arrowFill[3][3][2] = {
	{{0, 0}, {0, 24}, {17, 17}},
	{{6, 19}, {10, 17}, {16, 29}}, {{6, 19}, {16, 29}, {12, 31}}
};

void Cursor::drawArrow(Graphics& gfx, float x, float y, float rot, int color, const char* label)
{
	if (color < 0 || color >= MARK_COLORS) color = 0;
	const MarkColor &mc = markColors[color];
	const GXColor white = MC_WHITE;
	GXColor seat = MC_WHITE;	/* the seat color (FocusMarks.h markColors) */
	seat.r = mc.r;
	seat.g = mc.g;
	seat.b = mc.b;

	gfx.enableBlending(true);
	gfx.setTEV(GX_PASSCLR);
	gfx.setDepth(-10.0f);
	gfx.newModelView();
	gfx.rotate(rot);
	gfx.translateApply(x, y, 0.0f);
	gfx.loadModelView();
	gfx.loadOrthographic();
	gfx.setColor(white);
	for (int t = 0; t < 3; t++)
		gfx.fillTriangle(arrowEdge[t][0][0], arrowEdge[t][0][1], arrowEdge[t][1][0], arrowEdge[t][1][1],
				 arrowEdge[t][2][0], arrowEdge[t][2][1]);
	gfx.setColor(seat);
	for (int t = 0; t < 3; t++)
		gfx.fillTriangle(arrowFill[t][0][0], arrowFill[t][0][1], arrowFill[t][1][0], arrowFill[t][1][1],
				 arrowFill[t][2][0], arrowFill[t][2][1]);
	if (!label || !label[0])
		return;

	/* The seat label on a tag in the seat color, below the arrow (where (4,40) of the arrow lands after the turn),
	 * upright */
	const float a = rot * (float)M_PI / 180.0f, lx = 4.0f, ly = 40.0f;
	const int cx = (int)(x + lx * cosf(a) - ly * sinf(a)), cy = (int)(y + lx * sinf(a) + ly * cosf(a));
	const int w = 8 + 9 * (int)strlen(label);
	gfx.newModelView();
	gfx.loadModelView();
	gfx.setColor(white);
	gfx.fillRect(cx - w / 2 - 1, cy - 9, w + 2, 18);
	gfx.setColor(seat);
	gfx.fillRect(cx - w / 2, cy - 8, w, 16);
	IplFont::getInstance().drawInit(mc.dark ? MC_MARK_INK : MC_WHITE);
	IplFont::getInstance().drawString(cx, cy, (char*)label, 0.6f, true);
}

void Cursor::drawCursor(Graphics& gfx)
{
	const Input &in = Input::getInstance();
	/* Every hand in its remote's seat color with its seat number on the back ("1", "1A"; a remote with no seat: gray,
	 * "-"). A page with a focus per controller: each remote its own hand; a shared page: one cursor. */
	for (int i = 0; i < 4; i++)
		if (multiMask & (1u << i))
		{
			const Input::Pointer &p = in.pointer(i);
			drawPointer(gfx, p.x, p.y, p.rot, pa_pose_for(p.held & Input::PTR_A, p.held & Input::PTR_B),
				    p.seat, p.label);
		}
	if(cursorX > 0.0f || cursorY > 0.0f)
	{
		const bool seated = activeChan >= 0;
		drawPointer(gfx, cursorX, cursorY, cursorRot, pa_pose_for(aHeld, bHeld),
			    seated ? in.pointer(activeChan).seat : 0, seated ? in.pointer(activeChan).label : "-");
	}

/*	GXColor debugColor = (GXColor) {255, 100, 100, 255};
	IplFont::getInstance().drawInit(debugColor);
	char buffer[50];
	sprintf(buffer, "IR: %.2f, %.2f, %.2f",cursorX,cursorY,cursorRot);
	IplFont::getInstance().drawString((int) 320, (int) 240, buffer, 1.0, true);*/
}

void Cursor::addComponent(Frame* parentFrame, Component* component, float x1, float x2, float y1, float y2)
{
	CursorEntry entry;
	entry.frame = parentFrame;
	entry.comp = component;
	entry.xRange[0] = x1;
	entry.xRange[1] = x2;
	entry.yRange[0] = y1;
	entry.yRange[1] = y2;
	cursorList.push_back(entry);
}

void Cursor::moveComponent(Frame* parentFrame, Component* component,
                           float x1, float x2, float y1, float y2)
{
	std::vector<CursorEntry>::iterator iter;

	for(iter = cursorList.begin(); iter != cursorList.end(); ++iter)
	{
		if((*iter).frame == parentFrame && (*iter).comp == component)
		{
			(*iter).xRange[0] = x1;
			(*iter).xRange[1] = x2;
			(*iter).yRange[0] = y1;
			(*iter).yRange[1] = y2;
			break;
		}
	}
}

void Cursor::removeComponent(Frame* parentFrame, Component* component)
{
	std::vector<CursorEntry>::iterator iter;

	for(iter = cursorList.begin(); iter != cursorList.end(); ++iter)
	{
		if((*iter).frame == parentFrame && (*iter).comp == component)
		{
			cursorList.erase(iter);
			break;
		}
	}
}

void Cursor::setCurrentFrame(Frame* frame)
{
	currentFrame = frame;
	frameSwitch = true;
}

Frame* Cursor::getCurrentFrame()
{
	return currentFrame;
}

void Cursor::clearInputData()
{
	clearInput = true;
}

void Cursor::clearCursorFocus()
{
	if (hoverOverComponent) hoverOverComponent->setFocus(false);
	cursorX = cursorY = 0.0f;
}

void Cursor::setFreezeAction(bool freeze)
{
	freezeAction = freeze;
}

} //namespace menu 
