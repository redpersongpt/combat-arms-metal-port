// wrapper_compile_check.cpp - compile-only check: render_a's CDirect3DDevice9Wrapper header
// (unmodified, from the Source tree) against the D3D9-on-Metal headers.  `make wrapcheck`.
#include <cassert>
#include <cstdint>

#include "d3d9m_names.h"

typedef uint32_t uint32;
#ifndef ASSERT
#define ASSERT(x) assert(x)
#endif

#include "d3d_device_wrapper.h"

// Instantiate every inline wrapper method that forwards to the device.
void wrapperSmoke(CDirect3DDevice9Wrapper& w, D3D9MTexture* t, D3D9MSurface* s, D3D9MVertexBuffer* vb) {
    D3DCAPS9 caps;
    w.GetDeviceCaps(&caps);
    D3DDISPLAYMODE dm;
    w.GetDisplayMode(&dm);
    w.SetRenderState(D3DRS_ZENABLE, TRUE);
    w.SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    w.SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    w.SetTexture(0, t);
    w.SetRenderTarget(s, nullptr);
    w.SetStreamSource(0, vb, 0, 32);
    w.SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    w.DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 2, nullptr, 20);
    w.SetVertexShader(nullptr);
    w.SetGammaRamp(D3DSGR_NO_CALIBRATION, nullptr);
    w.Present(nullptr, nullptr, nullptr, nullptr);
    D3D9MSurface* bb = nullptr;
    w.GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb);
    w.GetDevice()->StretchRect(s, nullptr, bb, nullptr, D3DTEXF_LINEAR);
    w.GetDevice()->ColorFill(s, nullptr, 0);
}
