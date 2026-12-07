/* Hold-to-repeat for Up and Down in lists: the feel is these four numbers (milliseconds). The first
 * repeat comes REPEAT_DELAY_MS after the press; then one every repeatInterval(held), where held is
 * the time since the press: REPEAT_START_MS at the first repeat, falling in a straight line to
 * REPEAT_FAST_MS once REPEAT_RAMP_MS have passed since the press, and staying there.
 * libgui's FocusManager runs the repeats; the menu engine (MenuEngine.h) and its host test use the
 * same names. Header only, so libgui needs nothing from the menu layer. */
#ifndef LISTREPEAT_H
#define LISTREPEAT_H

namespace menu {
namespace engine {

enum {
	REPEAT_DELAY_MS = 400,
	REPEAT_START_MS = 120,
	REPEAT_FAST_MS  = 30,
	REPEAT_RAMP_MS  = 1500
};

inline int repeatInterval(int heldMs)
{
	if (heldMs <= REPEAT_DELAY_MS)
		return REPEAT_START_MS;
	if (heldMs >= REPEAT_RAMP_MS)
		return REPEAT_FAST_MS;
	return REPEAT_START_MS - (REPEAT_START_MS - REPEAT_FAST_MS) * (heldMs - REPEAT_DELAY_MS) /
	       (REPEAT_RAMP_MS - REPEAT_DELAY_MS);
}

} // namespace engine
} // namespace menu

#endif
