/*****************************************************************************
 * font.h - C functions to call IPLFont singleton class
 *****************************************************************************/
#ifdef __cplusplus
extern "C" {
#endif

void IplFont_drawInit(GXColor fontColor);
void IplFont_drawString(int x, int y, char *string, float scale, bool centered);
void IplFont_drawStringBold(int x, int y, char *string, float scale, bool centered);   /* drawn twice, 1 px apart */
int IplFont_getStringWidth(char *string, float scale);

#ifdef __cplusplus
}
#endif
