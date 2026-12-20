/* compat shim for <unknwn.h>: the COM base interface, enough to declare COM-style interfaces
 * (e.g. Bandicam's IBandiCapture). No COM runtime exists: objects are never created
 * (CoCreateInstance / the vendor DLLs are not available), so these are only declarations. */
#pragma once
#include "../ltcompat.h"
#ifdef __cplusplus
/* native/d3d9metal already declares IUnknown (D3D9MUnknown); use that one when it is around */
#if __has_include(<d3d9.h>)
#include <d3d9.h>
#endif
#endif
#ifndef LTCOMPAT_UNKNWN_H
#define LTCOMPAT_UNKNWN_H
#ifndef interface
#define interface struct
#endif
#define STDMETHOD(method)        virtual HRESULT STDMETHODCALLTYPE method
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#define STDMETHODIMP             HRESULT STDMETHODCALLTYPE
#define STDMETHODIMP_(type)      type STDMETHODCALLTYPE
#ifndef PURE
#define PURE = 0
#endif
#ifndef E_NOINTERFACE
#define E_NOINTERFACE ((HRESULT)0x80004002L)
#endif
#ifndef E_NOTIMPL
#define E_NOTIMPL     ((HRESULT)0x80004001L)
#endif
#ifdef __cplusplus
#ifndef D3D9M_NAMES_H
struct IUnknown {
    virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) = 0;
    virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
    virtual ULONG STDMETHODCALLTYPE Release() = 0;
};
#endif
typedef IUnknown *LPUNKNOWN;
#endif
#endif
