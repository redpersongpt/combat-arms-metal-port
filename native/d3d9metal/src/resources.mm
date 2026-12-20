// resources.mm - textures, surfaces, vertex/index buffers, declarations, shaders, queries.
#include "internal.h"

#include <algorithm>
#include <cstring>

using namespace d3d9m;

// ---------------------------------------------------------------------------------------------
// storage
// ---------------------------------------------------------------------------------------------
namespace d3d9m {

static UINT fullMipCount(UINT w, UINT h) {
    UINT n = 1;
    while (w > 1 || h > 1) { w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1; n++; }
    return n;
}

D3D9MTexStorage* createStorage(D3D9MDevice* dev, D3DRESOURCETYPE type, UINT w, UINT h, UINT levels, UINT faces,
                               DWORD usage, D3DFORMAT fmt, D3DPOOL pool, HRESULT* hr) {
    const FormatInfo* fi = formatInfo(fmt);
    if (!fi || !w || !h) {
        logf("unsupported texture format %u (%ux%u)", (unsigned)fmt, w, h);
        if (hr) *hr = D3DERR_INVALIDCALL;
        return nullptr;
    }
    D3D9MDeviceImpl* I = dev->m;
    D3D9MTexStorage* st = new D3D9MTexStorage;
    st->dev = dev;
    st->type = type;
    st->format = fmt;
    st->fi = fi;
    st->width = w;
    st->height = h;
    const UINT maxLevels = fullMipCount(w, h);
    if (usage & D3DUSAGE_AUTOGENMIPMAP) levels = (levels == 0 || levels > 1) ? maxLevels : 1;
    st->levels = (levels == 0 || levels > maxLevels) ? maxLevels : levels;
    if (fi->blockBytes && (usage & D3DUSAGE_AUTOGENMIPMAP)) st->levels = 1;   // no GPU mip gen for BC
    st->faces = faces;
    st->usage = usage;
    st->pool = pool;
    st->cpuOnly = pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH;
    st->lv.resize((size_t)faces * st->levels);
    st->surfaces.assign((size_t)faces * st->levels, nullptr);
    if (st->cpuOnly) {
        for (UINT f = 0; f < faces; f++)
            for (UINT l = 0; l < st->levels; l++) {
                LevelData& L = st->level(f, l);
                L.shadow.assign((size_t)d3dPitch(fi, st->levelWidth(l)) * d3dRows(fi, st->levelHeight(l)), 0);
                L.shadowValid = true;
            }
        if (hr) *hr = D3D_OK;
        return st;
    }
    MTLTextureDescriptor* d = [MTLTextureDescriptor new];
    d.textureType = faces == 6 ? MTLTextureTypeCube : MTLTextureType2D;
    d.pixelFormat = fi->mtl;
    d.width = w;
    d.height = h;
    d.mipmapLevelCount = st->levels;
    const bool rt = (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0 || fi->depth;
    MTLTextureUsage u = MTLTextureUsageShaderRead;
    if (rt) u |= MTLTextureUsageRenderTarget;
    if (!isIdentitySwizzle(fi->swizzle)) u |= MTLTextureUsagePixelFormatView;
    d.usage = u;
    d.storageMode = rt ? MTLStorageModePrivate : MTLStorageModeShared;
    st->tex = [I->dev newTextureWithDescriptor:d];
    if (!st->tex) {
        delete st;
        if (hr) *hr = D3DERR_OUTOFVIDEOMEMORY;
        return nullptr;
    }
    st->sampleView = st->tex;
    if (!isIdentitySwizzle(fi->swizzle))
        st->sampleView = [st->tex newTextureViewWithPixelFormat:fi->mtl
                                                    textureType:d.textureType
                                                         levels:NSMakeRange(0, st->levels)
                                                         slices:NSMakeRange(0, faces)
                                                        swizzle:fi->swizzle];
    st->lockable = !fi->depth;
    // Metal does not initialise texture memory; a D3D9 depth-stencil surface starts out with
    // defined contents in practice (drivers clear it), and the engine draws stencil-tested
    // geometry before its first stencil Clear in some paths (R1).
    st->needsInitClear = fi->depth;
    if (hr) *hr = D3D_OK;
    return st;
}

void destroyStorage(D3D9MTexStorage* st) {
    if (!st) return;
    @autoreleasepool {   // R4: IOGPU's dealloc autoreleases
        if (D3D9MDeviceImpl* I = st->dev ? st->dev->m : nullptr) {   // R4: deferred release
            I->retire(st->sampleView, st->lastUse);
            I->retire(st->tex, st->lastUse);
        }
        for (D3D9MSurface* s : st->surfaces) {
            if (!s) continue;
            s->m_storage = nullptr;
            s->m_container = nullptr;
            delete s;
        }
        delete st;
    }
}

D3D9MSurface* storageSurface(D3D9MTexStorage* st, UINT face, UINT level, D3D9MBaseTexture* container) {
    const size_t idx = (size_t)face * st->levels + level;
    if (!st->surfaces[idx]) {
        D3D9MSurface* s = new D3D9MSurface;
        s->m_device = st->dev;
        s->m_storage = st;
        s->m_face = face;
        s->m_level = level;
        s->m_container = container;
        st->surfaces[idx] = s;
    }
    return st->surfaces[idx];
}

D3D9MSurface* createStandaloneSurface(D3D9MDevice* dev, UINT w, UINT h, DWORD usage, D3DFORMAT fmt, D3DPOOL pool,
                                      HRESULT* hr) {
    D3D9MTexStorage* st = createStorage(dev, D3DRTYPE_SURFACE, w, h, 1, 1, usage, fmt, pool, hr);
    if (!st) return nullptr;
    D3D9MSurface* s = new D3D9MSurface;
    s->m_device = dev;
    s->m_storage = st;
    st->surfaces[0] = s;   // owned by the surface itself (no container)
    return s;
}

D3D9MBufferData* createBuffer(D3D9MDevice* dev, UINT length, DWORD usage, D3DPOOL pool) {
    D3D9MBufferData* b = new D3D9MBufferData;
    b->length = length;
    b->usage = usage;
    b->pool = pool;
    b->buf = [dev->m->dev newBufferWithLength:std::max<UINT>(length, 16) options:MTLResourceStorageModeShared];
    return b;
}

void bufferUsed(D3D9MBufferData* b, uint64_t serial) { b->lastUse = serial; }

}  // namespace d3d9m

// ---------------------------------------------------------------------------------------------
// device-side texture helpers
// ---------------------------------------------------------------------------------------------
void D3D9MDeviceImpl::uploadRegion(D3D9MTexStorage* st, UINT face, UINT level, const RECT& rIn) {
    const FormatInfo* fi = st->fi;
    LevelData& L = st->level(face, level);
    const UINT lw = st->levelWidth(level), lh = st->levelHeight(level);
    RECT r = rIn;
    if (fi->blockBytes) {   // whole blocks
        r.left &= ~3; r.top &= ~3;
        r.right = std::min<LONG>((r.right + 3) & ~3, (LONG)((lw + 3) & ~3u));
        r.bottom = std::min<LONG>((r.bottom + 3) & ~3, (LONG)((lh + 3) & ~3u));
    }
    r.right = std::min<LONG>(r.right, fi->blockBytes ? (LONG)((lw + 3) & ~3u) : (LONG)lw);
    r.bottom = std::min<LONG>(r.bottom, fi->blockBytes ? (LONG)((lh + 3) & ~3u) : (LONG)lh);
    if (r.right <= r.left || r.bottom <= r.top) return;
    const UINT pitch = d3dPitch(fi, lw);
    const UINT rw = (UINT)(r.right - r.left), rh = (UINT)(r.bottom - r.top);
    // Metal region (clamped to the real level size for BC).
    MTLRegion region = MTLRegionMake2D((NSUInteger)r.left, (NSUInteger)r.top, std::min<UINT>(rw, lw - (UINT)r.left),
                                       std::min<UINT>(rh, lh - (UINT)r.top));
    const uint8_t* src;
    std::vector<uint8_t> conv;
    NSUInteger srcPitch;
    UINT rows;
    if (fi->blockBytes) {
        src = L.shadow.data() + (size_t)(r.top / 4) * pitch + (size_t)(r.left / 4) * fi->blockBytes;
        srcPitch = pitch;
        rows = rh / 4;
    } else if (fi->conv == CONV_NONE) {
        src = L.shadow.data() + (size_t)r.top * pitch + (size_t)r.left * fi->bitsPerPixel / 8;
        srcPitch = pitch;
        rows = rh;
    } else {
        const UINT bpp = mtlBytesPerPixel(fi->mtl);
        conv.resize((size_t)rw * rh * bpp);
        for (UINT y = 0; y < rh; y++)
            convertRowToMTL(fi, L.shadow.data() + (size_t)(r.top + y) * pitch + (size_t)r.left * fi->bitsPerPixel / 8,
                            conv.data() + (size_t)y * rw * bpp, rw);
        src = conv.data();
        srcPitch = (NSUInteger)rw * bpp;
        rows = rh;
    }
    stats.textureUploads++;
    if (st->tex.storageMode == MTLStorageModeShared && !inUse(st->lastUse)) {
        [st->tex replaceRegion:region mipmapLevel:level slice:face withBytes:src bytesPerRow:srcPitch bytesPerImage:0];
        return;
    }
    // The texture may still be read by queued GPU work: copy through the command stream so
    // earlier draws see the old contents (D3D ordering).
    const size_t size = (size_t)srcPitch * rows;
    ensureCmd();   // the ring belongs to the current frame
    RingAlloc a = ring.alloc(size, 256);
    memcpy(a.ptr, src, size);
    id<MTLBlitCommandEncoder> be = blitEncoder();
    [be copyFromBuffer:a.buf
               sourceOffset:a.offset
          sourceBytesPerRow:srcPitch
        sourceBytesPerImage:size
                 sourceSize:region.size
                  toTexture:st->tex
           destinationSlice:face
           destinationLevel:level
          destinationOrigin:region.origin];
    [be endEncoding];
    st->lastUse = curSerial;
}

void D3D9MDeviceImpl::readbackLevel(D3D9MTexStorage* st, UINT face, UINT level) {
    const FormatInfo* fi = st->fi;
    LevelData& L = st->level(face, level);
    const UINT lw = st->levelWidth(level), lh = st->levelHeight(level);
    const UINT pitch = d3dPitch(fi, lw), rows = d3dRows(fi, lh);
    L.shadow.resize((size_t)pitch * rows);
    if (fi->depth || !st->tex) {
        L.shadowValid = true;
        return;
    }
    flushPendingClears();
    const NSUInteger mPitch = fi->blockBytes ? pitch : (NSUInteger)lw * mtlBytesPerPixel(fi->mtl);
    id<MTLBuffer> buf = [dev newBufferWithLength:mPitch * rows options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> be = blitEncoder();
    [be copyFromTexture:st->tex
                     sourceSlice:face
                     sourceLevel:level
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake(lw, lh, 1)
                        toBuffer:buf
               destinationOffset:0
          destinationBytesPerRow:mPitch
        destinationBytesPerImage:mPitch * rows];
    [be endEncoding];
    submit(true, false);
    const uint8_t* p = (const uint8_t*)buf.contents;
    if (fi->blockBytes) memcpy(L.shadow.data(), p, (size_t)pitch * rows);
    else
        for (UINT y = 0; y < rows; y++) convertRowFromMTL(fi, p + y * mPitch, L.shadow.data() + (size_t)y * pitch, lw);
    L.shadowValid = true;
    retire(buf, serialCounter);   // R4: the completion queue may still hold it (deferred release)
}

void D3D9MDeviceImpl::syncShadowIfNeeded(D3D9MTexStorage* st, UINT face, UINT level) {
    LevelData& L = st->level(face, level);
    if (L.shadowValid) return;
    if (st->gpuWritten) readbackLevel(st, face, level);
    else {
        L.shadow.assign((size_t)d3dPitch(st->fi, st->levelWidth(level)) * d3dRows(st->fi, st->levelHeight(level)), 0);
        L.shadowValid = true;
    }
}

void D3D9MDeviceImpl::generateMips(D3D9MTexStorage* st) {
    st->mipsDirty = false;
    if (!st->tex || st->levels < 2 || st->fi->blockBytes) return;
    id<MTLBlitCommandEncoder> be = blitEncoder();
    [be generateMipmapsForTexture:st->tex];
    [be endEncoding];
    st->lastUse = curSerial;
    for (UINT f = 0; f < st->faces; f++)
        for (UINT l = 1; l < st->levels; l++) st->level(f, l).shadowValid = false;
    st->gpuWritten = true;
}

// ---------------------------------------------------------------------------------------------
// lock helpers
// ---------------------------------------------------------------------------------------------
static HRESULT storageLock(D3D9MTexStorage* st, UINT face, UINT level, D3DLOCKED_RECT* out, const RECT* pr, DWORD flags) {
    if (!st || level >= st->levels || face >= st->faces || !out) return D3DERR_INVALIDCALL;
    if (!st->lockable) return D3DERR_INVALIDCALL;
    LevelData& L = st->level(face, level);
    if (L.locked) return D3DERR_INVALIDCALL;
    const UINT lw = st->levelWidth(level), lh = st->levelHeight(level);
    const FormatInfo* fi = st->fi;
    if (!st->cpuOnly) {
        D3D9MDeviceImpl* I = st->dev->m;
        if (flags & D3DLOCK_DISCARD) {
            L.shadow.resize((size_t)d3dPitch(fi, lw) * d3dRows(fi, lh));
            L.shadowValid = true;
        } else {
            I->syncShadowIfNeeded(st, face, level);
        }
    }
    RECT r = pr ? *pr : RECT{0, 0, (LONG)lw, (LONG)lh};
    if (!(flags & (D3DLOCK_READONLY | D3DLOCK_NO_DIRTY_UPDATE))) st->addDirty(pr, level);   // (UpdateTexture)
    const UINT pitch = d3dPitch(fi, lw);
    size_t off = fi->blockBytes ? (size_t)(r.top / 4) * pitch + (size_t)(r.left / 4) * fi->blockBytes
                                : (size_t)r.top * pitch + (size_t)r.left * fi->bitsPerPixel / 8;
    out->Pitch = (INT)pitch;
    out->pBits = L.shadow.data() + off;
    L.locked = true;
    L.lockRect = r;
    L.lockFlags = flags;
    return D3D_OK;
}

static HRESULT storageUnlock(D3D9MTexStorage* st, UINT face, UINT level) {
    if (!st || level >= st->levels || face >= st->faces) return D3DERR_INVALIDCALL;
    LevelData& L = st->level(face, level);
    if (!L.locked) return D3DERR_INVALIDCALL;
    L.locked = false;
    if (!st->cpuOnly && !(L.lockFlags & D3DLOCK_READONLY)) {
        st->dev->m->uploadRegion(st, face, level, L.lockRect);
        if (level == 0 && (st->usage & D3DUSAGE_AUTOGENMIPMAP)) st->mipsDirty = true;
    }
    return D3D_OK;
}

static void fillDesc(D3D9MTexStorage* st, UINT level, D3DSURFACE_DESC* d) {
    d->Format = st->format;
    d->Type = D3DRTYPE_SURFACE;
    d->Usage = st->usage;
    d->Pool = st->pool;
    d->MultiSampleType = D3DMULTISAMPLE_NONE;
    d->MultiSampleQuality = 0;
    d->Width = st->levelWidth(level);
    d->Height = st->levelHeight(level);
}

// ---------------------------------------------------------------------------------------------
// public resource classes
// ---------------------------------------------------------------------------------------------
HRESULT D3D9MResource::GetDevice(D3D9MDevice** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m_device;
    if (m_device) m_device->AddRef();
    return D3D_OK;
}

D3D9MBaseTexture::~D3D9MBaseTexture() { D3D9M_API_LOCK(m_device); destroyStorage(m_storage); }
DWORD D3D9MBaseTexture::GetLevelCount() { D3D9M_API_LOCK(m_device); return m_storage ? m_storage->levels : 0; }
void D3D9MBaseTexture::GenerateMipSubLevels() {
    D3D9M_API_LOCK(m_device);
    if (m_storage && !m_storage->cpuOnly) m_storage->mipsDirty = true;
}

HRESULT D3D9MTexture::GetLevelDesc(UINT Level, D3DSURFACE_DESC* pDesc) {
    D3D9M_API_LOCK(m_device);
    if (!pDesc || Level >= m_storage->levels) return D3DERR_INVALIDCALL;
    fillDesc(m_storage, Level, pDesc);
    return D3D_OK;
}
HRESULT D3D9MTexture::GetSurfaceLevel(UINT Level, D3D9MSurface** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp || Level >= m_storage->levels) return D3DERR_INVALIDCALL;
    *pp = storageSurface(m_storage, 0, Level, this);
    (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MTexture::LockRect(UINT Level, D3DLOCKED_RECT* p, CONST RECT* r, DWORD f) { D3D9M_API_LOCK(m_device); return storageLock(m_storage, 0, Level, p, r, f); }
HRESULT D3D9MTexture::UnlockRect(UINT Level) { D3D9M_API_LOCK(m_device); return storageUnlock(m_storage, 0, Level); }
HRESULT D3D9MTexture::AddDirtyRect(CONST RECT* r) {
    D3D9M_API_LOCK(m_device);
    if (!m_storage) return D3DERR_INVALIDCALL;
    m_storage->addDirty(r, 0);
    return D3D_OK;
}

HRESULT D3D9MCubeTexture::GetLevelDesc(UINT Level, D3DSURFACE_DESC* pDesc) {
    D3D9M_API_LOCK(m_device);
    if (!pDesc || Level >= m_storage->levels) return D3DERR_INVALIDCALL;
    fillDesc(m_storage, Level, pDesc);
    return D3D_OK;
}
HRESULT D3D9MCubeTexture::GetCubeMapSurface(D3DCUBEMAP_FACES Face, UINT Level, D3D9MSurface** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp || Level >= m_storage->levels || (UINT)Face >= 6) return D3DERR_INVALIDCALL;
    *pp = storageSurface(m_storage, (UINT)Face, Level, this);
    (*pp)->AddRef();
    return D3D_OK;
}
HRESULT D3D9MCubeTexture::LockRect(D3DCUBEMAP_FACES Face, UINT Level, D3DLOCKED_RECT* p, CONST RECT* r, DWORD f) {
    D3D9M_API_LOCK(m_device);
    return storageLock(m_storage, (UINT)Face, Level, p, r, f);
}
HRESULT D3D9MCubeTexture::UnlockRect(D3DCUBEMAP_FACES Face, UINT Level) { D3D9M_API_LOCK(m_device); return storageUnlock(m_storage, (UINT)Face, Level); }

D3D9MSurface::~D3D9MSurface() {
    D3D9M_API_LOCK(m_device);
    // Stand-alone surfaces own their storage; texture levels are destroyed by the texture.
    if (!m_container && m_storage) {
        D3D9MTexStorage* st = m_storage;
        st->surfaces[0] = nullptr;
        m_storage = nullptr;
        destroyStorage(st);
    }
}
ULONG D3D9MSurface::AddRef() { return m_container ? m_container->AddRef() : D3D9MUnknown::AddRef(); }
ULONG D3D9MSurface::Release() { return m_container ? m_container->Release() : D3D9MUnknown::Release(); }
HRESULT D3D9MSurface::GetContainer(REFIID, void** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    if (m_container) {
        m_container->AddRef();
        *pp = m_container;
        return D3D_OK;
    }
    *pp = m_device;
    if (m_device) m_device->AddRef();
    return D3D_OK;
}
HRESULT D3D9MSurface::GetDesc(D3DSURFACE_DESC* d) {
    D3D9M_API_LOCK(m_device);
    if (!d || !m_storage) return D3DERR_INVALIDCALL;
    fillDesc(m_storage, m_level, d);
    if (!m_container) d->Type = D3DRTYPE_SURFACE;
    return D3D_OK;
}
HRESULT D3D9MSurface::LockRect(D3DLOCKED_RECT* p, CONST RECT* r, DWORD f) { D3D9M_API_LOCK(m_device); return storageLock(m_storage, m_face, m_level, p, r, f); }
HRESULT D3D9MSurface::UnlockRect() { D3D9M_API_LOCK(m_device); return storageUnlock(m_storage, m_face, m_level); }

// ---- buffers ----
static HRESULT bufferLock(D3D9MDevice* dev, D3D9MBufferData* b, UINT off, UINT size, void** pp, DWORD flags) {
    if (!b || !pp || off > b->length) return D3DERR_INVALIDCALL;
    D3D9MDeviceImpl* I = dev->m;
    auto newBacking = [&]() -> id<MTLBuffer> {
        for (size_t i = 0; i < b->retired.size(); i++) {
            if (!I->inUse(b->retired[i].lastUse)) {
                id<MTLBuffer> r = b->retired[i].buf;
                b->retired.erase(b->retired.begin() + (long)i);
                return r;
            }
        }
        if (b->retired.size() > 64) {   // pathological: wait for the oldest backing
            I->waitSerial(b->retired.front().lastUse);
            id<MTLBuffer> r = b->retired.front().buf;
            b->retired.erase(b->retired.begin());
            return r;
        }
        return [I->dev newBufferWithLength:std::max<UINT>(b->length, 16) options:MTLResourceStorageModeShared];
    };
    if (I->inUse(b->lastUse)) {
        if (flags & D3DLOCK_DISCARD) {
            b->retired.push_back({b->buf, b->lastUse});
            b->buf = newBacking();
            b->lastUse = 0;
            I->stats.bufferRenames++;
        } else if (!(flags & (D3DLOCK_NOOVERWRITE | D3DLOCK_READONLY))) {
            // Plain lock of a buffer the GPU still reads: rename and keep the contents.
            id<MTLBuffer> old = b->buf;
            b->retired.push_back({old, b->lastUse});
            b->buf = newBacking();
            memcpy(b->buf.contents, old.contents, b->length);
            b->lastUse = 0;
            I->stats.bufferRenames++;
        }
    }
    *pp = (uint8_t*)b->buf.contents + off;
    b->locked = true;
    return D3D_OK;
}

// R4: the backings go through the device's deferred release (see D3D9MDeviceImpl::graveyard)
static void destroyBuffer(D3D9MDevice* dev, D3D9MBufferData* b) {
    if (!b) return;
    @autoreleasepool {   // IOGPU's dealloc autoreleases
        if (D3D9MDeviceImpl* I = dev ? dev->m : nullptr) {
            I->retire(b->buf, b->lastUse);
            for (auto& r : b->retired) I->retire(r.buf, r.lastUse);
        }
        delete b;
    }
}

D3D9MVertexBuffer::~D3D9MVertexBuffer() { D3D9M_API_LOCK(m_device); destroyBuffer(m_device, m_buf); }
HRESULT D3D9MVertexBuffer::Lock(UINT o, UINT s, void** pp, DWORD f) { D3D9M_API_LOCK(m_device); return bufferLock(m_device, m_buf, o, s, pp, f); }
HRESULT D3D9MVertexBuffer::Unlock() { D3D9M_API_LOCK(m_device); m_buf->locked = false; return D3D_OK; }
HRESULT D3D9MVertexBuffer::GetDesc(D3DVERTEXBUFFER_DESC* d) {
    D3D9M_API_LOCK(m_device);
    if (!d) return D3DERR_INVALIDCALL;
    d->Format = D3DFMT_VERTEXDATA;
    d->Type = D3DRTYPE_VERTEXBUFFER;
    d->Usage = m_buf->usage;
    d->Pool = m_buf->pool;
    d->Size = m_buf->length;
    d->FVF = m_buf->fvf;
    return D3D_OK;
}

D3D9MIndexBuffer::~D3D9MIndexBuffer() { D3D9M_API_LOCK(m_device); destroyBuffer(m_device, m_buf); }
HRESULT D3D9MIndexBuffer::Lock(UINT o, UINT s, void** pp, DWORD f) { D3D9M_API_LOCK(m_device); return bufferLock(m_device, m_buf, o, s, pp, f); }
HRESULT D3D9MIndexBuffer::Unlock() { D3D9M_API_LOCK(m_device); m_buf->locked = false; return D3D_OK; }
HRESULT D3D9MIndexBuffer::GetDesc(D3DINDEXBUFFER_DESC* d) {
    D3D9M_API_LOCK(m_device);
    if (!d) return D3DERR_INVALIDCALL;
    d->Format = m_buf->format;
    d->Type = D3DRTYPE_INDEXBUFFER;
    d->Usage = m_buf->usage;
    d->Pool = m_buf->pool;
    d->Size = m_buf->length;
    return D3D_OK;
}

// ---- declarations / shaders / queries ----
HRESULT D3D9MVertexDeclaration::GetDevice(D3D9MDevice** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m_device;
    m_device->AddRef();
    return D3D_OK;
}
HRESULT D3D9MVertexDeclaration::GetDeclaration(D3DVERTEXELEMENT9* p, UINT* n) {
    D3D9M_API_LOCK(m_device);
    if (!n) return D3DERR_INVALIDCALL;
    if (p) memcpy(p, m_elements, sizeof(D3DVERTEXELEMENT9) * (m_count + 1));
    *n = m_count + 1;
    return D3D_OK;
}

D3D9MShaderBase::~D3D9MShaderBase() {
    D3D9M_API_LOCK(m_device);
    delete[] m_code;
    if (m_replacement) m_replacement->Release();
}
HRESULT D3D9MShaderBase::GetDevice(D3D9MDevice** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m_device;
    m_device->AddRef();
    return D3D_OK;
}
HRESULT D3D9MShaderBase::GetFunction(void* p, UINT* size) {
    D3D9M_API_LOCK(m_device);
    if (!size) return D3DERR_INVALIDCALL;
    if (p) memcpy(p, m_code, m_codeSize);
    *size = m_codeSize;
    return D3D_OK;
}
void D3D9MShaderBase::SetReplacement(D3D9MCustomPipeline* p) {
    D3D9M_API_LOCK(m_device);
    if (p) p->AddRef();
    if (m_replacement) m_replacement->Release();
    m_replacement = p;
    if (m_device) m_device->m->dirty = ~0u;
}

D3D9MCustomPipeline::~D3D9MCustomPipeline() {
    if (m_vertexFunction) CFRelease(m_vertexFunction);
    if (m_fragmentFunction) CFRelease(m_fragmentFunction);
}

HRESULT D3D9MQuery::GetDevice(D3D9MDevice** pp) {
    D3D9M_API_LOCK(m_device);
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = m_device;
    m_device->AddRef();
    return D3D_OK;
}
DWORD D3D9MQuery::GetDataSize() {
    D3D9M_API_LOCK(m_device);
    switch (m_type) {
        case D3DQUERYTYPE_EVENT: return sizeof(D3D9M_BOOL);
        case D3DQUERYTYPE_OCCLUSION: return sizeof(DWORD);
        case D3DQUERYTYPE_TIMESTAMP:
        case D3DQUERYTYPE_TIMESTAMPFREQ: return sizeof(uint64_t);
        case D3DQUERYTYPE_TIMESTAMPDISJOINT: return sizeof(D3D9M_BOOL);
        default: return 0;
    }
}
HRESULT D3D9MQuery::Issue(DWORD flags) {
    D3D9M_API_LOCK(m_device);
    if (flags & D3DISSUE_END) {
        D3D9MDeviceImpl* I = m_device->m;
        m_serial = I->cmd ? I->curSerial : I->serialCounter;
    }
    return D3D_OK;
}
HRESULT D3D9MQuery::GetData(void* p, DWORD size, DWORD flags) {
    D3D9M_API_LOCK(m_device);
    D3D9MDeviceImpl* I = m_device->m;
    if (I->inUse(m_serial)) {
        if ((flags & D3DGETDATA_FLUSH) && I->cmd && m_serial == I->curSerial) I->submit(false, false);
        return S_FALSE;
    }
    if (p && size) {
        switch (m_type) {
            case D3DQUERYTYPE_EVENT: if (size >= sizeof(D3D9M_BOOL)) *(D3D9M_BOOL*)p = TRUE; break;
            case D3DQUERYTYPE_OCCLUSION: if (size >= sizeof(DWORD)) *(DWORD*)p = 1; break;   // not measured
            case D3DQUERYTYPE_TIMESTAMPFREQ: if (size >= 8) *(uint64_t*)p = 1000000000ull; break;
            case D3DQUERYTYPE_TIMESTAMP: if (size >= 8) *(uint64_t*)p = (uint64_t)(CACurrentMediaTime() * 1e9); break;
            default: memset(p, 0, size); break;
        }
    }
    return S_OK;
}
