/**
 * Wii64 - IPLFont.h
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

#ifndef IPLFONT_H
#define IPLFONT_H

#include "GuiTypes.h"

namespace menu {

class IplFont
{
public:
	struct SmallAtlas;   /* IPLFont.cpp: reduced glyph sets for small text */
	void setVmode(GXRModeObj *rmode);
	void drawInit(GXColor fontColor);
	void setColor(GXColor fontColor);
	void setColor(GXColor* fontColorPtr);
	void drawString(int x, int y, char *string, float scale, bool centered);
	/* Bold: the font has one weight, so bold is the string drawn twice, a pixel apart */
	void drawStringBold(int x, int y, char *string, float scale, bool centered);
	int drawStringWrap(int x, int y, char *string, float scale, bool centered, int maxWidth, int lineSpacing);
	void drawStringAtOrigin(char *string, float scale);
	int getStringWidth(char *string, float scale);
	int getStringHeight(char *string, float scale);
	void loadFontFile(FILE* fontFile);
	FILE* getFontFile(char* sdUsb);
	static IplFont& getInstance()
	{
		static IplFont obj;
		return obj;
	}
	~IplFont();

private:
	IplFont();

    int getPngBufPtr(char *string);
    wchar_t* charToWideChar(char* strChar);
    wchar_t* charToWideChar(const char* strChar);
    u8* getCharPngBuf(const wchar_t wChar);
    int getCharCode(const wchar_t wChar);
    void releaseFontMem(void);
    bool inkSpan(const wchar_t *txt, float scale, float &left, float &right);
    int wideWidth(const wchar_t *txt, float scale);   /* getStringWidth of a converted text */

	u16 frameWidth;
	GXTexObj fontTexObj;
	GXRModeObj *vmode;
	GXColor fontColor;
	wchar_t* blankChar;
	/* printable ASCII (32-126) as one texture, so a string of it is one texture load and
	 * one GX_Begin (IPLFont.cpp buildAtlas) */
	u8* atlas;
	GXTexObj atlasTexObj;
	void buildAtlas(void);
	/* text below scale 1.0, drawn from glyphs reduced to the size the pixels need (IPLFont.cpp) */
	SmallAtlas* smallAtlas(int pw, int ph);
	bool drawSmall(int x, int y, const wchar_t *txt, int n, float scale);
	void freeSmall(void);
};

} //namespace menu

#endif
