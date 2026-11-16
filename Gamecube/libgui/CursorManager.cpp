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

namespace menu {

Cursor::Cursor()
		: currentFrame(0),
		  cursorList(0),
		  cursorX(0.0f),
		  cursorY(0.0f),
		  cursorRot(0.0f),
		  imageCenterX(12.0f),
		  imageCenterY(4.0f),
		  foundComponent(0),
		  hoverOverComponent(0),
		  pressed(false),
		  frameSwitch(true),
		  clearInput(true),
		  freezeAction(false),
		  buttonsPressed(0),
		  activeChan(-1)
{
	for (int i = 0; i < 4; i++)
	{
		multiX[i] = multiY[i] = multiRot[i] = 0.0f;
		multiValid[i] = multiPressed[i] = false;
		multiHover[i] = 0;
	}
	pointerImage = new menu::Image(CursorPointTexture, 40, 56, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
	grabImage = new menu::Image(CursorGrabTexture, 40, 44, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
}

Cursor::~Cursor()
{
	delete pointerImage;
	delete grabImage;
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
#ifdef HW_RVL
	WPADData* wiiPad = Input::getInstance().getWpad();
	for (int i = 0; i < 4; i++)
	{
		multiValid[i] = wiiPad[i].ir.valid && wiiPad[i].err == WPAD_ERR_NONE;
		if (!multiValid[i])
		{
			multiHover[i] = NULL;
			continue;
		}
		multiX[i] = screenMode ? wiiPad[i].ir.x*848/640 - 104 : wiiPad[i].ir.x;
		multiY[i] = wiiPad[i].ir.y;
		multiRot[i] = wiiPad[i].ir.angle;
		multiPressed[i] = (wiiPad[i].btns_h & (WPAD_BUTTON_A | WPAD_BUTTON_B)) != 0;

		Component *hit = NULL;
		for (std::vector<CursorEntry>::iterator it = cursorList.begin(); it != cursorList.end(); ++it)
		{
			float box[4];
			if (currentFrame != (*it).frame || !pointerBox(*it, box))
				continue;
			if (multiX[i] > box[0] && multiX[i] < box[1] && multiY[i] > box[2] && multiY[i] < box[3] &&
			    (*it).comp->getType() == Component::TYPE_BUTTON)
				hit = (*it).comp;
		}
		if (!hit)
			multiHover[i] = NULL;
		else if (hit != multiHover[i] && Focus::getInstance().pointAt(Focus::SRC_WII + i, hit))
			multiHover[i] = hit;
	}
#endif
}

void Cursor::updateCursor()
{
	if (!Focus::getInstance().sharedNow())
	{
		updateMulti();
		return;
	}
	for (int i = 0; i < 4; i++)
	{
		multiValid[i] = false;
		multiHover[i] = NULL;
	}
	if (hoverOverComponent) hoverOverComponent->setFocus(false);
	if(frameSwitch) 
	{
		setCursorFocus(NULL);
		clearInput = true;
		frameSwitch = false;
	}

#ifdef HW_RVL
	WPADData* wiiPad = Input::getInstance().getWpad();
	for (int i = 0; i < 4; i++)
	{
	//cycle through all 4 wiimotes
	//take first one pointing at screen
	//if (aimed at screen): set cursorX, cursorY, cursorRot, clear focusActive
		if(wiiPad[i].ir.valid && wiiPad[i].err == WPAD_ERR_NONE)
		{
			if(activeChan != i)
			{
				//clear previous cursor state here
				previousButtonsPressed[i] = wiiPad[i].btns_h;
				activeChan = i;
//				clearInput = false;
			}
			else
			{
				if(clearInput) 
				{
					previousButtonsPressed[i] = wiiPad[i].btns_h;
				}
				clearInput = false;
			}
			if(screenMode)	cursorX = wiiPad[i].ir.x*848/640 - 104;
			else			cursorX = wiiPad[i].ir.x;
			cursorY = wiiPad[i].ir.y; 
			cursorRot = wiiPad[i].ir.angle;
			buttonsPressed = (wiiPad[i].btns_h ^ previousButtonsPressed[i]) & wiiPad[i].btns_h;
			previousButtonsPressed[i] = wiiPad[i].btns_h;
			pressed = (wiiPad[i].btns_h & (WPAD_BUTTON_A | WPAD_BUTTON_B)) ? true : false;
			Focus::getInstance().setFocusActive(false);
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
	}
#endif
	//if not: clear cursorX, cursorY, cursorRot, set focusActive
	cursorX = cursorY = cursorRot = 0.0f;
	setCursorFocus(NULL);
	Focus::getInstance().setFocusActive(true);
	activeChan = -1;
}

void Cursor::setCursorFocus(Component* component)
{
	int buttonsDown = 0;
	//int focusDirection = 0;
	Component* newHoverOverComponent = NULL;

#ifdef HW_RVL
	if (buttonsPressed & WPAD_BUTTON_A) buttonsDown |= Focus::ACTION_SELECT;
	if (buttonsPressed & WPAD_BUTTON_B) buttonsDown |= Focus::ACTION_BACK;
#endif
	if (freezeAction) buttonsDown = 0;
	if (component) newHoverOverComponent = Focus::getInstance().pressOn(component, 0/*focusDirection*/, buttonsDown);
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

void Cursor::drawPointer(Graphics& gfx, float x, float y, float rot, bool grab)
{
	int width, height;
	gfx.enableBlending(true);
	gfx.setTEV(GX_REPLACE);

	gfx.setDepth(-10.0f);
	gfx.newModelView();
	gfx.rotate(rot);
	gfx.translate(-imageCenterX, -imageCenterY, 0.0f);
	gfx.translateApply(x, y, 0.0f);
	gfx.loadModelView();
	gfx.loadOrthographic();

	if(grab)
	{
		grabImage->activateImage(GX_TEXMAP0);
		width = 40;
		height = 44;
	}
	else
	{
		pointerImage->activateImage(GX_TEXMAP0);
		width = 40;
		height = 56;
	}
	gfx.drawImage(0, 0, 0, width, height, 0.0, 1.0, 0.0, 1.0);
}

void Cursor::drawCursor(Graphics& gfx)
{
	if(cursorX > 0.0f || cursorY > 0.0f)
		drawPointer(gfx, cursorX, cursorY, cursorRot, pressed);
	for (int i = 0; i < 4; i++)
		if (multiValid[i])
			drawPointer(gfx, multiX[i], multiY[i], multiRot[i], multiPressed[i]);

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
