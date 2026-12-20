// d3dx_effect.mm - ID3DXBuffer, ID3DXEffectPool, ID3DXEffect (registry-backed, see d3dx_fxlib.h),
// D3DXCreateEffect*, D3DXAssembleShader and the shader-object replacement hook.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "d3d9m_d3dx.h"
#include "d3dx_fxlib.h"
#include "internal.h"

using namespace d3d9m;

// =============================================================================================
// ID3DXBuffer
// =============================================================================================
namespace {
class Buffer final : public ID3DXBuffer {
public:
    explicit Buffer(size_t n) : data_(n) {}
    void* GetBufferPointer() override { return data_.empty() ? nullptr : data_.data(); }
    DWORD GetBufferSize() override { return (DWORD)data_.size(); }
    std::vector<uint8_t> data_;
};

class EffectPool final : public ID3DXEffectPool {};

ID3DXBuffer* makeBuffer(const void* p, size_t n) {
    Buffer* b = new Buffer(n);
    if (p && n) memcpy(b->data_.data(), p, n);
    return b;
}
ID3DXBuffer* makeTextBuffer(const std::string& s) { return makeBuffer(s.c_str(), s.size() + 1); }

std::string firstLine(const void* src, UINT len) {
    const char* p = (const char*)src;
    std::string s;
    for (UINT i = 0; i < len && s.size() < 60; i++) {
        if (p[i] == '\n' || p[i] == '\r') {
            if (!s.empty()) break;
            continue;
        }
        s += (p[i] >= 32 && p[i] < 127) ? p[i] : '?';
    }
    return s;
}
}  // namespace

HRESULT D3DXCreateBuffer(DWORD n, LPD3DXBUFFER* pp) {
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = new Buffer(n);
    return D3D_OK;
}

HRESULT D3DXCreateEffectPool(LPD3DXEFFECTPOOL* pp) {
    if (!pp) return D3DERR_INVALIDCALL;
    *pp = new EffectPool;
    return D3D_OK;
}

// =============================================================================================
// ID3DXEffect
// =============================================================================================
namespace {

struct Param {
    const fx::ParamDef* def;
    std::vector<float> value;          // rows*cols*max(1,elements), row-major per element
    D3D9MBaseTexture* tex = nullptr;   // texture parameters (ref held)
    size_t count() const { return value.size(); }
};

struct Pass {
    const fx::PassDef* def;
    D3D9MCustomPipeline* pipe = nullptr;   // vs/ps of the pass (null when the pass sets neither)
    struct Bind { int reg; const fx::SamplerDef* smp; Param* tex; };
    std::vector<Bind> binds;
};

struct Technique {
    const fx::TechniqueDef* def;
    std::vector<Pass> passes;
};

class Effect final : public ID3DXEffect {
public:
    D3D9MDevice* dev_ = nullptr;
    const fx::EffectDef* def_ = nullptr;
    ID3DXEffectPool* pool_ = nullptr;
    std::vector<Param> params_;
    std::vector<Technique> techs_;
    Technique* cur_ = nullptr;
    // Begin/End state
    bool inBegin_ = false;
    int activePass_ = -1;
    DWORD beginFlags_ = 0;
    struct SavedRS { DWORD state, value; };
    struct SavedSamp { DWORD reg, state, value; };
    std::vector<SavedRS> savedRS_;
    std::vector<SavedSamp> savedSamp_;
    std::vector<std::pair<DWORD, D3D9MBaseTexture*>> savedTex_;
    bool savedShaders_ = false;
    D3D9MCustomPipeline* savedPipe_ = nullptr;
    std::vector<float> savedVSConst_, savedPSConst_;

    ~Effect() override {
        if (inBegin_) End();
        for (Param& p : params_)
            if (p.tex) p.tex->Release();
        for (Technique& t : techs_)
            for (Pass& p : t.passes)
                if (p.pipe) p.pipe->Release();
        if (pool_) pool_->Release();
        if (dev_) dev_->Release();
    }

    HRESULT init(D3D9MDevice* dev, const fx::EffectDef* def, ID3DXEffectPool* pool, std::string& err) {
        dev_ = dev;
        dev_->AddRef();
        def_ = def;
        pool_ = pool;
        if (pool_) pool_->AddRef();
        params_.reserve(def->params.size());
        for (const fx::ParamDef& pd : def->params) {
            Param p;
            p.def = &pd;
            const int n = pd.type == D3DXPT_TEXTURE ? 0 : pd.rows * pd.cols * std::max(1, pd.elements);
            p.value.assign(n, 0.0f);
            for (int i = 0; i < n && i < (int)pd.defaults.size(); i++) p.value[i] = pd.defaults[i];
            params_.push_back(std::move(p));
        }
        techs_.reserve(def->techniques.size());
        for (const fx::TechniqueDef& td : def->techniques) {
            Technique t;
            t.def = &td;
            for (const fx::PassDef& pd : td.passes) {
                Pass ps;
                ps.def = &pd;
                if (!pd.vsEntry.empty() || !pd.psEntry.empty()) {
                    D3D9MCustomPipelineDesc d;
                    d.mslSource = def->msl;
                    d.vertexEntry = pd.vsEntry.empty() ? nullptr : pd.vsEntry.c_str();
                    d.fragmentEntry = pd.psEntry.empty() ? nullptr : pd.psEntry.c_str();
                    std::string dbg = def->name + ":" + td.name + ":" + pd.name;
                    d.debugName = dbg.c_str();
                    char eb[1024] = {0};
                    if (FAILED(dev->CreateCustomPipeline(&d, &ps.pipe, eb, sizeof eb))) {
                        err = "d3d9m: MSL port of " + def->name + " (" + dbg + ") failed to compile: " + eb;
                        return E_FAIL;
                    }
                }
                for (const fx::SamplerBind& b : pd.samplers) {
                    const fx::SamplerDef* sd = nullptr;
                    for (const fx::SamplerDef& s : def->samplers)
                        if (s.name == b.sampler) sd = &s;
                    Param* tp = sd ? findByName(sd->texture.c_str()) : nullptr;
                    ps.binds.push_back({b.reg, sd, tp});
                }
                t.passes.push_back(ps);
            }
            techs_.push_back(std::move(t));
        }
        cur_ = techs_.empty() ? nullptr : &techs_[0];
        return D3D_OK;
    }

    // ---- handle resolution (handles are pointers into params_/techs_/passes, else names) ----
    Param* findByName(const char* n) {
        if (!n) return nullptr;
        for (Param& p : params_)
            if (p.def->name == n) return &p;
        return nullptr;
    }
    Param* param(D3DXHANDLE h) {
        if (!h) return nullptr;
        if (!params_.empty()) {
            const Param* b = params_.data();
            const Param* e = b + params_.size();
            const Param* p = (const Param*)h;
            if (p >= b && p < e) return const_cast<Param*>(p);
        }
        return findByName(h);
    }
    Technique* tech(D3DXHANDLE h) {
        if (!h) return nullptr;
        for (Technique& t : techs_)
            if ((const char*)&t == h) return &t;
        for (Technique& t : techs_)
            if (t.def->name == h) return &t;
        return nullptr;
    }
    Pass* passOf(D3DXHANDLE h) {
        for (Technique& t : techs_)
            for (Pass& p : t.passes)
                if ((const char*)&p == h) return &p;
        return nullptr;
    }

    // ---- descs ----
    HRESULT GetDesc(D3DXEFFECT_DESC* d) override {
        if (!d) return D3DERR_INVALIDCALL;
        d->Creator = "d3d9metal (hand-ported MSL)";
        d->Parameters = (UINT)params_.size();
        d->Techniques = (UINT)techs_.size();
        d->Functions = 0;
        return D3D_OK;
    }
    HRESULT GetParameterDesc(D3DXHANDLE h, D3DXPARAMETER_DESC* d) override {
        Param* p = param(h);
        if (!p || !d) return D3DERR_INVALIDCALL;
        memset(d, 0, sizeof *d);
        d->Name = p->def->name.c_str();
        d->Semantic = nullptr;
        d->Class = p->def->cls;
        d->Type = p->def->type;
        d->Rows = p->def->rows;
        d->Columns = p->def->cols;
        d->Elements = p->def->elements;
        d->Bytes = p->def->type == D3DXPT_TEXTURE ? sizeof(void*) : (UINT)(p->count() * 4);
        return D3D_OK;
    }
    HRESULT GetTechniqueDesc(D3DXHANDLE h, D3DXTECHNIQUE_DESC* d) override {
        Technique* t = tech(h);
        if (!t || !d) return D3DERR_INVALIDCALL;
        d->Name = t->def->name.c_str();
        d->Passes = (UINT)t->passes.size();
        d->Annotations = 0;
        return D3D_OK;
    }
    HRESULT GetPassDesc(D3DXHANDLE h, D3DXPASS_DESC* d) override {
        Pass* p = passOf(h);
        if (!p || !d) return D3DERR_INVALIDCALL;
        d->Name = p->def->name.c_str();
        d->Annotations = 0;
        d->pVertexShaderFunction = nullptr;
        d->pPixelShaderFunction = nullptr;
        return D3D_OK;
    }
    HRESULT GetFunctionDesc(D3DXHANDLE, D3DXFUNCTION_DESC*) override { return D3DERR_INVALIDCALL; }

    // ---- handles ----
    D3DXHANDLE GetParameter(D3DXHANDLE parent, UINT i) override {
        if (parent || i >= params_.size()) return nullptr;
        return (D3DXHANDLE)&params_[i];
    }
    D3DXHANDLE GetParameterByName(D3DXHANDLE parent, const char* n) override {
        if (parent) return nullptr;   // no struct parameters in the ported effects
        return (D3DXHANDLE)findByName(n);
    }
    D3DXHANDLE GetParameterBySemantic(D3DXHANDLE, const char*) override { return nullptr; }   // none declared
    D3DXHANDLE GetParameterElement(D3DXHANDLE, UINT) override { return nullptr; }
    D3DXHANDLE GetTechnique(UINT i) override { return i < techs_.size() ? (D3DXHANDLE)&techs_[i] : nullptr; }
    D3DXHANDLE GetTechniqueByName(const char* n) override {
        if (!n) return nullptr;
        for (Technique& t : techs_)
            if (t.def->name == n) return (D3DXHANDLE)&t;
        return nullptr;
    }
    D3DXHANDLE GetPass(D3DXHANDLE ht, UINT i) override {
        Technique* t = tech(ht);
        return t && i < t->passes.size() ? (D3DXHANDLE)&t->passes[i] : nullptr;
    }
    D3DXHANDLE GetPassByName(D3DXHANDLE ht, const char* n) override {
        Technique* t = tech(ht);
        if (!t || !n) return nullptr;
        for (Pass& p : t->passes)
            if (p.def->name == n) return (D3DXHANDLE)&p;
        return nullptr;
    }
    D3DXHANDLE GetFunction(UINT) override { return nullptr; }
    D3DXHANDLE GetFunctionByName(const char*) override { return nullptr; }
    D3DXHANDLE GetAnnotation(D3DXHANDLE, UINT) override { return nullptr; }
    D3DXHANDLE GetAnnotationByName(D3DXHANDLE, const char*) override { return nullptr; }

    // ---- values ----
    // Writes `n` floats into the parameter (D3DX: extra values are ignored, missing keep old).
    HRESULT setFloats(D3DXHANDLE h, const float* f, size_t n) {
        Param* p = param(h);
        if (!p || !f || p->def->type == D3DXPT_TEXTURE || p->def->type == D3DXPT_STRING) return D3DERR_INVALIDCALL;
        const size_t c = std::min(n, p->count());
        for (size_t i = 0; i < c; i++) {
            float v = f[i];
            if (p->def->type == D3DXPT_BOOL) v = v != 0.0f ? 1.0f : 0.0f;
            else if (p->def->type == D3DXPT_INT) v = (float)(int)v;
            p->value[i] = v;
        }
        return D3D_OK;
    }
    HRESULT getFloats(D3DXHANDLE h, float* f, size_t n) {
        Param* p = param(h);
        if (!p || !f || p->def->type == D3DXPT_TEXTURE || p->def->type == D3DXPT_STRING) return D3DERR_INVALIDCALL;
        for (size_t i = 0; i < n; i++) f[i] = i < p->count() ? p->value[i] : 0.0f;
        return D3D_OK;
    }
    // Matrices: `transpose` stores M^T.  Partial matrices take the top-left rows x cols.
    HRESULT setMatrices(D3DXHANDLE h, const D3DXMATRIX* const* m, UINT count, bool transpose) {
        Param* p = param(h);
        if (!p || !m || p->def->type != D3DXPT_FLOAT) return D3DERR_INVALIDCALL;
        const int R = p->def->rows, C = p->def->cols, E = std::max(1, p->def->elements);
        for (UINT e = 0; e < count && (int)e < E; e++)
            for (int r = 0; r < R; r++)
                for (int c = 0; c < C; c++) p->value[(e * R + r) * C + c] = transpose ? m[e]->m[c][r] : m[e]->m[r][c];
        return D3D_OK;
    }
    HRESULT getMatrices(D3DXHANDLE h, D3DXMATRIX* m, UINT count, bool transpose) {
        Param* p = param(h);
        if (!p || !m || p->def->type != D3DXPT_FLOAT) return D3DERR_INVALIDCALL;
        const int R = p->def->rows, C = p->def->cols, E = std::max(1, p->def->elements);
        for (UINT e = 0; e < count; e++) {
            memset(&m[e], 0, sizeof(D3DMATRIX));
            if ((int)e >= E) continue;
            for (int r = 0; r < R; r++)
                for (int c = 0; c < C; c++) {
                    const float v = p->value[(e * R + r) * C + c];
                    if (transpose) m[e].m[c][r] = v;
                    else m[e].m[r][c] = v;
                }
        }
        return D3D_OK;
    }

    HRESULT SetValue(D3DXHANDLE h, const void* data, UINT bytes) override {
        Param* p = param(h);
        if (!p || !data) return D3DERR_INVALIDCALL;
        if (p->def->type == D3DXPT_TEXTURE) {
            if (bytes < sizeof(void*)) return D3DERR_INVALIDCALL;
            return SetTexture(h, *(D3D9MBaseTexture* const*)data);
        }
        if (p->def->type == D3DXPT_BOOL || p->def->type == D3DXPT_INT) {
            const int* iv = (const int*)data;
            for (size_t i = 0; i < p->count() && (i + 1) * 4 <= bytes; i++)
                p->value[i] = p->def->type == D3DXPT_BOOL ? (iv[i] != 0) : (float)iv[i];
            return D3D_OK;
        }
        return setFloats(h, (const float*)data, bytes / 4);
    }
    HRESULT GetValue(D3DXHANDLE h, void* data, UINT bytes) override {
        Param* p = param(h);
        if (!p || !data) return D3DERR_INVALIDCALL;
        if (p->def->type == D3DXPT_TEXTURE) {
            if (bytes < sizeof(void*)) return D3DERR_INVALIDCALL;
            return GetTexture(h, (D3D9MBaseTexture**)data);
        }
        if (p->def->type == D3DXPT_BOOL || p->def->type == D3DXPT_INT) {
            int* iv = (int*)data;
            for (size_t i = 0; i < p->count() && (i + 1) * 4 <= bytes; i++) iv[i] = (int)p->value[i];
            return D3D_OK;
        }
        return getFloats(h, (float*)data, bytes / 4);
    }
    HRESULT SetBool(D3DXHANDLE h, D3D9M_BOOL b) override { float f = b ? 1.0f : 0.0f; return setFloats(h, &f, 1); }
    HRESULT GetBool(D3DXHANDLE h, D3D9M_BOOL* b) override {
        float f;
        HRESULT hr = getFloats(h, &f, 1);
        if (SUCCEEDED(hr) && b) *b = f != 0.0f;
        return b ? hr : D3DERR_INVALIDCALL;
    }
    HRESULT SetBoolArray(D3DXHANDLE h, const D3D9M_BOOL* b, UINT n) override {
        if (!b) return D3DERR_INVALIDCALL;
        std::vector<float> f(n);
        for (UINT i = 0; i < n; i++) f[i] = b[i] ? 1.0f : 0.0f;
        return setFloats(h, f.data(), n);
    }
    HRESULT GetBoolArray(D3DXHANDLE h, D3D9M_BOOL* b, UINT n) override {
        if (!b) return D3DERR_INVALIDCALL;
        std::vector<float> f(n);
        HRESULT hr = getFloats(h, f.data(), n);
        for (UINT i = 0; i < n; i++) b[i] = f[i] != 0.0f;
        return hr;
    }
    HRESULT SetInt(D3DXHANDLE h, INT n) override { float f = (float)n; return setFloats(h, &f, 1); }
    HRESULT GetInt(D3DXHANDLE h, INT* n) override {
        float f;
        if (!n) return D3DERR_INVALIDCALL;
        HRESULT hr = getFloats(h, &f, 1);
        *n = (INT)f;
        return hr;
    }
    HRESULT SetIntArray(D3DXHANDLE h, const INT* v, UINT n) override {
        if (!v) return D3DERR_INVALIDCALL;
        std::vector<float> f(n);
        for (UINT i = 0; i < n; i++) f[i] = (float)v[i];
        return setFloats(h, f.data(), n);
    }
    HRESULT GetIntArray(D3DXHANDLE h, INT* v, UINT n) override {
        if (!v) return D3DERR_INVALIDCALL;
        std::vector<float> f(n);
        HRESULT hr = getFloats(h, f.data(), n);
        for (UINT i = 0; i < n; i++) v[i] = (INT)f[i];
        return hr;
    }
    HRESULT SetFloat(D3DXHANDLE h, FLOAT f) override { return setFloats(h, &f, 1); }
    HRESULT GetFloat(D3DXHANDLE h, FLOAT* f) override { return getFloats(h, f, 1); }
    HRESULT SetFloatArray(D3DXHANDLE h, const FLOAT* f, UINT n) override { return setFloats(h, f, n); }
    HRESULT GetFloatArray(D3DXHANDLE h, FLOAT* f, UINT n) override { return getFloats(h, f, n); }
    // SetVector: a vector fills cols components (per element for arrays: element 0 only).
    HRESULT SetVector(D3DXHANDLE h, const D3DXVECTOR4* v) override {
        Param* p = param(h);
        if (!p || !v) return D3DERR_INVALIDCALL;
        return setFloats(h, &v->x, std::min<size_t>(4, (size_t)p->def->cols * p->def->rows));
    }
    HRESULT GetVector(D3DXHANDLE h, D3DXVECTOR4* v) override {
        if (!v) return D3DERR_INVALIDCALL;
        *v = D3DXVECTOR4(0, 0, 0, 0);
        Param* p = param(h);
        if (!p) return D3DERR_INVALIDCALL;
        return getFloats(h, &v->x, std::min<size_t>(4, p->count()));
    }
    HRESULT SetVectorArray(D3DXHANDLE h, const D3DXVECTOR4* v, UINT n) override {
        Param* p = param(h);
        if (!p || !v) return D3DERR_INVALIDCALL;
        const int C = p->def->cols;
        std::vector<float> f;
        for (UINT i = 0; i < n; i++) f.insert(f.end(), &v[i].x, &v[i].x + C);
        return setFloats(h, f.data(), f.size());
    }
    HRESULT GetVectorArray(D3DXHANDLE h, D3DXVECTOR4* v, UINT n) override {
        Param* p = param(h);
        if (!p || !v) return D3DERR_INVALIDCALL;
        const int C = p->def->cols;
        std::vector<float> f((size_t)n * C);
        HRESULT hr = getFloats(h, f.data(), f.size());
        for (UINT i = 0; i < n; i++) {
            v[i] = D3DXVECTOR4(0, 0, 0, 0);
            memcpy(&v[i].x, &f[(size_t)i * C], C * 4);
        }
        return hr;
    }
    HRESULT SetMatrix(D3DXHANDLE h, const D3DXMATRIX* m) override { return setMatrices(h, &m, 1, false); }
    HRESULT GetMatrix(D3DXHANDLE h, D3DXMATRIX* m) override { return getMatrices(h, m, 1, false); }
    HRESULT SetMatrixArray(D3DXHANDLE h, const D3DXMATRIX* m, UINT n) override {
        if (!m) return D3DERR_INVALIDCALL;
        std::vector<const D3DXMATRIX*> v(n);
        for (UINT i = 0; i < n; i++) v[i] = &m[i];
        return setMatrices(h, v.data(), n, false);
    }
    HRESULT GetMatrixArray(D3DXHANDLE h, D3DXMATRIX* m, UINT n) override { return getMatrices(h, m, n, false); }
    HRESULT SetMatrixPointerArray(D3DXHANDLE h, const D3DXMATRIX** m, UINT n) override {
        return setMatrices(h, m, n, false);
    }
    HRESULT GetMatrixPointerArray(D3DXHANDLE h, D3DXMATRIX** m, UINT n) override {
        if (!m) return D3DERR_INVALIDCALL;
        for (UINT i = 0; i < n; i++) getMatrices(h, m[i], 1, false);
        return D3D_OK;
    }
    HRESULT SetMatrixTranspose(D3DXHANDLE h, const D3DXMATRIX* m) override { return setMatrices(h, &m, 1, true); }
    HRESULT GetMatrixTranspose(D3DXHANDLE h, D3DXMATRIX* m) override { return getMatrices(h, m, 1, true); }
    HRESULT SetMatrixTransposeArray(D3DXHANDLE h, const D3DXMATRIX* m, UINT n) override {
        if (!m) return D3DERR_INVALIDCALL;
        std::vector<const D3DXMATRIX*> v(n);
        for (UINT i = 0; i < n; i++) v[i] = &m[i];
        return setMatrices(h, v.data(), n, true);
    }
    HRESULT GetMatrixTransposeArray(D3DXHANDLE h, D3DXMATRIX* m, UINT n) override { return getMatrices(h, m, n, true); }
    HRESULT SetMatrixTransposePointerArray(D3DXHANDLE h, const D3DXMATRIX** m, UINT n) override {
        return setMatrices(h, m, n, true);
    }
    HRESULT GetMatrixTransposePointerArray(D3DXHANDLE h, D3DXMATRIX** m, UINT n) override {
        if (!m) return D3DERR_INVALIDCALL;
        for (UINT i = 0; i < n; i++) getMatrices(h, m[i], 1, true);
        return D3D_OK;
    }
    HRESULT SetString(D3DXHANDLE, const char*) override { return D3DERR_INVALIDCALL; }   // no string params
    HRESULT GetString(D3DXHANDLE, const char**) override { return D3DERR_INVALIDCALL; }
    // Like D3DX, the effect holds a reference to the textures it is given.
    HRESULT SetTexture(D3DXHANDLE h, D3D9MBaseTexture* t) override {
        Param* p = param(h);
        if (!p || p->def->type != D3DXPT_TEXTURE) return D3DERR_INVALIDCALL;
        if (t) t->AddRef();
        if (p->tex) p->tex->Release();
        p->tex = t;
        return D3D_OK;
    }
    HRESULT GetTexture(D3DXHANDLE h, D3D9MBaseTexture** pt) override {
        Param* p = param(h);
        if (!p || !pt || p->def->type != D3DXPT_TEXTURE) return D3DERR_INVALIDCALL;
        *pt = p->tex;
        if (p->tex) p->tex->AddRef();
        return D3D_OK;
    }
    HRESULT GetPixelShader(D3DXHANDLE, D3D9MPixelShader**) override { return D3DERR_INVALIDCALL; }
    HRESULT GetVertexShader(D3DXHANDLE, D3D9MVertexShader**) override { return D3DERR_INVALIDCALL; }
    HRESULT SetArrayRange(D3DXHANDLE, UINT, UINT) override { return D3D_OK; }

    // ---- ID3DXEffect ----
    HRESULT GetPool(ID3DXEffectPool** pp) override {
        if (!pp) return D3DERR_INVALIDCALL;
        *pp = pool_;
        if (pool_) pool_->AddRef();
        return D3D_OK;
    }
    HRESULT SetTechnique(D3DXHANDLE h) override {
        Technique* t = tech(h);
        if (!t) return D3DERR_INVALIDCALL;
        cur_ = t;
        return D3D_OK;
    }
    D3DXHANDLE GetCurrentTechnique() override { return (D3DXHANDLE)cur_; }
    HRESULT ValidateTechnique(D3DXHANDLE h) override { return tech(h) ? D3D_OK : D3DERR_INVALIDCALL; }
    HRESULT FindNextValidTechnique(D3DXHANDLE h, D3DXHANDLE* next) override {
        if (!next) return D3DERR_INVALIDCALL;
        size_t start = 0;
        if (h) {
            Technique* t = tech(h);
            if (!t) return D3DERR_INVALIDCALL;
            start = (size_t)(t - techs_.data()) + 1;
        }
        *next = start < techs_.size() ? (D3DXHANDLE)&techs_[start] : nullptr;
        return D3D_OK;   // D3DX returns S_OK with a NULL handle when there is none left
    }
    D3D9M_BOOL IsParameterUsed(D3DXHANDLE hp, D3DXHANDLE ht) override {
        Param* p = param(hp);
        Technique* t = tech(ht);
        if (!p || !t) return FALSE;
        if (p->def->reg >= 0) return TRUE;   // conservatively: numeric parameters are uploaded
        for (Pass& ps : t->passes)
            for (Pass::Bind& b : ps.binds)
                if (b.tex == p) return TRUE;
        return FALSE;
    }

    std::vector<float> constantBlock() const {
        std::vector<float> c((size_t)def_->numRegs * 4, 0.0f);
        for (const Param& p : params_) {
            const fx::ParamDef& d = *p.def;
            if (d.reg < 0) continue;
            const int E = std::max(1, d.elements);
            for (int e = 0; e < E; e++)
                for (int r = 0; r < d.rows; r++) {
                    const int reg = d.reg + e * d.rows + r;
                    if (reg >= def_->numRegs) continue;
                    for (int k = 0; k < d.cols; k++) c[(size_t)reg * 4 + k] = p.value[(size_t)(e * d.rows + r) * d.cols + k];
                }
        }
        return c;
    }

    HRESULT Begin(UINT* passes, DWORD flags) override {
        if (!cur_) return D3DERR_INVALIDCALL;
        if (inBegin_) End();
        inBegin_ = true;
        activePass_ = -1;
        beginFlags_ = flags;
        if (passes) *passes = (UINT)cur_->passes.size();
        savedRS_.clear();
        savedSamp_.clear();
        savedTex_.clear();
        savedShaders_ = false;
        if (flags & D3DXFX_DONOTSAVESTATE) return D3D_OK;
        auto haveRS = [&](DWORD s) {
            for (auto& x : savedRS_)
                if (x.state == s) return true;
            return false;
        };
        for (Pass& p : cur_->passes) {
            for (const fx::StateDef& s : p.def->renderStates)
                if (!haveRS(s.state)) {
                    DWORD v = 0;
                    dev_->GetRenderState((D3DRENDERSTATETYPE)s.state, &v);
                    savedRS_.push_back({s.state, v});
                }
            if (flags & D3DXFX_DONOTSAVESAMPLERSTATE) continue;
            for (Pass::Bind& b : p.binds) {
                bool have = false;
                for (auto& t : savedTex_) have |= t.first == (DWORD)b.reg;
                if (!have) {
                    D3D9MBaseTexture* t = nullptr;
                    dev_->GetTexture(b.reg, &t);   // AddRef'd, released in End
                    savedTex_.push_back({(DWORD)b.reg, t});
                }
                if (!b.smp) continue;
                for (const fx::StateDef& s : b.smp->states) {
                    bool hs = false;
                    for (auto& x : savedSamp_) hs |= x.reg == (DWORD)b.reg && x.state == s.state;
                    if (hs) continue;
                    DWORD v = 0;
                    dev_->GetSamplerState(b.reg, (D3DSAMPLERSTATETYPE)s.state, &v);
                    savedSamp_.push_back({(DWORD)b.reg, s.state, v});
                }
            }
        }
        if (!(flags & D3DXFX_DONOTSAVESHADERSTATE)) {
            savedShaders_ = true;
            dev_->GetCustomPipeline(&savedPipe_);
            const UINT n = (UINT)def_->numRegs;
            savedVSConst_.assign((size_t)n * 4, 0.0f);
            savedPSConst_.assign((size_t)n * 4, 0.0f);
            dev_->GetVertexShaderConstantF(0, savedVSConst_.data(), n);
            dev_->GetPixelShaderConstantF(0, savedPSConst_.data(), n);
        }
        return D3D_OK;
    }

    void applyParams(Pass& p) {
        for (Pass::Bind& b : p.binds) dev_->SetTexture(b.reg, b.tex ? b.tex->tex : nullptr);
        if (def_->numRegs) {
            std::vector<float> c = constantBlock();
            dev_->SetVertexShaderConstantF(0, c.data(), def_->numRegs);
            dev_->SetPixelShaderConstantF(0, c.data(), def_->numRegs);
        }
    }

    HRESULT BeginPass(UINT i) override {
        if (!inBegin_ || !cur_ || i >= cur_->passes.size() || activePass_ >= 0) return D3DERR_INVALIDCALL;
        Pass& p = cur_->passes[i];
        activePass_ = (int)i;
        for (const fx::StateDef& s : p.def->renderStates) dev_->SetRenderState((D3DRENDERSTATETYPE)s.state, s.value);
        for (Pass::Bind& b : p.binds)
            if (b.smp)
                for (const fx::StateDef& s : b.smp->states)
                    dev_->SetSamplerState(b.reg, (D3DSAMPLERSTATETYPE)s.state, s.value);
        if (p.pipe) dev_->SetCustomPipeline(p.pipe);   // passes without shaders keep the current ones
        applyParams(p);
        return D3D_OK;
    }
    // Parameter changes made after BeginPass reach the device only through CommitChanges.
    HRESULT CommitChanges() override {
        if (!inBegin_ || activePass_ < 0) return D3DERR_INVALIDCALL;
        applyParams(cur_->passes[activePass_]);
        return D3D_OK;
    }
    HRESULT EndPass() override {
        if (activePass_ < 0) return D3DERR_INVALIDCALL;
        activePass_ = -1;
        return D3D_OK;
    }
    HRESULT End() override {
        if (!inBegin_) return D3DERR_INVALIDCALL;
        inBegin_ = false;
        activePass_ = -1;
        for (auto& s : savedRS_) dev_->SetRenderState((D3DRENDERSTATETYPE)s.state, s.value);
        for (auto& s : savedSamp_) dev_->SetSamplerState(s.reg, (D3DSAMPLERSTATETYPE)s.state, s.value);
        for (auto& t : savedTex_) {
            dev_->SetTexture(t.first, t.second);
            if (t.second) t.second->Release();
        }
        if (savedShaders_) {
            dev_->SetCustomPipeline(savedPipe_);
            if (savedPipe_) savedPipe_->Release();
            savedPipe_ = nullptr;
            const UINT n = (UINT)def_->numRegs;
            if (n) {
                dev_->SetVertexShaderConstantF(0, savedVSConst_.data(), n);
                dev_->SetPixelShaderConstantF(0, savedPSConst_.data(), n);
            }
        }
        savedRS_.clear();
        savedSamp_.clear();
        savedTex_.clear();
        savedShaders_ = false;
        return D3D_OK;
    }
    HRESULT GetDevice(D3D9MDevice** pp) override {
        if (!pp) return D3DERR_INVALIDCALL;
        *pp = dev_;
        dev_->AddRef();
        return D3D_OK;
    }
    HRESULT OnLostDevice() override { return D3D_OK; }
    HRESULT OnResetDevice() override { return D3D_OK; }
    HRESULT CloneEffect(D3D9MDevice* dev, ID3DXEffect** pp) override {
        if (!dev || !pp) return D3DERR_INVALIDCALL;
        Effect* e = new Effect;
        std::string err;
        if (FAILED(e->init(dev, def_, pool_, err))) {
            e->Release();
            return E_FAIL;
        }
        for (size_t i = 0; i < params_.size(); i++) {
            e->params_[i].value = params_[i].value;
            e->SetTexture((D3DXHANDLE)&e->params_[i], params_[i].tex);
        }
        e->cur_ = cur_ ? &e->techs_[cur_ - techs_.data()] : nullptr;
        *pp = e;
        return D3D_OK;
    }
};

}  // namespace

const char* D3D9MFindRegisteredEffect(const void* src, UINT len, uint64_t* hash) {
    const uint64_t h = fx::sourceHash(src, len);
    if (hash) *hash = h;
    const fx::EffectDef* e = fx::findEffect(h);
    return e ? e->name.c_str() : nullptr;
}

HRESULT D3DXCreateEffectEx(D3D9MDevice* dev, const void* src, UINT len, const D3DXMACRO*, LPD3DXINCLUDE, const char*,
                           DWORD, LPD3DXEFFECTPOOL pool, LPD3DXEFFECT* pp, LPD3DXBUFFER* errs) {
    if (errs) *errs = nullptr;
    if (!dev || !src || !pp) return D3DERR_INVALIDCALL;
    *pp = nullptr;
    const uint64_t h = fx::sourceHash(src, len);
    const fx::EffectDef* def = fx::findEffect(h);
    if (!def) {
        char msg[256];
        snprintf(msg, sizeof msg,
                 "d3d9m: no MSL port registered for this effect (source hash 0x%016llx, starts with \"%s\"); "
                 "add it to src/d3dx_fxlib.cpp",
                 (unsigned long long)h, firstLine(src, len).c_str());
        logf("%s", msg);
        if (errs) *errs = makeTextBuffer(msg);
        return D3DXERR_INVALIDDATA;
    }
    Effect* e = new Effect;
    std::string err;
    if (FAILED(e->init(dev, def, pool, err))) {
        logf("%s", err.c_str());
        if (errs) *errs = makeTextBuffer(err);
        e->Release();
        return E_FAIL;
    }
    *pp = e;
    return D3D_OK;
}

HRESULT D3DXCreateEffect(D3D9MDevice* dev, const void* src, UINT len, const D3DXMACRO* defines, LPD3DXINCLUDE inc,
                         DWORD flags, LPD3DXEFFECTPOOL pool, LPD3DXEFFECT* pp, LPD3DXBUFFER* errs) {
    return D3DXCreateEffectEx(dev, src, len, defines, inc, nullptr, flags, pool, pp, errs);
}

static bool readFile(const char* path, std::vector<uint8_t>& out) {
    FILE* f = path ? fopen(path, "rb") : nullptr;
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    const bool ok = n <= 0 || fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

HRESULT D3DXCreateEffectFromFileA(D3D9MDevice* dev, const char* path, const D3DXMACRO* defines, LPD3DXINCLUDE inc,
                                  DWORD flags, LPD3DXEFFECTPOOL pool, LPD3DXEFFECT* pp, LPD3DXBUFFER* errs) {
    std::vector<uint8_t> d;
    if (!readFile(path, d)) return D3DERR_NOTFOUND;
    return D3DXCreateEffect(dev, d.data(), (UINT)d.size(), defines, inc, flags, pool, pp, errs);
}

// =============================================================================================
// D3DXAssembleShader + shader replacement hook
// =============================================================================================
// "Bytecode" of a registered shader: version token, a comment block { 'D3MR', name\0... }, END.
static const DWORD kReplMagic = MAKEFOURCC('D', '3', 'M', 'R');

const char* D3D9MFindRegisteredShader(const void* src, UINT len, uint64_t* hash) {
    const uint64_t h = fx::sourceHash(src, len);
    if (hash) *hash = h;
    const fx::ShaderDef* s = fx::findShader(h);
    return s ? s->name.c_str() : nullptr;
}

HRESULT D3DXAssembleShader(const char* src, UINT len, const D3DXMACRO*, LPD3DXINCLUDE, DWORD, LPD3DXBUFFER* ppShader,
                           LPD3DXBUFFER* errs) {
    if (errs) *errs = nullptr;
    if (ppShader) *ppShader = nullptr;
    if (!src) return D3DERR_INVALIDCALL;
    const uint64_t h = fx::sourceHash(src, len);
    const fx::ShaderDef* s = fx::findShader(h);
    if (!s) {
        char msg[256];
        snprintf(msg, sizeof msg,
                 "d3d9m: no MSL port registered for this shader (source hash 0x%016llx, starts with \"%s\")",
                 (unsigned long long)h, firstLine(src, len).c_str());
        logf("%s", msg);
        if (errs) *errs = makeTextBuffer(msg);
        return D3DXERR_INVALIDDATA;
    }
    std::vector<DWORD> tok;
    tok.push_back(s->version);
    const size_t nameDw = (s->name.size() + 1 + 3) / 4;
    tok.push_back(0xFFFEu | (DWORD)((1 + nameDw) << 16));
    tok.push_back(kReplMagic);
    std::vector<DWORD> name(nameDw, 0);
    memcpy(name.data(), s->name.c_str(), s->name.size());
    tok.insert(tok.end(), name.begin(), name.end());
    tok.push_back(0x0000FFFFu);
    if (ppShader) *ppShader = makeBuffer(tok.data(), tok.size() * 4);
    return D3D_OK;
}

HRESULT D3DXAssembleShaderFromFileA(const char* path, const D3DXMACRO* defs, LPD3DXINCLUDE inc, DWORD flags,
                                    LPD3DXBUFFER* ppShader, LPD3DXBUFFER* errs) {
    std::vector<uint8_t> d;
    if (!readFile(path, d)) return D3DERR_NOTFOUND;
    return D3DXAssembleShader((const char*)d.data(), (UINT)d.size(), defs, inc, flags, ppShader, errs);
}

UINT D3DXGetShaderSize(const DWORD* f) {
    if (!f) return 0;
    UINT n = 1;
    while (n < (1u << 20)) {
        const DWORD t = f[n];
        if (t == 0x0000FFFF) return (n + 1) * 4;
        if ((t & 0xFFFF) == 0xFFFE) n += 1 + ((t >> 16) & 0x7FFF);
        else n++;
    }
    return 0;
}
DWORD D3DXGetShaderVersion(const DWORD* f) { return f ? f[0] : 0; }

namespace d3d9m {
// Called by CreatePixelShader/CreateVertexShader: attaches the MSL port named in a d3d9m comment
// block (D3DXAssembleShader output).  Other bytecode keeps fixed-function behaviour.
void attachShaderReplacement(D3D9MDevice* dev, D3D9MShaderBase* s, bool pixel) {
    if (!s->m_code || s->m_codeSize < 16) return;
    const DWORD* t = s->m_code;
    if ((t[1] & 0xFFFF) != 0xFFFE || t[2] != kReplMagic) return;
    const UINT dw = (t[1] >> 16) & 0x7FFF;
    std::string name((const char*)&t[3], strnlen((const char*)&t[3], (dw - 1) * 4));
    const fx::ShaderDef* def = fx::findShaderByName(name.c_str());
    if (!def || def->pixel != pixel) {
        logf("shader replacement '%s' not found", name.c_str());
        return;
    }
    D3D9MCustomPipelineDesc d;
    d.mslSource = def->msl;
    if (pixel) d.fragmentEntry = def->entry.c_str();
    else d.vertexEntry = def->entry.c_str();
    d.debugName = def->name.c_str();
    D3D9MCustomPipeline* p = nullptr;
    if (SUCCEEDED(dev->CreateCustomPipeline(&d, &p))) {
        s->SetReplacement(p);
        p->Release();
    }
}
}  // namespace d3d9m
