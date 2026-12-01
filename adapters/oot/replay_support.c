#include "gfx_priv.h"
/* Same optional HD hooks as the donor replay, disabled for this native test. */
GxTex *gx_hd_lookup(GxTex *tx,const GxTile *tl,const uint8_t *src,unsigned stride){
    (void)tx;(void)tl;(void)src;(void)stride;return NULL;
}
void gx_hd_free(GxTex *h){(void)h;}
