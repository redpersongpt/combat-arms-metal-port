// sys/mac/render/atlbase.h - the part of ATL's <atlbase.h> render_a uses: ATL::CComPtr (a
// ref-counting smart pointer for the d3d9metal COM-style objects; AddRef/Release).
#ifndef LTMAC_ATLBASE_H
#define LTMAC_ATLBASE_H
namespace ATL {
template <class T> class CComPtr {
public:
	T *p;
	CComPtr() : p(0) {}
	CComPtr(T *lp) : p(lp) { if (p) p->AddRef(); }
	CComPtr(const CComPtr &o) : p(o.p) { if (p) p->AddRef(); }
	~CComPtr() { if (p) p->Release(); }
	void Release() { T *t = p; if (t) { p = 0; t->Release(); } }
	operator T *() const { return p; }
	T *operator->() const { return p; }
	T &operator*() const { return *p; }
	T **operator&() { return &p; }
	bool operator!() const { return p == 0; }
	T *operator=(T *lp) { if (lp) lp->AddRef(); if (p) p->Release(); p = lp; return p; }
	T *operator=(const CComPtr &o) { return *this = o.p; }
	void Attach(T *lp) { if (p) p->Release(); p = lp; }
	T *Detach() { T *t = p; p = 0; return t; }
};
}
#endif
