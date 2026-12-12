/**
 * WiiSX - GraphicsGX.h
 * Copyright (C) 2009, 2010 sepp256
 *
 * WiiSX homepage: http://www.emulatemii.com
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

#ifndef GRAPHICSGX_H
#define GRAPHICSGX_H

#include "GuiTypes.h"
#include <gccore.h>

namespace menu {

class Graphics
{
public:
	explicit Graphics(GXRModeObj *vmode);
	~Graphics();
	void init();
	void drawInit();
	void swapBuffers();
	void clearEFB(GXColor color, u32 zvalue);
	void newModelView();
	void translate(float x, float y, float z);
	void translateApply(float x, float y, float z);
	void rotate(float degrees);
	void loadModelView();
	void loadOrthographic();
	void setDepth(float newDepth);
	float getDepth();
	void setColor(GXColor color);
	void setColor(GXColor* color);
	void drawRect(int x, int y, int width, int height);
	/* A filled box. Its edges go on whole EFB pixels (snapX across; down, a unit is a pixel), and a box at least a
	 * unit wide covers at least one pixel: in 16:9 a unit is 0.755 px, and a 1-unit edge covered a pixel centre only
	 * for some x, so a box's outline lost its left or right side where it stood (issue #29, as Button had). */
	void fillRect(int x, int y, int width, int height);
	/* fillRect between the edges x0..x1, y0..y1 (menu units, snapped the same way), then moved inset EFB pixels
	 * inward on every side: a box inset by 1 inside another always leaves a 1-pixel edge, which an inset of 1 unit
	 * did not in 16:9 (both edges went to the same pixel) */
	void fillBox(float x0, float y0, float x1, float y1, int inset = 0);
	/* The outline of the box x0..x1, y0..y1, from `from` to `to` EFB pixels outside its snapped edges (negative:
	 * inside): (-1, 0) is a 1-pixel edge on the box, (0, 3) a 3-pixel frame around it. Every side is the same
	 * number of pixels wherever the box stands. */
	void frameBox(float x0, float y0, float x1, float y1, int from, int to);
	/* A filled triangle in the current color; the corners are in pixels. */
	void fillTriangle(int x1, int y1, int x2, int y2, int x3, int y3);
	void drawImage(int textureId, int x, int y, int width, int height, float s1, float s2, float t1, float t2);
	/* drawImage at fractional menu units, for edges placed on whole EFB pixels (snapX) */
	void drawImageF(int textureId, float x, float y, float width, float height, float s1, float s2, float t1, float t2);
	/* x moved to the nearest EFB pixel edge, and the width of one EFB pixel, in menu units (one unit is
	 * one pixel in 4:3; in 16:9 the 848 units from -104 span the 640 pixels; issue #29) */
	float snapX(float x) const;
	float pixelW() const { return orthoW / 640.0f; }
	void drawLine(int x1, int y1, int x2, int y2);
	void drawCircle(int x, int y, int radius, int numSegments);
	void fillRing(int x, int y, int inner, int outer, int numSegments);   /* inner 0: a disc */
	/* A part of a ring, from deg0 to deg1 (degrees, 0 right, 90 down), in steps of at most 7.5 degrees */
	void fillArc(float x, float y, float inner, float outer, float deg0, float deg1);
	void drawString(int x, int y, const std::string &str);
	void drawPoint(int x, int y, int radius);
	void setLineWidth(int width);
	void pushDepth(float d);
	void popDepth();
	void enableScissor(int x, int y, int width, int height);
	void disableScissor();
	void enableBlending(bool blend);
	void setTEV(int tev_op);
	void pushTransparency(float f);
	void popTransparency();
	void setTransparency(float f);
	float getTransparency();

private:
	void applyCurrentColor();
	void quad(float x0, float y0, float x1, float y1);
	void snapBox(float x0, float y0, float x1, float y1, float *L, float *T, float *R, float *B) const;
	float getCurrentTransparency(int index);
	GXRModeObj *vmode;
	GXRModeObj vmode_phys;
	int which_fb;
	bool first_frame;
	void *xfb[3];
	float depth, transparency;
	float viewportWidth, viewportHeight;
	float orthoL, orthoW;	/* the projection loadOrthographic set: left edge and width in units */
	FloatStack depthStack, transparencyStack;
	GXColor currentColor[4], appliedColor[4];
	Mtx currentModelViewMtx;
	Mtx44 currentProjectionMtx;
//	MatrixStack modelViewMtxStack;
};

} //namespace menu 

#endif
