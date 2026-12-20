// sys/mac/text_null.cpp - replaces the GDI text/font code of kernel/src/sys/win
// (text_mgr.cpp, string_texture_mgr.cpp, system_font.cpp, dib_dc_mgr.cpp, ...) for the symbols
// the rest of the engine references. Nothing is rendered. (StringTextureManager is only used by
// clientmgr.cpp to flush its cache; that call is compiled out with DE_HEADLESS_CLIENT.)
//
// TODO(Phase 5): CoreText implementation (glyph rasterisation into the same texture caches).
#include "bdefs.h"
#include "text_mgr.h"

void tmgr_Init() {}
void tmgr_Term() {}
