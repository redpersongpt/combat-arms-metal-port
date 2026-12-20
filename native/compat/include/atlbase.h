/* compat shim for <atlbase.h>: there is no ATL/COM (NATIVE_PORT.md decision 6: IE embedding is not
 * ported). The header only exists so that includes resolve; code using ATL COM classes
 * (CComPtr, CAxWindow, IWebBrowser2) is patched out or replaced in native/game. */
#pragma once
#include "../ltcompat.h"
#include <unknwn.h>
