/* d3d9m_shell/dxerr.h - <dxerr.h> (DirectX error strings) for render_a's debug-only
 * OUTPUT_D3D_ERROR macro (d3d_utils.h). */
#ifndef LTMAC_D3D9M_SHELL_DXERR_H
#define LTMAC_D3D9M_SHELL_DXERR_H
#include "d3d9.h"
static inline const char *DXGetErrorString9(HRESULT hr) { (void)hr; return "D3D error"; }
static inline const char *DXGetErrorDescription9(HRESULT hr) { (void)hr; return "(d3d9metal: no description)"; }
#define DXGetErrorString9A DXGetErrorString9
#define DXGetErrorDescription9A DXGetErrorDescription9
#endif
