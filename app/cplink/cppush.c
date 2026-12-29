/*
 * cppush.c - real DirectShow push source filter (H.264 ES) + graph builder.
 *
 * Implements a minimal source filter (IBaseFilter) with one output pin (IPin) that offers
 * MEDIATYPE_Video / MEDIASUBTYPE_H264 (FORMAT_VideoInfo). cppush_start() adds it to a graph and calls
 * IGraphBuilder::Render on the pin, so quartz inserts the Alchemy H.264 decoder + renderer itself
 * (no hard-coded decoder). cppush_frame() delivers access units to the connected decoder input pin
 * via its IMemInputPin / IMemAllocator.
 *
 * CONFIRMED on the unit: the graph connects (the decoder accepts the media type offered here).
 * CONFIRMED on the unit as well: it does NOT decode High profile with the 8x8 transform, which is what a
 * CarPlay dongle sends. So this path is off by default (see cpvideo.h) and kept for plainer streams only.
 */
#define COBJMACROS
#include <windows.h>
#include <objbase.h>
#include <strmif.h>
#include <control.h>
#include "cppush.h"
#include "cplog.h"

#ifndef VFW_E_NOT_CONNECTED
#define VFW_E_NOT_CONNECTED 0x80040209L
#endif

/* ---- GUIDs (standard DirectShow) ---- */
static const GUID MEDIATYPE_Video_    = {0x73646976,0x0000,0x0010,{0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID MEDIASUBTYPE_H264_  = {0x34363248,0x0000,0x0010,{0x80,0x00,0x00,0xaa,0x00,0x38,0x9b,0x71}};
static const GUID FORMAT_VideoInfo_   = {0x05589f80,0xc356,0x11ce,{0xbf,0x01,0x00,0xaa,0x00,0x55,0x59,0x5a}};
static const GUID CLSID_FilterGraph_  = {0xe436ebb3,0x524f,0x11ce,{0x9f,0x53,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID CLSID_MemAlloc_     = {0x1e651cc0,0xb199,0x11d0,{0x82,0x92,0x00,0xa0,0xc9,0x44,0x1e,0x20}};
static const GUID IID_IUnknown_       = {0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID IID_IPersist_       = {0x0000010c,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID IID_IMediaFilter_   = {0x56a86899,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IBaseFilter_    = {0x56a86895,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IPin_           = {0x56a86891,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IEnumPins_      = {0x56a86892,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IEnumMediaTypes_= {0x89c31040,0x846b,0x11ce,{0x97,0xd3,0x00,0xaa,0x00,0x55,0x59,0x5a}};
static const GUID IID_IMemInputPin_   = {0x56a8689d,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IMemAllocator_  = {0x56a8689c,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IGraphBuilder_  = {0x56a868a9,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IMediaControl_  = {0x56a868b1,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};
static const GUID IID_IVideoWindow_   = {0x56a868b4,0x0ad4,0x11ce,{0xb0,0x3a,0x00,0x20,0xaf,0x0b,0xa7,0x70}};

typedef struct { DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount;
                 DWORD biCompression, biSizeImage; LONG xpm, ypm; DWORD clrU, clrI; } BIH;
typedef struct { RECT src, dst; DWORD rate, bitErr; LONGLONG avgTime; BIH bmi; } VIDINFO;

/* ---- our filter + pin singletons ---- */
typedef struct { const IPinVtbl *v; LONG ref; IPin *peer; IMemInputPin *mem; IMemAllocator *alloc;
                 AM_MEDIA_TYPE mt; int connected; } Pin;
typedef struct { const IBaseFilterVtbl *v; LONG ref; IFilterGraph *graph; FILTER_STATE state; } Filt;

static Filt g_f;
static Pin  g_p;
static IGraphBuilder *g_graph;
static IMediaControl *g_mc;
static IVideoWindow  *g_vw;
static int g_w = 800, g_h = 480;

static void fillMediaType(AM_MEDIA_TYPE *mt)
{
    VIDINFO *vi;
    memset(mt, 0, sizeof(*mt));
    mt->majortype = MEDIATYPE_Video_;
    mt->subtype = MEDIASUBTYPE_H264_;
    mt->bFixedSizeSamples = FALSE;
    mt->bTemporalCompression = TRUE;
    mt->lSampleSize = 0;
    mt->formattype = FORMAT_VideoInfo_;
    mt->cbFormat = sizeof(VIDINFO);
    vi = (VIDINFO *)CoTaskMemAlloc(sizeof(VIDINFO));
    memset(vi, 0, sizeof(*vi));
    vi->bmi.biSize = sizeof(BIH);
    vi->bmi.biWidth = g_w; vi->bmi.biHeight = g_h;
    vi->bmi.biPlanes = 1; vi->bmi.biBitCount = 24;
    vi->bmi.biCompression = 0x34363248;                 /* 'H264' */
    vi->bmi.biSizeImage = (DWORD)(g_w * g_h * 3 / 2);
    mt->pbFormat = (BYTE *)vi;
}
static void freeMT(AM_MEDIA_TYPE *mt)
{
    if (mt->pbFormat) { CoTaskMemFree(mt->pbFormat); mt->pbFormat = NULL; mt->cbFormat = 0; }
    if (mt->pUnk) { IUnknown_Release(mt->pUnk); mt->pUnk = NULL; }
}

/* ===== IEnumMediaTypes ===== */
typedef struct { const IEnumMediaTypesVtbl *v; LONG ref; int pos; } EnumMT;
static HRESULT STDMETHODCALLTYPE emt_QI(IEnumMediaTypes *t, REFIID r, void **o)
{ if (IsEqualGUID(r, &IID_IUnknown_) || IsEqualGUID(r, &IID_IEnumMediaTypes_)) { *o = t; t->lpVtbl->AddRef(t); return S_OK; } *o = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE emt_AddRef(IEnumMediaTypes *t) { return InterlockedIncrement(&((EnumMT *)t)->ref); }
static ULONG STDMETHODCALLTYPE emt_Release(IEnumMediaTypes *t) { LONG n = InterlockedDecrement(&((EnumMT *)t)->ref); if (!n) LocalFree(t); return n; }
static HRESULT STDMETHODCALLTYPE emt_Next(IEnumMediaTypes *t, ULONG c, AM_MEDIA_TYPE **a, ULONG *f)
{
    EnumMT *e = (EnumMT *)t; ULONG got = 0;
    if (f) *f = 0;
    while (got < c && e->pos < 1) {
        AM_MEDIA_TYPE *mt = (AM_MEDIA_TYPE *)CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE));
        fillMediaType(mt); a[got++] = mt; e->pos++;
    }
    if (f) *f = got;
    return got == c ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE emt_Skip(IEnumMediaTypes *t, ULONG c) { ((EnumMT *)t)->pos += c; return S_OK; }
static HRESULT STDMETHODCALLTYPE emt_Reset(IEnumMediaTypes *t) { ((EnumMT *)t)->pos = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE emt_Clone(IEnumMediaTypes *t, IEnumMediaTypes **o) { (void)t; *o = NULL; return E_NOTIMPL; }
static const IEnumMediaTypesVtbl g_emtV = { emt_QI, emt_AddRef, emt_Release, emt_Next, emt_Skip, emt_Reset, emt_Clone };
static IEnumMediaTypes *newEnumMT(void)
{ EnumMT *e = (EnumMT *)LocalAlloc(LPTR, sizeof(EnumMT)); e->v = &g_emtV; e->ref = 1; e->pos = 0; return (IEnumMediaTypes *)e; }

/* ===== IEnumPins ===== */
typedef struct { const IEnumPinsVtbl *v; LONG ref; int pos; } EnumP;
static HRESULT STDMETHODCALLTYPE ep_QI(IEnumPins *t, REFIID r, void **o)
{ if (IsEqualGUID(r, &IID_IUnknown_) || IsEqualGUID(r, &IID_IEnumPins_)) { *o = t; t->lpVtbl->AddRef(t); return S_OK; } *o = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE ep_AddRef(IEnumPins *t) { return InterlockedIncrement(&((EnumP *)t)->ref); }
static ULONG STDMETHODCALLTYPE ep_Release(IEnumPins *t) { LONG n = InterlockedDecrement(&((EnumP *)t)->ref); if (!n) LocalFree(t); return n; }
static HRESULT STDMETHODCALLTYPE ep_Next(IEnumPins *t, ULONG c, IPin **a, ULONG *f)
{
    EnumP *e = (EnumP *)t; ULONG got = 0;
    if (f) *f = 0;
    while (got < c && e->pos < 1) { IPin *p = (IPin *)&g_p; IPin_AddRef(p); a[got++] = p; e->pos++; }
    if (f) *f = got;
    return got == c ? S_OK : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE ep_Skip(IEnumPins *t, ULONG c) { ((EnumP *)t)->pos += c; return S_OK; }
static HRESULT STDMETHODCALLTYPE ep_Reset(IEnumPins *t) { ((EnumP *)t)->pos = 0; return S_OK; }
static HRESULT STDMETHODCALLTYPE ep_Clone(IEnumPins *t, IEnumPins **o) { (void)t; *o = NULL; return E_NOTIMPL; }
static const IEnumPinsVtbl g_epV = { ep_QI, ep_AddRef, ep_Release, ep_Next, ep_Skip, ep_Reset, ep_Clone };
static IEnumPins *newEnumPins(void)
{ EnumP *e = (EnumP *)LocalAlloc(LPTR, sizeof(EnumP)); e->v = &g_epV; e->ref = 1; e->pos = 0; return (IEnumPins *)e; }

/* ===== output Pin ===== */
static HRESULT STDMETHODCALLTYPE pin_QI(IPin *t, REFIID r, void **o)
{ if (IsEqualGUID(r, &IID_IUnknown_) || IsEqualGUID(r, &IID_IPin_)) { *o = t; IPin_AddRef(t); return S_OK; } *o = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE pin_AddRef(IPin *t) { return InterlockedIncrement(&((Pin *)t)->ref); }
static ULONG STDMETHODCALLTYPE pin_Release(IPin *t) { LONG n = InterlockedDecrement(&((Pin *)t)->ref); return n < 0 ? 0 : n; }

static HRESULT STDMETHODCALLTYPE pin_Connect(IPin *t, IPin *recv, const AM_MEDIA_TYPE *pmt)
{
    Pin *p = (Pin *)t; HRESULT hr; IMemInputPin *mem = NULL; IMemAllocator *al = NULL;
    ALLOCATOR_PROPERTIES req, act;
    AM_MEDIA_TYPE mt;
    (void)pmt;
    fillMediaType(&mt);
    hr = IPin_ReceiveConnection(recv, t, &mt);
    cplog("cppush: ReceiveConnection hr=0x%08X (0=the decoder accepted our H264 media type)", (unsigned)hr);
    if (FAILED(hr)) { freeMT(&mt); return hr; }
    p->mt = mt;                                   /* take ownership of pbFormat */
    hr = IPin_QueryInterface(recv, &IID_IMemInputPin_, (void **)&mem);
    if (FAILED(hr) || !mem) { return hr ? hr : E_NOINTERFACE; }
    if (FAILED(IMemInputPin_GetAllocator(mem, &al)) || !al)
        CoCreateInstance(&CLSID_MemAlloc_, NULL, CLSCTX_INPROC_SERVER, &IID_IMemAllocator_, (void **)&al);
    if (al) {
        memset(&req, 0, sizeof(req)); req.cBuffers = 8; req.cbBuffer = 256 * 1024; req.cbAlign = 1;
        IMemAllocator_SetProperties(al, &req, &act);
        IMemInputPin_NotifyAllocator(mem, al, FALSE);
        IMemAllocator_Commit(al);
    }
    p->peer = recv; IPin_AddRef(recv);
    p->mem = mem; p->alloc = al; p->connected = 1;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pin_ReceiveConnection(IPin *t, IPin *c, const AM_MEDIA_TYPE *m) { (void)t; (void)c; (void)m; return E_UNEXPECTED; }
static HRESULT STDMETHODCALLTYPE pin_Disconnect(IPin *t)
{
    Pin *p = (Pin *)t;
    if (p->alloc) { IMemAllocator_Decommit(p->alloc); IMemAllocator_Release(p->alloc); p->alloc = NULL; }
    if (p->mem) { IMemInputPin_Release(p->mem); p->mem = NULL; }
    if (p->peer) { IPin_Release(p->peer); p->peer = NULL; }
    freeMT(&p->mt); p->connected = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE pin_ConnectedTo(IPin *t, IPin **o) { Pin *p = (Pin *)t; if (p->peer) { *o = p->peer; IPin_AddRef(p->peer); return S_OK; } *o = NULL; return VFW_E_NOT_CONNECTED; }
static HRESULT STDMETHODCALLTYPE pin_ConnectionMediaType(IPin *t, AM_MEDIA_TYPE *o) { Pin *p = (Pin *)t; if (!p->connected) return VFW_E_NOT_CONNECTED; *o = p->mt; if (p->mt.cbFormat) { o->pbFormat = (BYTE *)CoTaskMemAlloc(p->mt.cbFormat); memcpy(o->pbFormat, p->mt.pbFormat, p->mt.cbFormat); } return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_QueryPinInfo(IPin *t, PIN_INFO *i) { i->pFilter = (IBaseFilter *)&g_f; IBaseFilter_AddRef(i->pFilter); i->dir = PINDIR_OUTPUT; lstrcpyW(i->achName, L"out"); (void)t; return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_QueryDirection(IPin *t, PIN_DIRECTION *d) { (void)t; *d = PINDIR_OUTPUT; return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_QueryId(IPin *t, LPWSTR *id) { (void)t; *id = (LPWSTR)CoTaskMemAlloc(8); lstrcpyW(*id, L"out"); return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_QueryAccept(IPin *t, const AM_MEDIA_TYPE *m) { (void)t; if (m && IsEqualGUID(&m->majortype, &MEDIATYPE_Video_) && IsEqualGUID(&m->subtype, &MEDIASUBTYPE_H264_)) return S_OK; return S_FALSE; }
static HRESULT STDMETHODCALLTYPE pin_EnumMediaTypes(IPin *t, IEnumMediaTypes **o) { (void)t; *o = newEnumMT(); return *o ? S_OK : E_OUTOFMEMORY; }
static HRESULT STDMETHODCALLTYPE pin_QueryInternalConnections(IPin *t, IPin **a, ULONG *n) { (void)t; (void)a; if (n) *n = 0; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE pin_EndOfStream(IPin *t) { (void)t; return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_BeginFlush(IPin *t) { (void)t; return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_EndFlush(IPin *t) { (void)t; return S_OK; }
static HRESULT STDMETHODCALLTYPE pin_NewSegment(IPin *t, REFERENCE_TIME a, REFERENCE_TIME b, double r) { (void)t; (void)a; (void)b; (void)r; return S_OK; }
static const IPinVtbl g_pinV = {
    pin_QI, pin_AddRef, pin_Release, pin_Connect, pin_ReceiveConnection, pin_Disconnect, pin_ConnectedTo,
    pin_ConnectionMediaType, pin_QueryPinInfo, pin_QueryDirection, pin_QueryId, pin_QueryAccept,
    pin_EnumMediaTypes, pin_QueryInternalConnections, pin_EndOfStream, pin_BeginFlush, pin_EndFlush, pin_NewSegment
};

/* ===== Filter ===== */
static HRESULT STDMETHODCALLTYPE f_QI(IBaseFilter *t, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown_) || IsEqualGUID(r, &IID_IPersist_) ||
        IsEqualGUID(r, &IID_IMediaFilter_) || IsEqualGUID(r, &IID_IBaseFilter_)) { *o = t; IBaseFilter_AddRef(t); return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE f_AddRef(IBaseFilter *t) { return InterlockedIncrement(&((Filt *)t)->ref); }
static ULONG STDMETHODCALLTYPE f_Release(IBaseFilter *t) { LONG n = InterlockedDecrement(&((Filt *)t)->ref); return n < 0 ? 0 : n; }
static HRESULT STDMETHODCALLTYPE f_GetClassID(IBaseFilter *t, CLSID *c) { (void)t; memset(c, 0, sizeof(*c)); return S_OK; }
static HRESULT STDMETHODCALLTYPE f_Stop(IBaseFilter *t) { ((Filt *)t)->state = State_Stopped; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_Pause(IBaseFilter *t) { ((Filt *)t)->state = State_Paused; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_Run(IBaseFilter *t, REFERENCE_TIME s) { (void)s; ((Filt *)t)->state = State_Running; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_GetState(IBaseFilter *t, DWORD ms, FILTER_STATE *s) { (void)ms; *s = ((Filt *)t)->state; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_SetSyncSource(IBaseFilter *t, IReferenceClock *c) { (void)t; (void)c; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_GetSyncSource(IBaseFilter *t, IReferenceClock **c) { (void)t; *c = NULL; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_EnumPins(IBaseFilter *t, IEnumPins **o) { (void)t; *o = newEnumPins(); return *o ? S_OK : E_OUTOFMEMORY; }
static HRESULT STDMETHODCALLTYPE f_FindPin(IBaseFilter *t, LPCWSTR id, IPin **o) { (void)t; (void)id; *o = (IPin *)&g_p; IPin_AddRef(*o); return S_OK; }
static HRESULT STDMETHODCALLTYPE f_QueryFilterInfo(IBaseFilter *t, FILTER_INFO *i) { lstrcpyW(i->achName, L"cppush"); i->pGraph = ((Filt *)t)->graph; if (i->pGraph) IFilterGraph_AddRef(i->pGraph); return S_OK; }
static HRESULT STDMETHODCALLTYPE f_JoinFilterGraph(IBaseFilter *t, IFilterGraph *g, LPCWSTR n) { (void)n; ((Filt *)t)->graph = g; return S_OK; }
static HRESULT STDMETHODCALLTYPE f_QueryVendorInfo(IBaseFilter *t, LPWSTR *v) { (void)t; (void)v; return E_NOTIMPL; }
static const IBaseFilterVtbl g_fV = {
    f_QI, f_AddRef, f_Release, f_GetClassID, f_Stop, f_Pause, f_Run, f_GetState, f_SetSyncSource, f_GetSyncSource,
    f_EnumPins, f_FindPin, f_QueryFilterInfo, f_JoinFilterGraph, f_QueryVendorInfo
};

static void logFilters(void)
{
    IEnumFilters *e = NULL; IBaseFilter *bf = NULL; ULONG got = 0;
    if (FAILED(IFilterGraph_EnumFilters((IFilterGraph *)g_graph, &e)) || !e) { cplog("cppush: EnumFilters failed"); return; }
    cplog("cppush: graph filters after Render:");
    while (IEnumFilters_Next(e, 1, &bf, &got) == S_OK && bf) {
        FILTER_INFO fi; int i; char nm[64];
        if (SUCCEEDED(IBaseFilter_QueryFilterInfo(bf, &fi))) {
            for (i = 0; i < 60 && fi.achName[i]; i++) nm[i] = (char)fi.achName[i];
            nm[i] = 0;
            cplog("cppush:   %s", nm);
            if (fi.pGraph) IFilterGraph_Release(fi.pGraph);
        }
        IBaseFilter_Release(bf); bf = NULL;
    }
    IEnumFilters_Release(e);
}

static long g_frames; static HRESULT g_lastHr;

int cppush_start(HWND parent, int width, int height)
{
    HRESULT hr;
    if (g_graph) return 0;
    g_w = width > 0 ? width : 800; g_h = height > 0 ? height : 480;
    g_frames = 0; g_lastHr = S_OK;
    memset(&g_f, 0, sizeof(g_f)); g_f.v = &g_fV; g_f.ref = 1; g_f.state = State_Stopped;
    memset(&g_p, 0, sizeof(g_p)); g_p.v = &g_pinV; g_p.ref = 1;

    hr = CoCreateInstance(&CLSID_FilterGraph_, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder_, (void **)&g_graph);
    cplog("cppush: CoCreate(FilterGraph) hr=0x%08X", (unsigned)hr);
    if (FAILED(hr) || !g_graph) { g_graph = NULL; return -1; }
    IGraphBuilder_AddFilter(g_graph, (IBaseFilter *)&g_f, L"cppush");
    hr = IGraphBuilder_Render(g_graph, (IPin *)&g_p);            /* quartz inserts decoder + renderer */
    cplog("cppush: Render(pin) hr=0x%08X (0=decoder+renderer connected)", (unsigned)hr);
    logFilters();
    if (FAILED(hr)) { cplog("cppush: no decoder accepted H264 this way"); cppush_stop(); return -2; }
    if (SUCCEEDED(IGraphBuilder_QueryInterface(g_graph, &IID_IVideoWindow_, (void **)&g_vw)) && g_vw) {
        IVideoWindow_put_Owner(g_vw, (OAHWND)parent);
        IVideoWindow_put_MessageDrain(g_vw, (OAHWND)parent);         /* touches on the picture reach our window */
        IVideoWindow_put_WindowStyle(g_vw, WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
        IVideoWindow_SetWindowPosition(g_vw, 0, 0, g_w, g_h);
        IVideoWindow_put_Visible(g_vw, -1);
    }
    hr = IGraphBuilder_QueryInterface(g_graph, &IID_IMediaControl_, (void **)&g_mc);
    if (SUCCEEDED(hr) && g_mc) hr = IMediaControl_Run(g_mc);
    cplog("cppush: Run hr=0x%08X", (unsigned)hr);
    if (FAILED(hr)) { cppush_stop(); return -3; }
    return 0;
}

int cppush_frame(const unsigned char *h264, int len, int isKey)
{
    IMediaSample *s = NULL; BYTE *dst = NULL; HRESULT hr;
    if (!g_p.connected || !g_p.mem || !g_p.alloc || len <= 0) return -1;
    hr = IMemAllocator_GetBuffer(g_p.alloc, &s, NULL, NULL, 0);
    if (FAILED(hr) || !s) { g_lastHr = hr; return -1; }
    g_frames++;
    if (len > IMediaSample_GetSize(s)) {        /* half a picture would only do damage */
        cplog("cppush: picture of %d bytes does not fit in %ld", len, IMediaSample_GetSize(s));
        IMediaSample_Release(s);
        return -2;
    }
    hr = IMediaSample_GetPointer(s, &dst);
    if (SUCCEEDED(hr) && dst) {
        memcpy(dst, h264, len);
        IMediaSample_SetActualDataLength(s, len);
        IMediaSample_SetSyncPoint(s, isKey ? TRUE : FALSE);
        IMediaSample_SetTime(s, NULL, NULL);    /* no time stamp = show at once; samples are reused */
        hr = IMemInputPin_Receive(g_p.mem, s);
    }
    IMediaSample_Release(s);
    if (hr != S_OK) {                           /* S_FALSE = the decoder wants no more */
        if (hr != g_lastHr) cplog("cppush: decoder answered 0x%08X to picture %ld", (unsigned)hr, g_frames);
        g_lastHr = hr;
        return -3;
    }
    return 0;
}

void cppush_show(int on) { if (g_vw) IVideoWindow_put_Visible(g_vw, on ? -1 : 0); }

void cppush_stop(void)
{
    if (g_mc) { IMediaControl_Stop(g_mc); IMediaControl_Release(g_mc); g_mc = NULL; }
    if (g_vw) { IVideoWindow_put_Visible(g_vw, 0); IVideoWindow_put_MessageDrain(g_vw, (OAHWND)NULL); IVideoWindow_put_Owner(g_vw, (OAHWND)NULL); IVideoWindow_Release(g_vw); g_vw = NULL; }
    if (g_graph) { IGraphBuilder_Release(g_graph); g_graph = NULL; }     /* takes the filters out and disconnects them */
    if (g_p.connected) pin_Disconnect((IPin *)&g_p);
}
