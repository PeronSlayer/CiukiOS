#ifndef _TRIDENT_DRIPRIV_H_
#define _TRIDENT_DRIPRIV_H_

#define TRIDENT_MAX_DRAWABLES 256

extern void GlxSetVisualConfigs(
    int nconfigs,
    __GLXvisualConfig *configs,
    void **configprivs
);

typedef struct {
  /* Nothing here yet */
  int dummy;
} TRIDENTConfigPrivRec, *TRIDENTConfigPrivPtr;

typedef struct {
  /* Nothing here yet */
  int dummy;
} TRIDENTDRIContextRec, *TRIDENTDRIContextPtr;

#endif
