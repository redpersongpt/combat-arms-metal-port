// ltb.cpp - see ltb.h.  Straight port of MacPort/tools/ltb/ltb.py.
#include "ltb.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <strings.h>

namespace ltb {

namespace {

struct LTBError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[noreturn]] void fail(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void fail(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    throw LTBError(buf);
}

struct Reader {
    const uint8_t* d;
    size_t pos, end;
    Reader(const uint8_t* data, size_t p, size_t e) : d(data), pos(p), end(e) {}
    void need(size_t n) const {
        if (pos + n > end) fail("unexpected end of data at 0x%zx (need %zu, %zu left)", pos, n, end - pos);
    }
    template <class T> T get() {
        need(sizeof(T));
        T v;
        std::memcpy(&v, d + pos, sizeof(T));
        pos += sizeof(T);
        return v;
    }
    uint8_t u8() { return get<uint8_t>(); }
    uint16_t u16() { return get<uint16_t>(); }
    uint32_t u32() { return get<uint32_t>(); }
    int32_t i32() { return get<int32_t>(); }
    float f32() { return get<float>(); }
    Vec3 vec3() { Vec3 v; v.x = f32(); v.y = f32(); v.z = f32(); return v; }
    Quat quat() { Quat q; q.x = f32(); q.y = f32(); q.z = f32(); q.w = f32(); return q; }
    void floats(float* out, size_t n) {
        need(4 * n);
        std::memcpy(out, d + pos, 4 * n);
        pos += 4 * n;
    }
    std::string str() {
        uint16_t n = u16();
        need(n);
        std::string s((const char*)d + pos, n);
        pos += n;
        return s;
    }
    void skip(size_t n) { need(n); pos += n; }
};

enum : uint32_t {
    VDT_POSITION = 0x0001, VDT_NORMAL = 0x0002, VDT_DIFFUSE = 0x0004, VDT_PSIZE = 0x0008,
    VDT_UVSETS_1 = 0x0010, VDT_UVSETS_2 = 0x0020, VDT_UVSETS_3 = 0x0040, VDT_UVSETS_4 = 0x0080,
    VDT_BASIS = 0x0100,
};

int uvSetCount(uint32_t f) {
    if (f & VDT_UVSETS_1) return 1;
    if (f & VDT_UVSETS_2) return 2;
    if (f & VDT_UVSETS_3) return 3;
    if (f & VDT_UVSETS_4) return 4;
    return 0;
}

// Mirror of GetVertexFlags_and_Size (d3d_utils.h).  Reads all streams.
// blends/idx receive per-vertex blend weights (nBlend floats) and 4 bone index bytes.
void readStreams(Reader& r, Mesh& m, int nBlend, bool indexed, std::vector<float>* blends,
                 std::vector<uint8_t>* idx) {
    const uint32_t n = m.vertCount;
    for (int s = 0; s < 4; s++) {
        uint32_t f = m.streamFlags[s];
        if (!f) continue;
        bool hasPN = (f & VDT_POSITION) && (f & VDT_NORMAL);
        int nuv = uvSetCount(f);
        size_t vsize = 0;
        if (hasPN) vsize += 12 + 4 * nBlend + (indexed ? 4 : 0) + 12;
        vsize += 8 * nuv;
        if (f & VDT_BASIS) vsize += 24;
        r.need(vsize * n);
        const uint8_t* base = r.d + r.pos;
        if (hasPN) {
            m.pos.resize(3 * n);
            m.nrm.resize(3 * n);
            if (nBlend && blends) blends->assign((size_t)nBlend * n, 0.0f);
            if (indexed && idx) idx->assign(4 * n, 0);
        }
        if (nuv) {
            m.uvSets = nuv;
            m.uv.resize(2 * n);
        }
        for (uint32_t v = 0; v < n; v++) {
            const uint8_t* p = base + v * vsize;
            if (hasPN) {
                std::memcpy(&m.pos[3 * v], p, 12); p += 12;
                if (nBlend) {
                    if (blends) std::memcpy(&(*blends)[(size_t)nBlend * v], p, 4 * nBlend);
                    p += 4 * nBlend;
                }
                if (indexed) {
                    if (idx) std::memcpy(&(*idx)[4 * v], p, 4);
                    p += 4;
                }
                std::memcpy(&m.nrm[3 * v], p, 12); p += 12;
            }
            if (nuv) {
                std::memcpy(&m.uv[2 * v], p, 8);   // set 0 only
                p += 8 * nuv;
            }
        }
        r.pos += vsize * n;
    }
}

void readIndices(Reader& r, Mesh& m) {
    size_t n = (size_t)m.polyCount * 3;
    r.need(2 * n);
    m.indices.resize(n);
    if (n) std::memcpy(m.indices.data(), r.d + r.pos, 2 * n);
    r.pos += 2 * n;
    for (uint16_t i : m.indices)
        if (i >= m.vertCount) fail("index %u out of range (%u verts)", i, m.vertCount);
}

void setSingleBone(Mesh& m, uint32_t node) {
    m.joints.assign(4 * m.vertCount, 0);
    m.weights.assign(4 * m.vertCount, 0.0f);
    for (uint32_t v = 0; v < m.vertCount; v++) {
        m.joints[4 * v] = (uint16_t)node;
        m.weights[4 * v] = 1.0f;
    }
}

void decodeRigid(Reader& r, Mesh& m) {
    m.kind = RO_RIGID;
    m.vertCount = r.u32(); m.polyCount = r.u32(); m.maxBonesPerTri = r.u32(); m.maxBonesPerVert = r.u32();
    for (auto& f : m.streamFlags) f = r.u32();
    m.boneEffector = r.u32();
    readStreams(r, m, 0, false, nullptr, nullptr);
    readIndices(r, m);
    setSingleBone(m, m.boneEffector);
}

void decodeVA(Reader& r, Mesh& m) {
    m.kind = RO_VERTEX_ANIM;
    m.vertCount = r.u32(); m.undupVertCount = r.u32(); m.polyCount = r.u32();
    m.maxBonesPerTri = r.u32(); m.maxBonesPerVert = r.u32();
    for (auto& f : m.streamFlags) f = r.u32();
    m.animNode = r.u32();
    m.boneEffector = r.u32();
    readStreams(r, m, 0, false, nullptr, nullptr);
    readIndices(r, m);
    uint32_t nd = r.u32();
    if (nd > 1000000) fail("bad VA dup map count %u", nd);
    for (uint32_t i = 0; i < nd; i++) {
        uint16_t a = r.u16(), b = r.u16();
        m.dupMap.emplace_back(a, b);
    }
    setSingleBone(m, m.boneEffector);
}

// D3D blending: stored weights w0..w(n-2), last = 1 - sum.
void finishWeights(const std::vector<float>& blends, int nWeights, uint32_t v, float out[4]) {
    float sum = 0;
    for (int k = 0; k < 4; k++) out[k] = 0;
    for (int k = 0; k < nWeights - 1 && k < 4; k++) {
        out[k] = blends[(size_t)(nWeights - 1) * v + k];
        sum += out[k];
    }
    if (nWeights - 1 < 4) out[nWeights - 1] = std::max(0.0f, 1.0f - sum);
}

void decodeSkel(Reader& r, Mesh& m) {
    m.kind = RO_SKELETAL;
    m.vertCount = r.u32(); m.polyCount = r.u32(); m.maxBonesPerTri = r.u32(); m.maxBonesPerVert = r.u32();
    bool reindexed = r.u8() != 0;
    for (auto& f : m.streamFlags) f = r.u32();
    m.matrixPalettes = r.u8() != 0;
    const uint32_t n = m.vertCount;
    m.joints.assign(4 * n, 0);
    m.weights.assign(4 * n, 0.0f);
    if (!m.matrixPalettes) {
        // eD3DRenderDirect: verts grouped by bone set, weights follow set bone order.
        int nbt = (int)m.maxBonesPerTri;
        if (nbt < 1 || nbt > 4) fail("bad max bones per tri %d", nbt);
        std::vector<float> blends;
        readStreams(r, m, nbt - 1, false, &blends, nullptr);
        readIndices(r, m);
        uint32_t nsets = r.u32();
        if (nsets > 100000) fail("bad bone set count %u", nsets);
        for (uint32_t v = 0; v < n; v++) m.weights[4 * v] = 1.0f;
        for (uint32_t s = 0; s < nsets; s++) {
            uint16_t first = r.u16(), cnt = r.u16();
            uint8_t bones[4];
            for (auto& b : bones) b = r.u8();
            r.u32();   // index into index buffer
            int nb = 0;
            while (nb < 4 && bones[nb] != 0xFF) nb++;
            for (uint32_t v = first; v < std::min<uint32_t>(first + cnt, n); v++) {
                float w[4] = {1, 0, 0, 0};
                if (nbt > 1 && !blends.empty()) finishWeights(blends, nbt, v, w);
                for (int k = 0; k < 4; k++) {
                    m.joints[4 * v + k] = k < nb ? bones[k] : 0;
                    m.weights[4 * v + k] = k < nb ? w[k] : 0.0f;
                }
            }
        }
    } else {
        r.u32(); r.u32();   // min/max bone
        int nbv = (int)m.maxBonesPerVert;
        if (nbv < 2 || nbv > 4) fail("bad max bones per vert %d", nbv);
        std::vector<uint32_t> reindex;
        if (reindexed) {
            uint32_t nb = r.u32();
            if (nb >= 10000) fail("crazy reindexed bone count %u", nb);
            reindex.resize(nb);
            for (auto& x : reindex) x = r.u32();
        }
        std::vector<float> blends;
        std::vector<uint8_t> idx;
        readStreams(r, m, nbv - 1, true, &blends, &idx);
        readIndices(r, m);
        for (uint32_t v = 0; v < n; v++) {
            float w[4] = {1, 0, 0, 0};
            if (!blends.empty()) finishWeights(blends, nbv, v, w);
            for (int k = 0; k < 4; k++) {
                uint32_t j = idx.empty() ? 0 : idx[4 * v + k];
                if (k >= nbv) w[k] = 0.0f;
                if (reindexed) j = j < reindex.size() ? reindex[j] : 0;
                m.joints[4 * v + k] = (uint16_t)j;
                m.weights[4 * v + k] = w[k];
            }
        }
    }
}

void readPiece(Reader& r, Model& model, bool decode) {
    Piece p;
    p.name = r.str();
    uint32_t nlods = r.u32();
    if (nlods > 64) fail("bad LOD count %u in piece '%s'", nlods, p.name.c_str());
    p.lodDists.resize(nlods);
    if (nlods) r.floats(p.lodDists.data(), nlods);
    p.minLodOffset = r.u32();
    p.maxLodOffset = r.u32();
    for (uint32_t l = 0; l < nlods; l++) {
        LOD lod;
        lod.numTextures = r.u32();
        for (auto& t : lod.textures) t = r.i32();
        lod.renderStyle = r.i32();
        lod.renderPriority = model.version >= 23 ? r.u8() : 0;
        lod.type = r.u32();
        lod.objSize = r.u32();
        size_t start = r.pos;
        r.need(lod.objSize);
        if (decode && lod.objSize && (lod.type == RO_RIGID || lod.type == RO_SKELETAL || lod.type == RO_VERTEX_ANIM)) {
            Reader sub(r.d, start, start + lod.objSize);
            try {
                if (lod.type == RO_RIGID) decodeRigid(sub, lod.mesh);
                else if (lod.type == RO_SKELETAL) decodeSkel(sub, lod.mesh);
                else decodeVA(sub, lod.mesh);
                lod.hasMesh = true;
                if (sub.pos != sub.end) lod.error = "render object not fully consumed";
            } catch (const LTBError& e) {
                lod.hasMesh = false;
                lod.mesh = Mesh();
                lod.error = e.what();
            }
            if (!lod.error.empty()) model.warnings.push_back("piece '" + p.name + "': " + lod.error);
        } else if (lod.type != RO_NULL && lod.type != RO_RIGID && lod.type != RO_SKELETAL && lod.type != RO_VERTEX_ANIM) {
            model.warnings.push_back("piece '" + p.name + "': unknown render object type " + std::to_string(lod.type));
        }
        r.pos = start + lod.objSize;
        if (model.version >= 23) {
            uint8_t nu = r.u8();
            r.need(nu);
            lod.usedNodes.assign(r.d + r.pos, r.d + r.pos + nu);
            r.pos += nu;
        }
        p.lods.push_back(std::move(lod));
    }
    model.pieces.push_back(std::move(p));
}

void readNodeRec(Reader& r, Model& m, int parent, int depth) {
    if (depth > 512) fail("node tree too deep");
    Node n;
    n.name = r.str();
    n.fileIndex = r.u16();
    n.flags = r.u8();
    float f[16];
    r.floats(f, 16);
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) n.bind.m[i][j] = f[4 * i + j];
    n.parent = parent;
    int me = (int)m.nodes.size();
    if (parent >= 0) m.nodes[parent].children.push_back(me);
    m.nodes.push_back(std::move(n));
    uint32_t nchild = r.u32();
    if (nchild > 4096) fail("bad child count %u", nchild);
    for (uint32_t i = 0; i < nchild; i++) readNodeRec(r, m, me, depth + 1);
}

void readAnim(Reader& r, const Model& m, Anim& a) {
    a.dims = r.vec3();
    a.name = r.str();
    a.compression = r.u32();
    a.interpolationMs = r.u32();
    uint32_t nkf = r.u32();
    if (nkf > 1000000) fail("bad keyframe count %u", nkf);
    a.times.resize(nkf);
    a.commands.resize(nkf);
    for (uint32_t k = 0; k < nkf; k++) {
        a.times[k] = r.u32();
        a.commands[k] = r.str();
    }
    uint32_t comp = a.compression;
    if (comp > 3) fail("anim '%s': unknown compression type %u", a.name.c_str(), comp);
    a.tracks.resize(m.nodes.size());
    // node data follows the node hierarchy recursively == flat preorder order
    for (size_t ni = 0; ni < m.nodes.size(); ni++) {
        NodeTrack& tr = a.tracks[ni];
        if (comp == CMP_NONE) {
            uint8_t isVertex = r.u8();
            if (nkf == 0) fail("anim '%s' has no keyframes", a.name.c_str());
            if (isVertex) {
                tr.isVertex = true;
                tr.vertexFrames.resize(nkf);
                for (uint32_t k = 0; k < nkf; k++) {
                    uint32_t nv = r.u32();
                    tr.vertexFrames[k].resize(3 * (size_t)nv);
                    if (nv) r.floats(tr.vertexFrames[k].data(), 3 * (size_t)nv);
                }
            } else {
                tr.pos.resize(nkf);
                tr.rot.resize(nkf);
                for (uint32_t k = 0; k < nkf; k++) tr.pos[k] = r.vec3();
                for (uint32_t k = 0; k < nkf; k++) tr.rot[k] = r.quat();
            }
        } else {
            bool pos16 = comp == CMP_RELEVANT_16;
            bool rot16 = comp == CMP_RELEVANT_16 || comp == CMP_RELEVANT_ROT16;
            uint32_t npos = r.u32();
            if (npos > std::max<uint32_t>(nkf, 1)) fail("anim '%s': %u pos keys > %u keyframes", a.name.c_str(), npos, nkf);
            tr.pos.resize(npos);
            for (uint32_t k = 0; k < npos; k++) {
                if (pos16) {
                    int16_t x = r.get<int16_t>(), y = r.get<int16_t>(), z = r.get<int16_t>();
                    tr.pos[k] = Vec3(x / 16.0f, y / 16.0f, z / 16.0f);
                } else {
                    tr.pos[k] = r.vec3();
                }
            }
            uint32_t nrot = r.u32();
            if (nrot > std::max<uint32_t>(nkf, 1)) fail("anim '%s': %u rot keys > %u keyframes", a.name.c_str(), nrot, nkf);
            tr.rot.resize(nrot);
            for (uint32_t k = 0; k < nrot; k++) {
                if (rot16) {
                    const float s = 1.0f / 32767.0f;
                    int16_t x = r.get<int16_t>(), y = r.get<int16_t>(), z = r.get<int16_t>(), w = r.get<int16_t>();
                    tr.rot[k] = Quat{x * s, y * s, z * s, w * s};
                } else {
                    tr.rot[k] = r.quat();
                }
            }
        }
    }
}

// v18 (only FX/WATERFALL2.LTB) has an unknown block before the anim count.
void skipLegacyBlock(Reader& r, Model& m) {
    uint32_t want = m.alloc[1];   // parent_anims
    size_t start = r.pos;
    for (size_t off = 0; off < 512; off += 4) {
        size_t p = start + off;
        if (p + 4 > r.end) break;
        uint32_t v;
        std::memcpy(&v, r.d + p, 4);
        if (v != want) continue;
        Reader t(r.d, p + 4, r.end);
        try {
            if (want) {
                Anim a;
                readAnim(t, m, a);
            }
        } catch (const LTBError&) {
            continue;
        }
        r.pos = p;
        m.warnings.push_back("skipped legacy block before animations");
        return;
    }
    fail("could not locate animation section in v%u file", m.version);
}

void postProcess(Model& m) {
    for (auto& n : m.nodes) n.invBind = vm::inverse(n.bind);
    for (auto& n : m.nodes)
        n.localBind = n.parent < 0 ? n.bind : m.nodes[n.parent].invBind * n.bind;
}

}  // namespace

int Model::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); i++)
        if (!strcasecmp(nodes[i].name.c_str(), name.c_str())) return (int)i;
    return -1;
}

int Model::findAnim(const std::string& name) const {
    for (size_t i = 0; i < anims.size(); i++)
        if (!strcasecmp(anims[i].name.c_str(), name.c_str())) return (int)i;
    return -1;
}

int Model::findWeightSet(const std::string& name) const {
    for (size_t i = 0; i < weightSets.size(); i++)
        if (!strcasecmp(weightSets[i].name.c_str(), name.c_str())) return (int)i;
    return -1;
}

Vec3 Model::animTranslation(size_t i) const {
    if (!animBindings.empty() && i < animBindings[0].size()) return animBindings[0][i].translation;
    return Vec3();
}

std::unique_ptr<Model> loadMemory(const uint8_t* data, size_t size, bool decodeMeshes, std::string* err) {
    auto m = std::make_unique<Model>();
    try {
        if (size < 24) fail("file too small");
        if (data[0] != 1) {
            const char* kind = data[0] == 5 ? "D3D render style" : data[0] == 9 ? "chunked LTBHeader container" : "unknown";
            fail("LTB file type %u (%s) - not a D3D model file", data[0], kind);
        }
        Reader r(data, 20, size);
        m->version = r.u32();
        if (m->version < 18 || m->version > 25) m->warnings.push_back("unexpected model version");
        int nalloc = m->version >= 23 ? 15 : 14;
        for (int i = 0; i < nalloc; i++) m->alloc[i] = r.u32();
        m->commandString = r.str();
        m->visRadius = r.f32();
        uint32_t nobb = r.u32();
        if (nobb > 10000) fail("bad OBB count %u", nobb);
        r.skip((size_t)nobb * 68);
        uint32_t npieces = r.u32();
        if (npieces > 1024) fail("bad piece count %u", npieces);
        for (uint32_t i = 0; i < npieces; i++) readPiece(r, *m, decodeMeshes);
        readNodeRec(r, *m, -1, 0);
        uint32_t nws = r.u32();
        if (nws > 10000) fail("bad weight set count %u", nws);
        for (uint32_t i = 0; i < nws; i++) {
            WeightSet ws;
            ws.name = r.str();
            uint32_t nw = r.u32();
            if (nw != m->nodes.size()) fail("weight set '%s' has %u weights for %zu nodes", ws.name.c_str(), nw, m->nodes.size());
            ws.weights.resize(nw);
            r.floats(ws.weights.data(), nw);
            m->weightSets.push_back(std::move(ws));
        }
        uint32_t nchild = r.u32();
        if (nchild < 1 || nchild > 256) fail("bad child model count %u", nchild);
        for (uint32_t i = 1; i < nchild; i++) m->childModels.push_back(r.str());
        if (m->version < 23) skipLegacyBlock(r, *m);
        uint32_t nanims = r.u32();
        if (nanims > 100000) fail("bad anim count %u", nanims);
        m->anims.resize(nanims);
        for (uint32_t i = 0; i < nanims; i++) readAnim(r, *m, m->anims[i]);
        uint32_t nsock = r.u32();
        if (nsock > 10000) fail("bad socket count %u", nsock);
        for (uint32_t i = 0; i < nsock; i++) {
            Socket s;
            s.node = r.u32();
            if (s.node >= m->nodes.size()) fail("socket node index %u out of range", s.node);
            s.name = r.str();
            s.rot = r.quat();
            s.pos = r.vec3();
            s.scale = r.vec3();
            m->sockets.push_back(std::move(s));
        }
        m->animBindings.resize(nchild);
        for (uint32_t c = 0; c < nchild; c++) {
            uint32_t nb = r.u32();
            if (nb > 100000) fail("bad anim binding count %u", nb);
            for (uint32_t i = 0; i < nb; i++) {
                AnimBinding b;
                b.name = r.str();
                b.dims = r.vec3();
                b.translation = r.vec3();
                m->animBindings[c].push_back(std::move(b));
            }
        }
    } catch (const LTBError& e) {
        if (err) *err = e.what();
        return nullptr;
    }
    postProcess(*m);
    return m;
}

std::unique_ptr<Model> load(const std::string& path, bool decodeMeshes, std::string* err) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "cannot open " + path;
        return nullptr;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> buf(n > 0 ? (size_t)n : 0);
    size_t got = n > 0 ? fread(buf.data(), 1, buf.size(), f) : 0;
    fclose(f);
    if (got != buf.size()) {
        if (err) *err = "short read " + path;
        return nullptr;
    }
    auto m = loadMemory(buf.data(), buf.size(), decodeMeshes, err);
    if (m) m->path = path;
    return m;
}

}  // namespace ltb
