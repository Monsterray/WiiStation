/* sub_cache.c - see sub_cache.h */
#include "sub_cache.h"

void sub_cache_init(SubCache *c, unsigned char *data)
{
	c->data = data;
	c->first = -1;
	c->count = 0;
	c->bad = -1;
}

const unsigned char *sub_cache_get(SubCache *c, int sector, sub_cache_read_fn rd, void *ctx)
{
	if (sector < 0)
		return NULL;
	if (c->first < 0 || sector < c->first || sector >= c->first + SUB_CACHE_SECTORS) {
		const int first = sector & ~(SUB_CACHE_SECTORS - 1);
		long got;

		if (first == c->bad)
			return NULL;   /* this window failed: the next poll would only wait out the same timeout */
		c->first = -1;
		got = rd(ctx, first, c->data, SUB_CACHE_BYTES);
		if (got < 0) {
			c->bad = first;
			return NULL;
		}
		c->first = first;
		c->count = (int)(got / SUB_CACHE_FRAME);
	}
	if (sector >= c->first + c->count)
		return NULL;   /* past the end of the .sub: known from the window, no read */
	return c->data + (size_t)(sector - c->first) * SUB_CACHE_FRAME;
}
