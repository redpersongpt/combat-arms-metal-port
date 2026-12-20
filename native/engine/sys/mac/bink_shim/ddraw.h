// engine/sys/mac/bink_shim/ddraw.h - the part of <ddraw.h> that the engine's binkvideomgrimpl.h
// needs: the surface type of the BinkIsSoftwareCursor function pointer typedef (Bink's DirectDraw
// cursor helper; the engine never calls it with a surface). Only on the include path of
// binkvideomgrimpl.cpp (mk/engine.mk).
#ifndef LTMAC_BINK_DDRAW_H
#define LTMAC_BINK_DDRAW_H

typedef struct IDirectDrawSurface IDirectDrawSurface;
typedef IDirectDrawSurface *LPDIRECTDRAWSURFACE;

#endif
