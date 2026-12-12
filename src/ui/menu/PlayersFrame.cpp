/**
 * WiiStation - PlayersFrame.cpp
 * The Players menu (Docs/reference/ACHIEVEMENTS.md, Players and Miis, layout D): a card per PlayStation port on a band the
 * gray of the console's plastic, and below it a paged strip of Mii coins (players.c). A Wii
 * Remote holds A+B on a coin and drops it on a card (the framework drag, one per remote: two players can each carry
 * a Mii at once); a pad picks a coin with A (into its own pick hand, Input::keyTake: only that controller seats it or
 * puts it back, Q13 / Q18), chooses a card and seats it with A. A pointer's A presses buttons and cards, never picks a Mii.
 * A Wii Remote has one hold (Q30): what its pointer carries its buttons hold, and what its buttons picked its pointer
 * seats with A and puts back with B. A Co-Op port's card holds all its players: opening it (A, a
 * click, or a coin dropped on it) shows the same screen with a card per Co-Op player. A coin
 * dropped on the Edit slot (or chosen, then Edit) opens that Mii's player settings: its
 * RetroAchievements account (the file browser lists them) and Official. One
 * component, the board, draws all of it and takes all input: the drags come from Input::stepDrags
 * (PlayersFrame::dragAt / dragEnd), presses through updateFocus from the pointer and the pads.
**/

#include <stdio.h>
#include <string.h>
#include "MenuContext.h"
#include "PlayersFrame.h"
#include "MenuPageView.h"
#include "FileBrowserFrame.h"
#include "../libgui/Image.h"
#include "../libgui/IPLFont.h"
#include "../libgui/InputManager.h"
#include "../libgui/FocusManager.h"
#include "../libgui/CursorManager.h"
#include "../libgui/MarkDraw.h"
extern "C" {
#include "../../wii/gc_input/controller.h"
#include "../../wii/wiiSXconfig.h"
#include "../../features/players/players.h"
#ifdef PERF_PROF
extern "C" void SysPrintf(const char *fmt, ...);
#endif
}

extern MenuContext *pMenuContext;

bool writePlayers(void);   /* GamecubeMain.cpp: players.ini */
void accountFrame_Open(const char *key, const char *mii);   /* AccountFrame.cpp */

namespace {

const int PER_PAGE = 16, COLS = 8, COIN = 56, STRIP_X = 22, STRIP_Y = 278, STRIP_DX = 66, STRIP_DY = 74;
const int EDIT_X = 592, EDIT_Y = STRIP_Y + (STRIP_DY + COIN) / 2, EDIT_R = COIN / 2;   /* the Edit slot, right of the coins */
const int BAND_Y = 56, BAND_H = 206;
const GXColor DARK = MC_TEXT, MID = MC_TEXT_DIM, WHITE = MC_WHITE;	/* MenuColors.h */
const GXColor RED = MC_FOCUS_FRAME, GOLD = MC_PLAYERS_GOLD;
/* the bottom of the page is the dark end of the background (63 to 100 of 255 on the left): DARK text there
 * was as dark as the picture, and the hints vanished along it */
const GXColor PALE = MC_PLAYERS_PALE;

struct Rect { int x, y, w, h; bool in(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; } };

using menu::glue::fill;
using menu::glue::frame;
using menu::glue::text;

void ring(menu::Graphics &gfx, int x, int y, int inner, int outer, GXColor c)
{
	gfx.setTEV(GX_PASSCLR);
	gfx.setColor(c);
	gfx.enableBlending(true);
	gfx.fillRing(x, y, inner, outer, 48);
}

/* Text centered on (x, y), capitals included: measured, a centered string's capitals sit
 * about 6 x scale above the y it is given. (drawString centers the ink horizontally now; this
 * used to add 5 x scale to x for the spacing the width counts, which put the ink right of x.) */
void textMid(int x, int y, const char *s, float scale, GXColor c, int maxw = 0)
{
	menu::IplFont &font = menu::IplFont::getInstance();
	if (maxw > 0)
		scale = tf_fit_scale(&menu::glue::TEXT_FONT, s, scale, 0.0f, maxw);
	font.drawInit(c);
	font.drawString(x, y + (int)(6 * scale), (char *)s, scale, true);
}

/* A round well for a coin of radius r: shadowed at the top, lit at the bottom lip. The lip is the
 * lower part of a disc one step below the well, cut below the well's middle (a lip that thins out to nothing at the sides is a few lone pixels): drawn whole, its
 * rim came within a pixel of the well's own at the top, and pixels of it showed through there
 * as specks (the rim of a 48-sided disc is not the same pixels for two discs). */
void slot(menu::Graphics &gfx, int x, int y, int r)
{
	gfx.enableScissor(x - r - 6 > 0 ? x - r - 6 : 0, y + r / 2, 2 * r + 12, r + 8);
	ring(gfx, x, y + 2, 0, r + 2, MC_PLAYERS_WELL_SHADOW);
	gfx.disableScissor();
	ring(gfx, x, y, 0, r + 2, MC_PLAYERS_WELL_RIM);
	ring(gfx, x, y + 1, 0, r, MC_LIGHT_GRAY);
}

/* A PS1 controller socket, front on: three chambers with their pins, lit when in use. */
void socket(menu::Graphics &gfx, int x, int y, int w, int h, bool lit)
{
	const GXColor rim = MC_PLAYERS_SOCKET_RIM, hole = MC_PLAYERS_SOCKET_HOLE, wall = MC_PLAYERS_SOCKET_WALL;
	const GXColor on = MC_PLAYERS_GOLD, off = MC_PLAYERS_SOCKET_PIN;
	static const int pins[3] = {2, 3, 3};
	int cw = (w - 16) / 3, ph = h * 56 / 100, pin = h > 14 ? 3 : 2;
	fill(gfx, x, y, w, h, hole);
	frame(gfx, x, y, w, h, -2, 0, rim);
	for (int j = 0; j < 3; j++) {
		int cx = x + 5 + j * (cw + 3), cy = y + (h - ph) / 2;
		fill(gfx, cx, cy, cw, ph, wall);
		for (int p = 0; p < pins[j]; p++)
			fill(gfx, cx + cw * (p + 1) / (pins[j] + 1) - pin / 2, y + h / 2 - pin / 2, pin, pin, lit ? on : off);
	}
}

/* The Official button: lit (gold) on the Mii that plays Official, no On/Off text. */
void officialButton(menu::Graphics &gfx, const Rect &b, bool on, bool enabled, float scale)
{
	fill(gfx, b.x, b.y, b.w, b.h, on ? GOLD : enabled ? MC_MID_GRAY : MC_PLAYERS_OFFICIAL_OFF);
	frame(gfx, b.x, b.y, b.w, b.h, 0, 1, enabled ? MC_PLAYERS_OFFICIAL_EDGE : MC_LIGHT_GRAY);
	textMid(b.x + b.w / 2, b.y + b.h / 2 - (int)(6 * scale), "Official", scale,
	        on ? DARK : enabled ? MC_PLAYERS_OFFICIAL_TEXT : MC_LIGHT_GRAY);
}

int seatPort(int seat) { return seat_port(seat); }
bool isGroup(int seat) { return seat < 2 && padType[seat] == PADTYPE_COOP; }
int coopCount(int port) { int n = coopPlayers[port]; return n < 1 ? 1 : n > COOP_MAX ? COOP_MAX : n; }

const char *padName(int seat, bool small)
{
	int port = seatPort(seat);
	if (padType[port] == PADTYPE_NONE)
		return "Off";
	if (isGroup(seat))
		return "Co-Op";
	virtualControllers_t &v = virtualControllers[seat];
	if (!v.inUse || !v.control)
		return "No pad";
	switch (v.control->identifier) {
	case 'G': return small ? "GameCube" : "GameCube pad";
	case 'H': return small ? "USB" : "USB pad";
	case 'C': return small ? "Classic" : "Classic Controller";
	case 'N': return small ? "Nunchuk" : "Wii Remote + Nunchuk";
	case 'W': return "Wii Remote";
	case 'P': return small ? "Pro" : "Wii U Pro";
	case 'D': return small ? "GamePad" : "Wii U GamePad";
	}
	return "Pad";
}

bool padConnected(int seat)
{
	if (isGroup(seat)) {
		for (int k = 0; k < coopCount(seat); k++)
			if (virtualControllers[COOP_VC(seat, k)].inUse)
				return true;
		return false;
	}
	return virtualControllers[seat].inUse && virtualControllers[seat].control;
}

int seatOf(int mii)
{
	const player_mii *m = players_get(mii);
	for (int s = 0; m && s < PLAYERS_SEATS; s++)
		if (!strcmp(playerSeat[s], m->key))
			return s;
	return -1;
}

void Func_ReturnFromPlayers()
{
	writePlayers();
	pMenuContext->setActiveFrame(MenuContext::FRAME_MAIN);
}

} // namespace

class PlayersBoard : public menu::glue::Board
{
public:
	PlayersBoard() { pendingTurn = 0; memset(img, 0, sizeof img); memset(serial, 0, sizeof serial); memset(imgSrc, 0, sizeof imgSrc); reset(); }
	~PlayersBoard() { for (int i = 0; i < PLAYERS_MAX; i++) delete img[i]; }
	/* The page opens with no mark (C4b): every controller's place is the first coin, and none has acted */
	void reset()
	{
		page = 0;
		memset(spots, 0, sizeof spots);
		memset(&scratch, 0, sizeof scratch);
		mark_acted_reset(&acted);
		actor = lastSrc = -1;
		pointer = false; ptrChan = -1; aimedBits = ptrOn = 0;
		coop = -1; checked = false; editKey[0] = 0; editRow = 0;
	}
	menu::Component *updateFocus(int direction, int buttonsPressed);
	void turn(int dir) { pendingTurn = dir; }   /* the page turns when the board paints (not while a Mii's settings show) */
	void input(const menu::Input &in);
	bool dragAt(unsigned buttons, int x, int y, MarkHand &take);
	void dragEnd(const MarkHand &h, bool lost);

private:
	void paint(menu::Graphics &gfx);
	int pendingTurn;                 /* this frame's Turn, -1 / 0 / +1, until paint */
	menu::Image *img[PLAYERS_MAX];
	unsigned serial[PLAYERS_MAX];
	const void *imgSrc[PLAYERS_MAX];   /* the coin pixels each img was made from: the Miis' order changes (players_sort) */
	int page;                        /* the coins' page, one for every controller (Turn) */
	/* Each controller's place on the board (C4b, Monty 2026-12-10: every controller has its own mark here; FocusMarks.h
	 * "a mark per controller"): a coin of this page (focus), a card (onCards), or the Edit slot (onEdit). An aimed
	 * remote's is where its pointer is (input). Every other page has one shared focus. */
	struct Spot { short focus, card; bool onCards, onEdit; };
	Spot spots[menu::Input::NUM_SRC], scratch;
	MarkActed acted;                 /* who has a mark, in the order they first acted (mark_act) */
	int actor;                       /* the controller acting now (a key press, a pointer's press or drop), -1 none */
	int lastSrc;                     /* the controller that acted last, -1 none: the name and hint lines are its */
	int coop;                        /* the port whose Co-Op players are shown, -1 the ports */
	bool pointer;                    /* a remote is aimed */
	int ptrChan;                     /* the remote that owns the hover, -1 none */
	unsigned aimedBits, ptrOn;       /* bit chan: remote chan is aimed; its pointer is on a coin, a card or Edit */
	char editKey[PLAYERS_KEY];       /* the Mii whose player settings show, "" the board */
	int editRow;                     /* the settings' focus: 0 the account, 1 Official */
	bool checked;                    /* the seats were checked against the Miis on this Wii */
	int gone, goneFrames;            /* seats whose Mii is gone, and how long the notice still shows */
	int px, py;
	int seats[COOP_MAX], nSeats;
	Rect cards[COOP_MAX];

	void layout();
	int coinAt(int x, int y) const;
	int cardAt(int x, int y) const;
	int cardOver(int k) const;
	int coinUnder(int c) const;
	int pages() const { int n = players_count(); return n > 0 ? (n + PER_PAGE - 1) / PER_PAGE : 1; }
	int onPage() const { int n = players_count() - page * PER_PAGE; return n < 0 ? 0 : n < PER_PAGE ? n : PER_PAGE; }
	void seatOn(int c, int mii);
	void pointerBack();
	/* The Miis in the players' hands are Input's hands (the framework drag), read where they are needed, never copied;
	 * none on the settings page */
	const MarkHand *carried(int s) const { const MarkHand &h = menu::Input::getInstance().hand(s); return !editKey[0] && h.kind == MARK_HAND_MII && h.chan >= 0 ? &h : NULL; }
	/* The Mii in a controller's pick hand (Q13; one hand per controller, Q18: Input::keyTake), -1 none: drawn carried at
	 * its mark. holdMii: the Mii it holds, its pick or a Wii Remote's pointer carry (one hold, Q30: Input::holdOf);
	 * held(): the acting controller's, which its keys and its pointer's A seat or put back. */
	int keyMii(int src) const { const MarkHand *h = editKey[0] || src < 0 ? NULL : menu::Input::getInstance().keyHand(src); return h && h->kind == MARK_HAND_MII ? h->item : -1; }
	int holdMii(int src) const { const MarkHand *h = editKey[0] || src < 0 ? NULL : menu::Input::getInstance().holdOf(src); return h && h->kind == MARK_HAND_MII ? h->item : -1; }
	int held() const { return holdMii(actor); }
	/* mii is in a hand (a pick or a pointer's carry): its strip coin is dim (Q28) */
	bool picked(int mii) const { return !editKey[0] && menu::Input::getInstance().holds(MARK_HAND_MII, mii); }
	/* the acting controller's hold goes (seated or put back), a remote's pointer carry too (Q30) */
	void drop() { menu::Input::getInstance().keyDrop(actor); }
	/* The acting controller's place */
	Spot &sp() { return actor >= 0 && actor < menu::Input::NUM_SRC ? spots[actor] : scratch; }
	static bool isRemote(int s) { return s >= menu::Input::SRC_WII && s < menu::Input::SRC_WII + 4; }
	/* Where controller s's mark is drawn: -1 nowhere (it has not acted; an aimed remote whose pointer is on none), 0 a
	 * coin, 1 a card, 2 the Edit slot; *idx the coin or the card */
	int where(int s, int *idx) const;
	/* The Mii a controller on that place holds, to preview there: the last to act's, else the first's; -1 none */
	int heldOn(int kind, int idx) const;
	void drawMarks(menu::Graphics &gfx);
	void tagsOf(const int *who, int k, menu::MarkTag *tags) const;
	/* The shared mark drawing's carried coin (MarkCarryDraw): a Mii in a pick hand, at its holder's mark */
	static void carryCoin(menu::Graphics &gfx, int item, int x, int y, int size, void *ctx)
	{
		static_cast<PlayersBoard *>(ctx)->drawCoin(gfx, item, x, y, size, 255);
	}
	void startSpot(int s);
	void openCoop(int port);
	void leaveCoop() { sp().card = coop == 1 && padType[0] == PADTYPE_MULTITAP ? 4 : coop; coop = -1; }
	void drawCoin(menu::Graphics &gfx, int i, int x, int y, int size, u8 alpha);
	void drawCard(menu::Graphics &gfx, int c);
	void pressPoint(int *x, int *y) const;   /* where a press points: a pointer's own, else the hover owner's pointer */
	/* Every controller's coin stays at its place in the page (a place past the page's last coin: its last) */
	void turnPage(int d) { int p = page + d; if (p >= 0 && p < pages()) { page = p; layout(); } }
	bool editAt(int x, int y) const { int dx = x - EDIT_X, dy = y - EDIT_Y; return players_count() > 0 && dx * dx + dy * dy <= (EDIT_R + 4) * (EDIT_R + 4); }
	void openEdit(int mii);
	bool linkedOn(int c) const { int seat = seats[c]; return !isGroup(seat) && playerSeat[seat][0] && *players_account(playerSeat[seat]); }
	Rect officialRect(int c) const;
	int officialAt(int x, int y) const;
	void drawEdit(menu::Graphics &gfx);
	menu::Component *updateEdit(int direction, bool a, bool b);
};

/* The settings page's two controls: the account, and the Official button. */
const Rect EDIT_ACCOUNT = { 330, 296, 270, 38 }, EDIT_OFFICIAL = { 330, 358, 120, 38 };

/* The seats shown: a card per port (four for a port with a multitap), or a card per player
 * of the open Co-Op port. */
void PlayersBoard::layout()
{
	nSeats = 0;
	if (coop >= 0 && padType[coop] != PADTYPE_COOP)
		coop = -1;
	if (coop >= 0)
		for (int k = 0; k < coopCount(coop); k++)
			seats[nSeats++] = COOP_VC(coop, k);
	else
		for (int p = 0; p < 2; p++)
			if (padType[p] == PADTYPE_MULTITAP)
				for (int k = 0; k < 4; k++)
					seats[nSeats++] = 2 + p * 4 + k;
			else
				seats[nSeats++] = p;
	/* The small cards are 12 units apart each way: two marked neighbors' frames (6 units outside each card, MarkDraw's
	 * BOX_INK_OUT) meet and never overlap. At 8 across and 6 down the frame drawn later covered the other's side: a
	 * card's right side showed 1 unit of its color and its bottom none (2026-12-11). */
	bool big = coop < 0 && nSeats == 2;
	for (int j = 0; j < nSeats; j++)
		cards[j] = big ? (Rect){ 40 + j * 290, 66, 270, 186 }
		               : (Rect){ 20 + (j % 4) * 153, 66 + (j / 4) * 99, 141, 87 };
	const int last = onPage() > 0 ? onPage() - 1 : 0;
	for (int s = 0; s <= menu::Input::NUM_SRC; s++) {   /* every controller's place, and the scratch one */
		Spot &p = s < menu::Input::NUM_SRC ? spots[s] : scratch;
		if (p.card >= nSeats)
			p.card = nSeats - 1;
		if (p.focus > last)
			p.focus = last;
	}
}

/* Where controller s's mark is: an aimed remote's at its pointer (input), anyone else's at its place, once it acted */
int PlayersBoard::where(int s, int *idx) const
{
	*idx = 0;
	if (s < 0 || s >= menu::Input::NUM_SRC || !acted.order[s])
		return -1;
	if (isRemote(s) && (aimedBits & (1u << (s & 3))) && !(ptrOn & (1u << (s & 3))))
		return -1;
	const Spot &p = spots[s];
	if (p.onEdit)
		return players_count() > 0 ? 2 : -1;
	*idx = p.onCards ? p.card : p.focus;
	return p.onCards ? 1 : 0;
}

int PlayersBoard::heldOn(int kind, int idx) const
{
	int i, best = -1;
	if (where(lastSrc, &i) == kind && i == idx && keyMii(lastSrc) >= 0)
		return keyMii(lastSrc);
	for (int s = 0; s < menu::Input::NUM_SRC; s++)
		if (where(s, &i) == kind && i == idx && keyMii(s) >= 0 && (best < 0 || acted.order[s] < acted.order[best]))
			best = s;
	return best >= 0 ? keyMii(best) : -1;
}

/* Every controller's mark (C4b, FocusMarks.h): the arcs of the controllers on each coin, card and the Edit slot, in
 * the order they acted. The Mii a controller picked is drawn carried at its mark, beside the item the mark is on (the
 * shared mark drawing, MarkTag::carry), so it moves with the mark and goes when it is seated or put back; the strip
 * coin of a Mii in any hand is dim, with no mark of its holder (Q28). An aimed remote on nothing has no mark: its pick
 * is drawn at its pointer hand (Q29). Drawn over the board, under the Miis the pointers carry with A+B. */
void PlayersBoard::drawMarks(menu::Graphics &gfx)
{
	/* per item, the controllers whose place it is */
	unsigned coinHere[PER_PAGE], cardHere[COOP_MAX], editHere = 0;
	memset(coinHere, 0, sizeof coinHere);
	memset(cardHere, 0, sizeof cardHere);
	const int n = onPage();
	for (int s = 0; s < menu::Input::NUM_SRC; s++) {
		int idx;
		const int w = where(s, &idx);
		if (w == 0 && idx < n) coinHere[idx] |= 1u << s;
		else if (w == 1 && idx < nSeats) cardHere[idx] |= 1u << s;
		else if (w == 2) editHere |= 1u << s;
	}
	int who[MARK_SOURCES];
	menu::MarkTag tags[MARK_SOURCES];
	for (int c = 0; c < nSeats; c++) {
		const int k = mark_crowd(&acted, cardHere[c], who);
		tagsOf(who, k, tags);
		menu::drawMarksBox(gfx, cards[c].x, cards[c].y, cards[c].w, cards[c].h, tags, k, carryCoin, this);
	}
	for (int j = 0; j < n; j++) {
		const int k = mark_crowd(&acted, coinHere[j], who);
		tagsOf(who, k, tags);
		menu::drawMarksRound(gfx, STRIP_X + (j % COLS) * STRIP_DX + COIN / 2, STRIP_Y + (j / COLS) * STRIP_DY + COIN / 2, COIN / 2, tags, k,
				     carryCoin, this);
	}
	const int k = mark_crowd(&acted, editHere, who);
	tagsOf(who, k, tags);
	menu::drawMarksRound(gfx, EDIT_X, EDIT_Y, EDIT_R, tags, k, carryCoin, this);
	const menu::Input &in = menu::Input::getInstance();
	for (int chan = 0; chan < 4; chan++) {   /* Q29: aimed on nothing, the pick at the pointer hand */
		const int s = menu::Input::SRC_WII + chan;
		if (!(aimedBits & (1u << chan)) || (ptrOn & (1u << chan)) || keyMii(s) < 0)
			continue;
		tagsOf(&s, 1, tags);
		menu::drawMarkCarryAtHand(gfx, in.pointer(chan).x, in.pointer(chan).y, tags[0], carryCoin, this);
	}
	gfx.setTEV(GX_PASSCLR);
}

/* The marks of controllers who[0..k-1], each with the Mii its pick hand holds, carried at the mark */
void PlayersBoard::tagsOf(const int *who, int k, menu::MarkTag *tags) const
{
	for (int i = 0; i < k; i++) {
		tags[i] = menu::markTag(who[i]);
		tags[i].carry = keyMii(who[i]);
	}
}

/* Q23 (Monty 2026-12-11): a controller's mark starts on its own seat's card (a Co-Op player's on its port's card while
 * the ports show), a controller with no seat, or whose seat has no card shown, on the first coin */
void PlayersBoard::startSpot(int s)
{
	Spot &p = s >= 0 && s < menu::Input::NUM_SRC ? spots[s] : scratch;
	p.onEdit = p.onCards = false;
	p.focus = 0;
	const int wv = menu::Input::seatVc(s);
	if (wv < 0)
		return;
	for (int c = 0; c < nSeats; c++)
		if (seats[c] == wv || (coop < 0 && seat_is_coop(wv) && seats[c] == seat_port(wv))) {
			p.onCards = true;
			p.card = (short)c;
			return;
		}
}

int PlayersBoard::coinAt(int x, int y) const
{
	for (int k = 0; k < onPage(); k++) {
		int cx = STRIP_X + (k % COLS) * STRIP_DX, cy = STRIP_Y + (k / COLS) * STRIP_DY;
		if (x >= cx && x < cx + COIN && y >= cy && y < cy + COIN)
			return k;
	}
	return -1;
}

void PlayersBoard::openEdit(int mii)
{
	const player_mii *m = players_get(mii);
	if (m) {
		snprintf(editKey, sizeof editKey, "%s", m->key);
		editRow = 0;
	}
	sp().onEdit = sp().onCards = false;
}

/* A linked Mii's card: the button at its top right. */
Rect PlayersBoard::officialRect(int c) const
{
	const Rect &r = cards[c];
	return r.w > 200 ? (Rect){ r.x + r.w - 86, r.y + 8, 78, 22 } : (Rect){ r.x + r.w - 56, r.y + 5, 50, 15 };
}

int PlayersBoard::officialAt(int x, int y) const
{
	for (int c = 0; c < nSeats; c++)
		if (linkedOn(c) && officialRect(c).in(x, y))
			return c;
	return -1;
}

/* The card nearest above coin k (of this page): in the lowest row of cards, the one that lies most over the coin,
 * else the nearest sideways. */
int PlayersBoard::cardOver(int k) const
{
	const int x0 = STRIP_X + (k % COLS) * STRIP_DX, x1 = x0 + COIN;
	int low = 0, best = 0;
	float bo = -1e9f, bd = 1e9f;

	for (int j = 0; j < nSeats; j++)
		if (cards[j].y > cards[low].y) low = j;
	for (int j = 0; j < nSeats; j++) {
		if (cards[j].y != cards[low].y) continue;
		const float ov = (float)(x1 < cards[j].x + cards[j].w ? x1 : cards[j].x + cards[j].w) - (float)(x0 > cards[j].x ? x0 : cards[j].x);
		const float d = ov >= 0 ? 0.0f : -ov;
		if ((ov >= 0 ? 0 : 1) < (bo >= 0 ? 0 : 1) || ((ov >= 0 ? 0 : 1) == (bo >= 0 ? 0 : 1) && (d < bd || (d == bd && ov > bo)))) {
			best = j; bo = ov; bd = d;
		}
	}
	return best;
}

/* The coin of the page's top row nearest under card c (the one that lies most under it, else the nearest). */
int PlayersBoard::coinUnder(int c) const
{
	const int n = onPage() < COLS ? onPage() : COLS;
	int best = 0;
	float bo = -1e9f, bd = 1e9f;

	for (int k = 0; k < n; k++) {
		const int x0 = STRIP_X + k * STRIP_DX, x1 = x0 + COIN;
		const float ov = (float)(x1 < cards[c].x + cards[c].w ? x1 : cards[c].x + cards[c].w) - (float)(x0 > cards[c].x ? x0 : cards[c].x);
		const float d = ov >= 0 ? 0.0f : -ov;
		if ((ov >= 0 ? 0 : 1) < (bo >= 0 ? 0 : 1) || ((ov >= 0 ? 0 : 1) == (bo >= 0 ? 0 : 1) && (d < bd || (d == bd && ov > bo)))) {
			best = k; bo = ov; bd = d;
		}
	}
	return best;
}

int PlayersBoard::cardAt(int x, int y) const
{
	for (int j = 0; j < nSeats; j++)
		if (cards[j].in(x, y))
			return j;
	return -1;
}

/* Seats a Mii on card c; one already there goes to the seat the new one left, if any. */
void PlayersBoard::seatOn(int c, int mii)
{
	const player_mii *m = players_get(mii);
	if (!m)
		return;
	int seat = seats[c], from = seatOf(mii);
	char was[PLAYERS_KEY];
	snprintf(was, sizeof was, "%s", playerSeat[seat]);
	players_seat_mii(seat, m->key);
	if (from >= 0 && from != seat && was[0])
		players_seat_mii(from, was);
}

/* Shows a Co-Op port's players; a Mii in hand stays there, the acting controller's place on its seat or the first
 * Guest. */
void PlayersBoard::openCoop(int port)
{
	coop = port;
	Spot &s = sp();
	s.onCards = true;
	s.onEdit = false;
	layout();
	s.card = 0;
	int from = held() >= 0 ? seatOf(held()) : -1;
	for (int c = nSeats - 1; c >= 0; c--)
		if (seats[c] == from || (from < 0 && !playerSeat[seats[c]][0]))
			s.card = c;
}

void PlayersBoard::drawCoin(menu::Graphics &gfx, int i, int x, int y, int size, u8 alpha)
{
	const player_mii *m = players_get(i);
	if (!m || !m->coin)
		return;
	if (!img[i] || imgSrc[i] != m->coin || serial[i] != m->coin_serial) {   /* i is a place in the order, not a Mii */
		delete img[i];
		img[i] = new menu::Image(m->coin, PLAYERS_COIN, PLAYERS_COIN, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
		serial[i] = m->coin_serial;
		imgSrc[i] = m->coin;
		GX_InvalidateTexAll();
	}
	gfx.setColor(mc_alpha(MC_WHITE, alpha));
	img[i]->activateImage(GX_TEXMAP0);
	gfx.setTEV(GX_MODULATE);
	gfx.enableBlending(true);
	gfx.drawImage(0, x, y, size, size, 0, 1, 0, 1);
	if (!m->face) {   /* no head yet, or no face models: the initial */
		char s[2] = { m->name[0] & 0x80 ? '?' : m->name[0], 0 };
		bool light = m->fav_color == 2 || m->fav_color == 10;   /* yellow, white */
		GXColor c = mc_alpha(light ? MC_PLAYERS_INITIAL : MC_WHITE, alpha);
		textMid(x + size / 2, y + size / 2, s, size / 64.0f, c);
	}
}

void PlayersBoard::drawCard(menu::Graphics &gfx, int c)
{
	const Rect &r = cards[c];
	int seat = seats[c], mii = players_find(playerSeat[seat]);
	bool big = r.w > 200, group = isGroup(seat), pad = padConnected(seat);

	fill(gfx, r.x, r.y, r.w, r.h, pad ? MC_PLAYERS_CARD_PAD : MC_PLAYERS_CARD);
	frame(gfx, r.x, r.y, r.w, r.h, -1, 0, MC_LIGHT_GRAY);

	if (big) {
		text(r.x + 14, r.y + 6, PLAYERS_SEAT_NAMES[seat], 1.3f, DARK);
		text(r.x + 46, r.y + 10, "CONTROLLER", 0.45f, MID);
		text(r.x + 46, r.y + 24, padName(seat, false), 0.55f, MID);
		socket(gfx, r.x + (r.w - 62) / 2, r.y + r.h - 26, 62, 18, pad && (group || mii >= 0));
	} else {
		text(r.x + 8, r.y + 4, PLAYERS_SEAT_NAMES[seat], 0.65f, DARK);
		socket(gfx, r.x + r.w - 46, r.y + r.h - 18, 38, 12, pad && (group || mii >= 0));
	}
	if (linkedOn(c))
		officialButton(gfx, officialRect(c), !strcmp(players_official(), playerSeat[seat]), true, big ? 0.55f : 0.4f);

	if (group) {   /* a coin well per Co-Op player, and the button that opens them */
		int n = coopCount(seat), d = big ? 28 : 14, gap = big ? 4 : 7, per = big ? 8 : 4;
		int x0 = big ? r.x + (r.w - (n < per ? n : per) * (d + gap) + gap) / 2 : r.x + 12;
		int y0 = big ? r.y + 72 : r.y + 30;
		for (int k = 0; k < n; k++) {
			int x = x0 + (k % per) * (d + gap), y = y0 + (k / per) * (d + gap);
			int m = players_find(playerSeat[COOP_VC(seat, k)]);
			slot(gfx, x + d / 2, y + d / 2, d / 2);
			if (m >= 0)
				drawCoin(gfx, m, x, y, d, 255);
		}
		char line[24];
		int bw = big ? 40 : 26, bh = big ? 22 : 15, bx = r.x + r.w - bw - 8, by = r.y + 8;
		snprintf(line, sizeof line, big ? "%d players" : "Co-Op, %d", n);
		if (big)
			textMid(r.x + r.w / 2, r.y + 134, line, 0.7f, DARK);
		else
			text(r.x + 30, r.y + 8, line, 0.45f, MID, bx - r.x - 36);
		fill(gfx, bx, by, bw, bh, MC_PLAYERS_GROUP_BTN);
		textMid(bx + bw / 2, by + bh / 2 - (big ? 4 : 3), "...", big ? 0.8f : 0.6f, WHITE);
		return;
	}

	int rad = big ? 39 : 23, sx = big ? r.x + r.w / 2 : r.x + 33, sy = big ? r.y + 86 : r.y + 52;
	const int on = heldOn(1, c), show = on >= 0 ? on : mii;   /* the Mii a controller on this card holds shows where it would sit */
	slot(gfx, sx, sy, rad);
	if (show >= 0)
		drawCoin(gfx, show, sx - rad, sy - rad, rad * 2, show == mii ? 255 : 140);
	else
		textMid(sx, sy, "Guest", big ? 0.6f : 0.42f, DARK);

	if (big) {
		const char *name = mii >= 0 ? players_get(mii)->name : pad ? "" : "Connect a pad";
		textMid(r.x + r.w / 2, r.y + 144, name, 0.75f, DARK, r.w - 20);
	} else {
		if (mii >= 0)
			text(r.x + 64, r.y + 26, players_get(mii)->name, 0.55f, DARK, r.w - 70);
		text(r.x + 64, r.y + 46, padName(seat, true), 0.45f, MID, r.w - 70);
	}
}

/* The input step (PlayersFrame::input), before the board is drawn: the hover owner's pointer. The Miis carried are
 * Input's hands (the framework drag, Input::stepDrags, picked up and dropped through dragAt / dragEnd). A pointer B
 * over a Mii (dragAt) may turn into A+B and waits in Input (mark_pointer_wait), so a B press here is always a Back. */
void PlayersBoard::input(const menu::Input &in)
{
	layout();
	ptrChan = in.pointerOwner();   /* the remote that owns the hover (mark_hover_owner) */
	pointer = ptrChan >= 0;
	aimedBits = ptrOn = 0;
	if (!pointer)
		return;
	px = (int)in.pointer(ptrChan).x;
	py = (int)in.pointer(ptrChan).y;
	if (editKey[0])   /* the settings page: no drag, no marks */
		return;
	/* Every aimed remote's place is what its pointer is on (a coin, unless it carries a Mii; a card; Edit), and its mark
	 * shows there; on nothing, it has none (its hand shows where it is) */
	for (int chan = 0; chan < 4; chan++) {
		const menu::Input::Pointer &p = in.pointer(chan);
		if (!p.aimed)
			continue;
		aimedBits |= 1u << chan;
		const int x = (int)p.x, y = (int)p.y, k = coinAt(x, y), c = cardAt(x, y), s = menu::Input::SRC_WII + chan;
		Spot &pl = spots[s];
		if (k >= 0 && !in.handOf(chan)) { pl.focus = (short)k; pl.onCards = pl.onEdit = false; }
		else if (c >= 0) { pl.card = (short)c; pl.onCards = true; pl.onEdit = false; }
		else if (editAt(x, y)) { pl.onEdit = true; pl.onCards = false; }
		else continue;
		ptrOn |= 1u << chan;
		mark_act(&acted, s);
	}
	if (in.ownerActive())
		lastSrc = menu::Input::SRC_WII + ptrChan;
}

/* The framework drag's pick-up: A+B on a coin, or on a card's seated Mii (not on the settings page). The coin hangs
 * centred on the hand. */
bool PlayersBoard::dragAt(unsigned buttons, int x, int y, MarkHand &take)
{
	if (buttons != (menu::Input::PTR_A | menu::Input::PTR_B) || editKey[0])
		return false;
	layout();
	int k = coinAt(x, y), c = cardAt(x, y);
	const int mii = k >= 0 ? page * PER_PAGE + k : c >= 0 && !isGroup(seats[c]) ? players_find(playerSeat[seats[c]]) : -1;
	if (mii < 0)
		return false;
	take.kind = MARK_HAND_MII;
	take.item = (short)mii;
	take.dx = take.dy = -30;
	return true;
}

/* A drag let go at (h.x, h.y): on a card seats it, on a Co-Op card opens it (the Mii stays in hand, to click a seat), on
 * Edit opens its settings, below the band unseats it. Lost (the remote left the screen, Q32, or the page changed): it
 * stays where it was. */
void PlayersBoard::dragEnd(const MarkHand &h, bool lost)
{
	const int mii = h.item, x = (int)h.x, y = (int)h.y;
	if (lost || editKey[0] || h.kind != MARK_HAND_MII || !players_get(mii))
		return;
	actor = h.chan >= 0 ? menu::Input::SRC_WII + (h.chan & 3) : -1;   /* the remote that drops it (openCoop: its place) */
	layout();
	int c = cardAt(x, y);
	if (editAt(x, y)) {
		openEdit(mii);
		return;
	}
	if (c >= 0 && isGroup(seats[c])) {   /* its players: the Mii goes back, to be carried onto one of them */
		openCoop(seats[c]);
		return;
	}
	if (c >= 0)
		seatOn(c, mii);
	else if (y >= BAND_Y + BAND_H && seatOf(mii) >= 0)
		playerSeat[seatOf(mii)][0] = 0;
}

/* A Mii's player settings: its RetroAchievements account and Official. */
void PlayersBoard::drawEdit(menu::Graphics &gfx)
{
	int mii = players_find(editKey), seat = seatOf(mii);
	const player_mii *m = players_get(mii);
	if (!m) {
		editKey[0] = 0;
		return;
	}
	char line[96];
	text(20, 14, "Players", 1.0f, DARK);
	text(120, 22, "A Mii's player settings", 0.55f, MID);
	fill(gfx, 0, BAND_Y, 640, BAND_H, MC_PLAYERS_BAND);
	fill(gfx, 0, BAND_Y, 640, 3, MC_PLAYERS_BAND_TOP);
	fill(gfx, 0, BAND_Y + BAND_H - 2, 640, 2, MC_PLAYERS_BAND_BOTTOM);
	slot(gfx, 130, 159, 62);
	drawCoin(gfx, mii, 70, 99, 120, 255);
	text(222, 104, m->name, 1.1f, DARK, 390);
	if (seat >= 0)
		snprintf(line, sizeof line, "Port %s", PLAYERS_SEAT_NAMES[seat]);
	text(224, 152, seat >= 0 ? line : "Not seated", 0.6f, MID);

	const char *acc = players_account(editKey);
	bool linked = *acc, on = linked && !strcmp(players_official(), editKey);
	int row = pointer ? (EDIT_ACCOUNT.in(px, py) ? 0 : EDIT_OFFICIAL.in(px, py) ? 1 : -1) : editRow;
	const Rect &f = row == 0 ? EDIT_ACCOUNT : EDIT_OFFICIAL;
	if (row >= 0)
		frame(gfx, f.x, f.y, f.w, f.h, 0, 3, RED);

	text(40, EDIT_ACCOUNT.y + 9, "RetroAchievements account", 0.65f, DARK, 280);
	fill(gfx, EDIT_ACCOUNT.x, EDIT_ACCOUNT.y, EDIT_ACCOUNT.w, EDIT_ACCOUNT.h, MC_PLAYERS_FIELD);
	frame(gfx, EDIT_ACCOUNT.x, EDIT_ACCOUNT.y, EDIT_ACCOUNT.w, EDIT_ACCOUNT.h, -1, 0, MC_LIGHT_GRAY);
	text(EDIT_ACCOUNT.x + 12, EDIT_ACCOUNT.y + 9, !linked ? "None: earns Local" : !strcmp(acc, "*") ? "This Wii's account" : acc,
	     0.65f, linked ? DARK : MID, EDIT_ACCOUNT.w - 24);

	text(40, EDIT_OFFICIAL.y + 9, "Plays Official", 0.65f, DARK);
	bool plays = seat >= 0 && players_seat_active(seat);
	officialButton(gfx, EDIT_OFFICIAL, on, linked && plays, 0.65f);
	if (!linked || !plays)
		text(EDIT_OFFICIAL.x + EDIT_OFFICIAL.w + 14, EDIT_OFFICIAL.y + 11, !linked ? "Link an account first" : "Seat this Mii first", 0.5f, MID, 150);

	text(20, 448, pointer ? "Click a setting   B: back to Players" : "A: change   Up/Down: choose   B: back to Players", 0.5f, PALE, 600);
	gfx.setTEV(GX_PASSCLR);
}

menu::Component *PlayersBoard::updateEdit(int direction, bool a, bool b)
{
	if (b) {
		editKey[0] = 0;
		return this;
	}
	if (pointer || menu::Focus::getInstance().actionIsPointer()) {
		int x, y;
		pressPoint(&x, &y);
		editRow = EDIT_ACCOUNT.in(x, y) ? 0 : EDIT_OFFICIAL.in(x, y) ? 1 : -1;
	} else if (direction == menu::Focus::DIRECTION_UP)
		editRow = 0;
	else if (direction == menu::Focus::DIRECTION_DOWN)
		editRow = 1;
	int mii = players_find(editKey);
	if (!a || mii < 0)
		return this;
	if (editRow == 0) {   /* the accounts, on their own list page; it comes back here */
		pMenuContext->setActiveFrame(MenuContext::FRAME_ACCOUNT, 0);
		accountFrame_Open(editKey, players_get(mii)->name);
	} else if (editRow == 1 && *players_account(editKey) && seatOf(mii) >= 0 && players_seat_active(seatOf(mii)))
		snprintf(playersOfficial, sizeof playersOfficial, "%s", editKey);
	return this;
}

void PlayersBoard::paint(menu::Graphics &gfx)
{
	layout();
#ifdef PERF_PROF   /* whose marks the board draws, when it changes: 0 the pointers' only, 1 a key controller's too, 2 no remote aimed (scripts/menu_back_real.py --pb) */
	{
		static int lastMark = -1;
		bool keyMark = false;
		for (int s = 0; s < menu::Input::NUM_SRC && !keyMark; s++) {
			int i;
			keyMark = where(s, &i) >= 0 && !(isRemote(s) && (aimedBits & (1u << (s & 3))));
		}
		const int mark = !pointer ? 2 : keyMark ? 1 : 0;
		if (mark != lastMark)
			SysPrintf("PM mark=%d\n", mark);
		lastMark = mark;
	}
#endif
	const int dir = pendingTurn;
	pendingTurn = 0;
	if (editKey[0]) {
		drawEdit(gfx);
		return;
	}
	/* Turn (+/- on a Wii Remote, L/R on a pad or Classic) turns the page */
	if (dir)
		turnPage(dir);

	char line[96];
	text(20, 14, "Players", 1.0f, DARK);
	if (coop >= 0)
		snprintf(line, sizeof line, "Port %d Co-Op: seat a Mii on each player", coop + 1);
	text(120, 22, coop >= 0 ? line : "Seat a Mii on each port that plays", 0.55f, MID);

	fill(gfx, 0, BAND_Y, 640, BAND_H, MC_PLAYERS_BAND);
	fill(gfx, 0, BAND_Y, 640, 3, MC_PLAYERS_BAND_TOP);
	fill(gfx, 0, BAND_Y + BAND_H - 2, 640, 2, MC_PLAYERS_BAND_BOTTOM);
	for (int c = 0; c < nSeats; c++)
		drawCard(gfx, c);

	int n = players_count();
	if (n < 0)
		textMid(320, 330, "Reading the Miis...", 0.7f, DARK);
	else if (n == 0)
		textMid(320, 330, "No Miis on this Wii: make some in the Mii Channel", 0.7f, DARK);
	for (int k = 0; k < onPage(); k++) {
		int i = page * PER_PAGE + k, x = STRIP_X + (k % COLS) * STRIP_DX, y = STRIP_Y + (k / COLS) * STRIP_DY;
		int seat = seatOf(i);
		drawCoin(gfx, i, x, y, COIN, mark_strip_dim(seat >= 0, picked(i)) ? 115 : 255);   /* seated, or in a hand: dim (Q28) */
		if (*players_account(players_get(i)->key)) {   /* linked to a RetroAchievements account */
			fill(gfx, x + COIN - 18, y - 2, 22, 13, DARK);
			textMid(x + COIN - 7, y + 4, "RA", 0.45f, WHITE);
		}
		if (seat >= 0) {   /* where it sits, under the coin */
			snprintf(line, sizeof line, "Port %s", PLAYERS_SEAT_NAMES[seat]);
			int tw = menu::IplFont::getInstance().getStringWidth(line, 0.5f) + 10;
			fill(gfx, x + COIN / 2 - tw / 2, y + COIN + 2, tw, 14, DARK);
			textMid(x + COIN / 2, y + COIN + 9, line, 0.5f, WHITE);
		}
	}
	if (n > 0) {   /* the Edit slot: a Mii dropped here opens its player settings */
		slot(gfx, EDIT_X, EDIT_Y, EDIT_R - 2);
		const int h = heldOn(2, 0);   /* the Mii a controller on it holds */
		if (h >= 0)
			drawCoin(gfx, h, EDIT_X - EDIT_R + 2, EDIT_Y - EDIT_R + 2, 2 * EDIT_R - 4, 140);
		else
			textMid(EDIT_X, EDIT_Y, "Edit", 0.6f, DARK);
	}
	if (n > 0 && !checked) {   /* a seated Mii deleted in the Mii Channel: its seat is Guest */
		checked = true;
		gone = 0;
		for (int s = 0; s < PLAYERS_SEATS; s++)
			if (playerSeat[s][0] && players_find(playerSeat[s]) < 0) {
				playerSeat[s][0] = 0;
				gone++;
			}
		goneFrames = gone ? 6 * 60 : 0;
	}
	if (goneFrames > 0) {   /* its unlocks stay in the journal (Docs/reference/ACHIEVEMENTS.md, Players and Miis) */
		goneFrames--;
		if (gone == 1)
			snprintf(line, sizeof line, "A seated Mii is no longer on this Wii: its seat is Guest now");
		else
			snprintf(line, sizeof line, "%d seated Miis are no longer on this Wii: their seats are Guest now", gone);
		text(120, 40, line, 0.5f, MC_WARNING, 500);
	}
	else if (n > 0 && players_faces() < 0) {
		snprintf(line, sizeof line, "No Mii faces (code %d): in HBC, HOME > HBC > Save Mii faces", players_faces());
		text(120, 40, line, 0.5f, DARK, 500);
	}
	/* The name and the hint: the controller that acted last, at its place */
	int li;
	const int lw = where(lastSrc, &li), lh = keyMii(lastSrc);
	const bool lptr = isRemote(lastSrc) && (aimedBits & (1u << (lastSrc & 3)));
	const player_mii *fm = lw == 0 ? players_get(page * PER_PAGE + li) : NULL;
	if (lw == 2)
		textMid(320, 434, "Edit: a Mii's player settings", 0.7f, PALE);
	else if (fm) {
		snprintf(line, sizeof line, "%s", fm->name);
		textMid(320, 434, line, 0.7f, PALE);
	}
	drawMarks(gfx);   /* every controller's mark (C4b), over the cards, coins and Edit */
	for (int s = 0; s < menu::Input::HANDS; s++)   /* each player's Mii in its hand */
		if (const MarkHand *h = carried(s))
			drawCoin(gfx, h->item, (int)h->x + h->dx, (int)h->y + h->dy, 60, 240);

	const char *hint;
	if (lh >= 0 && lptr)   /* a remote's pick, aimed: its pointer's A seats it (Q30, one hold) */
		hint = "A on a seat: seat it   A on Edit: its settings   B: put back";
	else if (lh >= 0 && lw == 2)
		hint = "A: its player settings   Up: the seats   B: put back";
	else if (lh >= 0)
		hint = "Choose a seat or Edit (Down), A: seat   B: put back";
	else if (lptr)
		hint = "Hold A+B on a Mii, drop it on a seat or on Edit   B: back";
	else if (lw == 2)
		hint = "A on a Mii, then Edit: its settings   Left: the Miis   B: back";
	else if (lw == 1)
		hint = coop >= 0 ? "A: pick up   B: Guest, then back   Down: the Miis"
		                 : "A: pick up / open   B: back to Guest   Down: the Miis";
	else if (pointer)
		hint = "Hold A+B on a Mii, drop it on a seat or on Edit   B: back";
	else
		hint = "A: pick a Mii   Up: the seats   B: back";
	text(20, 448, hint, 0.5f, PALE, 470);
	if (n > 0) {   /* the coins' page, bottom right */
		snprintf(line, sizeof line, "Miis  %d / %d", page + 1, pages());
		text(620 - menu::IplFont::getInstance().getStringWidth(line, 0.55f), 447, line, 0.55f, PALE);
	}
	gfx.setTEV(GX_PASSCLR);
}

/* B from the pointer: leave Co-Op, else leave the page. A pad's pick is that pad's to put back (Q13, Q18). */
void PlayersBoard::pointerBack()
{
	if (coop >= 0) { leaveCoop(); sp().onCards = false; }
	else Func_ReturnFromPlayers();
}

void PlayersBoard::pressPoint(int *x, int *y) const
{
	if (menu::Focus::getInstance().actionIsPointer())
		menu::Focus::getInstance().actionPoint(x, y);
	else {
		*x = px;
		*y = py;
	}
}

/* Presses, from the pointer (direction 0) and from the pads. Always this: B never falls
 * through to the frame unless it means Back. */
menu::Component *PlayersBoard::updateFocus(int direction, int buttonsPressed)
{
	bool a = buttonsPressed & menu::Focus::ACTION_SELECT, b = buttonsPressed & menu::Focus::ACTION_BACK;
	int n = onPage();
	if (editKey[0])
		return updateEdit(direction, a, b);

	const menu::Focus &fm = menu::Focus::getInstance();
	actor = fm.actionSource();   /* the controller pressing: its place, its pick hand (C4b, Q18) */
	const int first = mark_act(&acted, actor);
	if (actor >= 0)
		lastSrc = actor;
	if (fm.actionIsPointer()) {   /* a pointer's own press (each remote's, where it points), not a key's */
		int x, y;
		fm.actionPoint(&x, &y);
		int c = cardAt(x, y);
		/* the Mii this remote's buttons picked: its pointer brings it along (one hold, Q30); A and B cannot go down while
		 * it carries with A+B */
		const int h = held();
		if (b) {   /* B anywhere: put the pick back, else leave Co-Op, Back. Input lets it through on its press, or over
			    * a Mii when it was let go with no A (mark_pointer_wait: a B that turned into an A+B drag is no press) */
#ifdef PERF_PROF
			SysPrintf("PW at=%d,%d coin=%d card=%d\n", x, y, coinAt(x, y), c);   /* where the pointer B ran */
#endif
			if (h >= 0) drop();
			else pointerBack();
		} else if (a && !b) {   /* A presses the Official button, opens a Co-Op card, and seats the pick on a card or
					 * opens its settings on Edit; it picks no Mii (Q13: A+B carries) */
			int o = officialAt(x, y);
			if (o >= 0) snprintf(playersOfficial, sizeof playersOfficial, "%s", playerSeat[seats[o]]);   /* one is on */
			else if (c >= 0 && isGroup(seats[c])) openCoop(seats[c]);
			else if (c >= 0 && h >= 0) { seatOn(c, h); drop(); }
			else if (h >= 0 && editAt(x, y)) { drop(); openEdit(h); }
		}
		return this;
	}

	/* A key's press, at the controller's own place (C4b), with its own pick hand (Input::keyTake / keyDrop; Q18). Its first
	 * press only shows its mark, on its seat's card or the first coin (startSpot, Q23); a B is Back all the same
	 * (mark_first_press_acts). */
	if (first > 0) {
		startSpot(actor);
		if (b) {   /* Back, not the card's B (Guest): the controller has not been anywhere yet */
			if (coop >= 0) leaveCoop();
			else Func_ReturnFromPlayers();
			return this;
		}
	}
	if (!mark_first_press_acts(first, b))
		return this;
	Spot &spot = sp();
	short &focus = spot.focus, &card = spot.card;
	bool &onCards = spot.onCards, &onEdit = spot.onEdit;
	const int h = held();
	menu::Input &in = menu::Input::getInstance();

	if (onEdit) {   /* the Edit slot: a Mii in hand opens its settings */
		if (direction == menu::Focus::DIRECTION_LEFT && h < 0) { onEdit = false; focus = n < COLS ? n - 1 : COLS - 1; }
		else if (direction == menu::Focus::DIRECTION_RIGHT && h < 0 && page + 1 < pages()) { onEdit = false; turnPage(1); focus = 0; }
		else if (direction == menu::Focus::DIRECTION_UP) { onEdit = false; onCards = true; card = nSeats - 1; }
		else if (a && h >= 0) { drop(); openEdit(h); }
		else if (b) {
			if (h >= 0) drop();
			else if (coop >= 0) leaveCoop();
			else Func_ReturnFromPlayers();
		}
		return this;
	}

	if (!onCards) {
		if (direction == menu::Focus::DIRECTION_RIGHT) { if (focus % COLS == COLS - 1 || focus == n - 1) onEdit = n > 0; else focus++; }
		else if (direction == menu::Focus::DIRECTION_LEFT) { if (focus % COLS == 0) { if (page > 0) { const int row = focus / COLS; turnPage(-1); focus = row * COLS + COLS - 1; } } else focus--; }
		else if (direction == menu::Focus::DIRECTION_DOWN) { if (focus + COLS < n) focus += COLS; }
		else if (direction == menu::Focus::DIRECTION_UP) { if (focus >= COLS) focus -= COLS; else { onCards = true; card = cardOver(focus); } }
		else if (a && n > 0) {   /* into this controller's hand; what it held (a remote's carry too, Q30) goes back. Not
					  * a Mii another controller holds. */
			const int mii = page * PER_PAGE + focus;
			if (!in.keySwap(actor, MARK_HAND_MII, mii))
				return this;
			onCards = true;
			card = 0;
			int from = seatOf(mii);
			for (int c = 0; c < nSeats; c++)   /* where it sits (its Co-Op port's card), else the first */
				if (seats[c] == from || (from >= 10 && seats[c] == seatPort(from))) { card = c; break; }
		}
		else if (b) {
			if (h >= 0) drop();
			else if (coop >= 0) leaveCoop();
			else Func_ReturnFromPlayers();
		}
		return this;
	}

	int row = nSeats > 2 ? 4 : 2;
	bool group = isGroup(seats[card]);
	if (direction == menu::Focus::DIRECTION_RIGHT) { if (card + 1 < nSeats) card++; }
	else if (direction == menu::Focus::DIRECTION_LEFT) { if (card > 0) card--; }
	else if (direction == menu::Focus::DIRECTION_UP) { if (card >= row) card -= row; }
	else if (direction == menu::Focus::DIRECTION_DOWN) {
		if (nSeats > row && card < row) card = card + row < nSeats ? card + row : nSeats - 1;	/* the card under it, else the row's last */
		else { onCards = false; onEdit = h >= 0; if (!onEdit && n > 0) focus = coinUnder(card); }
	}
	else if (a) {
		if (group) openCoop(seats[card]);
		else if (h >= 0) { seatOn(card, h); drop(); onCards = false; }
		else if (players_find(playerSeat[seats[card]]) >= 0) in.keyTake(actor, MARK_HAND_MII, players_find(playerSeat[seats[card]]));
	}
	else if (b) {
		if (h >= 0) { drop(); onCards = false; }
		else if (!group && playerSeat[seats[card]][0]) playerSeat[seats[card]][0] = 0;
		else if (coop >= 0) leaveCoop();
		else Func_ReturnFromPlayers();   /* B is Back on every page: an empty seat has nothing left to clear */
	}
	return this;
}

PlayersFrame::PlayersFrame()
{
	board = new PlayersBoard();
	add(board);
	menu::Cursor::getInstance().addComponent(this, board, 0, 640, 0, 480);
	setDefaultFocus(board);
	setBackFunc(Func_ReturnFromPlayers);
	setEnabled(true);
}

PlayersFrame::~PlayersFrame()
{
	menu::Cursor::getInstance().removeComponent(this, board);
	delete board;
}

void PlayersFrame::activateSubmenu(int submenu)
{
	players_start();
	if (submenu == 1)   /* back from the account browser: the Mii's settings again */
		return;
	players_sort();
	board->reset();
}

void PlayersFrame::turn(int dir) { board->turn(dir); }

void PlayersFrame::input(const menu::Input &in)
{
	if (isVisible())
		board->input(in);
}

bool PlayersFrame::dragAt(int chan, unsigned buttons, float x, float y, MarkHand &take)
{
	return isVisible() && board->dragAt(buttons, (int)x, (int)y, take);
}

void PlayersFrame::dragEnd(const MarkHand &h, bool lost)
{
	board->dragEnd(h, lost);
}

void PlayersFrame::drawChildren(menu::Graphics &gfx)
{
	if (!isVisible())
		return;
	menu::ComponentList::const_iterator it;
	for (it = componentList.begin(); it != componentList.end(); ++it)
		(*it)->draw(gfx);
}
