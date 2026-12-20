#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <dsound.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <vector>
#include <algorithm>
#include <cstdio>
using Microsoft::WRL::ComPtr;
static_assert(sizeof(void *) == 4);
static CRITICAL_SECTION mutex;
struct Guard
{
    Guard()
    {
        EnterCriticalSection(&mutex);
    }
    ~Guard()
    {
        LeaveCriticalSection(&mutex);
    }
};
static void logEvent(const char *msg, HRESULT code = 0)
{
#ifdef AUDIO_TEST
    printf("%s %lx\n", msg, code);
    return;
#endif
    wchar_t path[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, path);
    if (!n || n > MAX_PATH - 30)
        return;
    wcscat_s(path, L"TrinityAudioSwitch.log");
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE)
    {
        char line[160];
        DWORD count;
        int len = sprintf_s(line, "%lu PID %lu %s [%08lx]\r\n", GetTickCount(), GetCurrentProcessId(), msg, code);
        WriteFile(h, line, len, &count, nullptr);
        CloseHandle(h);
    }
}
struct Buffer;
#define METHOD HRESULT STDMETHODCALLTYPE
#define PASS(f, args, call)                                                                                            \
    METHOD f args override                                                                                             \
    {                                                                                                                  \
        Guard g;                                                                                                       \
        return p->f call;                                                                                              \
    }
#define REFS                                                                                                           \
    LONG refs = 1;                                                                                                     \
    ULONG STDMETHODCALLTYPE AddRef() override                                                                          \
    {                                                                                                                  \
        return InterlockedIncrement(&refs);                                                                            \
    }                                                                                                                  \
    ULONG STDMETHODCALLTYPE Release() override                                                                         \
    {                                                                                                                  \
        Guard g;                                                                                                       \
        LONG r = InterlockedDecrement(&refs);                                                                          \
        if (!r)                                                                                                        \
            delete this;                                                                                               \
        return r;                                                                                                      \
    }
struct Device final : IDirectSound8
{
    ComPtr<IDirectSound8> p;
    std::vector<Buffer *> buffers;
    HWND wnd = nullptr;
    bool watching = false;
    DWORD level = 0, next = 0;
    GUID current{};
    REFS METHOD QueryInterface(REFIID id, void **out) override
    {
        if (!out)
            return E_POINTER;
        if (id == IID_IUnknown || id == IID_IDirectSound || id == IID_IDirectSound8)
        {
            *out = this;
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    METHOD SetCooperativeLevel(HWND w, DWORD l) override
    {
        Guard g;
        auto hr = p->SetCooperativeLevel(w, l);
        if (SUCCEEDED(hr))
        {
            wnd = w;
            level = l;
        }
        return hr;
    }
    METHOD CreateSoundBuffer(LPCDSBUFFERDESC, IDirectSoundBuffer **, IUnknown *) override;
    METHOD DuplicateSoundBuffer(IDirectSoundBuffer *, IDirectSoundBuffer **) override;
    PASS(GetCaps, (DSCAPS * a), (a))
    PASS(Compact, (), ())
    PASS(GetSpeakerConfig, (DWORD * a), (a))
    PASS(SetSpeakerConfig, (DWORD a), (a))
    PASS(Initialize, (LPCGUID a), (a))
    PASS(VerifyCertification, (DWORD * a), (a))
    HRESULT moveTo(const GUID &);
    void poll()
    {
        if (watching)
            return;
        DWORD now = GetTickCount();
        if (!level || (next && LONG(now - next) < 0))
            return;
        next = now + 650;
        GUID id{};
        if (SUCCEEDED(GetDeviceID(&DSDEVID_DefaultPlayback, &id)) && id != current)
        {
            HRESULT hr = moveTo(id);
            if (hr == S_FALSE)
                next = now + 50;
            else if (FAILED(hr))
            {
                logEvent("retry", hr);
                next = now + 4000;
            }
        }
    }
};
struct State
{
    ComPtr<IDirectSoundBuffer> p;
    ComPtr<IDirectSoundBuffer8> ext;
    ComPtr<IDirectSound3DBuffer> spatial;
    ComPtr<IDirectSound3DListener> listener;
    ComPtr<IDirectSoundNotify> notify;
};
struct Buffer final : IDirectSoundBuffer8, IDirectSound3DBuffer, IDirectSound3DListener, IDirectSoundNotify, State
{
    Device *dev;
    DSBUFFERDESC desc{};
    unsigned locks = 0;
    std::vector<DSBPOSITIONNOTIFY> events;
    Buffer(Device *d, IDirectSoundBuffer *b, LPCDSBUFFERDESC a) : dev(d)
    {
        p.Attach(b);
        memcpy(&desc, a, (std::min)(size_t(a->dwSize), sizeof(desc)));
        desc.lpwfxFormat = nullptr;
        dev->AddRef();
        dev->buffers.push_back(this);
    }
    ~Buffer()
    {
        auto &v = dev->buffers;
        v.erase(std::find(v.begin(), v.end(), this));
        dev->Release();
    }
    REFS METHOD QueryInterface(REFIID id, void **out) override
    {
        Guard g;
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id == IID_IUnknown || id == IID_IDirectSoundBuffer)
            *out = static_cast<IDirectSoundBuffer8 *>(this);
        if (id == IID_IDirectSoundBuffer8 &&
            (ext || SUCCEEDED(p->QueryInterface(IID_IDirectSoundBuffer8, (void **)ext.ReleaseAndGetAddressOf()))))
            *out = static_cast<IDirectSoundBuffer8 *>(this);
        if (id == IID_IDirectSound3DBuffer &&
            (spatial ||
             SUCCEEDED(p->QueryInterface(IID_IDirectSound3DBuffer, (void **)spatial.ReleaseAndGetAddressOf()))))
            *out = static_cast<IDirectSound3DBuffer *>(this);
        if (id == IID_IDirectSound3DListener &&
            (listener ||
             SUCCEEDED(p->QueryInterface(IID_IDirectSound3DListener, (void **)listener.ReleaseAndGetAddressOf()))))
            *out = static_cast<IDirectSound3DListener *>(this);
        if (id == IID_IDirectSoundNotify &&
            (notify || SUCCEEDED(p->QueryInterface(IID_IDirectSoundNotify, (void **)notify.ReleaseAndGetAddressOf()))))
            *out = static_cast<IDirectSoundNotify *>(this);
        if (!*out)
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    METHOD SetNotificationPositions(DWORD n, LPCDSBPOSITIONNOTIFY a) override
    {
        Guard g;
        auto hr = notify->SetNotificationPositions(n, a);
        if (SUCCEEDED(hr) && n)
            events.assign(a, a + n);
        return hr;
    }
    METHOD Lock(DWORD a, DWORD b, void **c, DWORD *d, void **e, DWORD *f, DWORD h) override
    {
        Guard g;
        auto hr = p->Lock(a, b, c, d, e, f, h);
        if (SUCCEEDED(hr))
            ++locks;
        return hr;
    }
    METHOD Unlock(void *a, DWORD b, void *c, DWORD d) override
    {
        Guard g;
        auto hr = p->Unlock(a, b, c, d);
        if (SUCCEEDED(hr) && locks)
            --locks;
        return hr;
    }
    METHOD GetCurrentPosition(DWORD *a, DWORD *b) override
    {
        Guard g;
        dev->poll();
        return p->GetCurrentPosition(a, b);
    }
    METHOD GetStatus(DWORD *a) override
    {
        Guard g;
        dev->poll();
        return p->GetStatus(a);
    }
    METHOD Play(DWORD a, DWORD b, DWORD c) override
    {
        Guard g;
        dev->poll();
        return p->Play(a, b, c);
    }
    PASS(GetCaps, (DSBCAPS * a), (a))
    PASS(GetFormat, (WAVEFORMATEX * a, DWORD b, DWORD *c), (a, b, c))
    PASS(GetVolume, (LONG * a), (a))
    PASS(GetPan, (LONG * a), (a))
    PASS(GetFrequency, (DWORD * a), (a))
    PASS(Initialize, (IDirectSound * a, LPCDSBUFFERDESC b), (a, b))
    PASS(SetCurrentPosition, (DWORD a), (a))
    PASS(SetFormat, (LPCWAVEFORMATEX a), (a))
    PASS(SetVolume, (LONG a), (a))
    PASS(SetPan, (LONG a), (a))
    PASS(SetFrequency, (DWORD a), (a))
    PASS(Stop, (), ())
    PASS(Restore, (), ())
#define VIA(obj, f, args, call)                                                                                        \
    METHOD f args override                                                                                             \
    {                                                                                                                  \
        Guard g;                                                                                                       \
        return obj ? obj->f call : E_NOINTERFACE;                                                                      \
    }
    VIA(ext, SetFX, (DWORD a, LPDSEFFECTDESC b, DWORD *c), (a, b, c))
    VIA(ext, AcquireResources, (DWORD a, DWORD b, DWORD *c), (a, b, c))
    VIA(ext, GetObjectInPath, (REFGUID a, DWORD b, REFGUID c, void **d), (a, b, c, d))
    VIA(listener, GetAllParameters, (DS3DLISTENER * a), (a))
    VIA(listener, SetAllParameters, (LPCDS3DLISTENER a, DWORD b), (a, b))
    VIA(listener, GetOrientation, (D3DVECTOR * a, D3DVECTOR *b), (a, b))
    VIA(listener, SetOrientation, (float a, float b, float c, float d, float e, float f, DWORD h),
        (a, b, c, d, e, f, h))
    VIA(listener, CommitDeferredSettings, (), ())
    VIA(spatial, GetAllParameters, (DS3DBUFFER * a), (a))
    VIA(spatial, SetAllParameters, (LPCDS3DBUFFER a, DWORD b), (a, b))
    VIA(spatial, GetConeAngles, (DWORD * a, DWORD *b), (a, b))
    VIA(spatial, SetConeAngles, (DWORD a, DWORD b, DWORD c), (a, b, c))
    VIA(spatial, GetConeOrientation, (D3DVECTOR * a), (a))
    VIA(spatial, SetConeOrientation, (float a, float b, float c, DWORD d), (a, b, c, d))
#define PROP(o, t, n) VIA(o, Get##n, (t * a), (a)) VIA(o, Set##n, (t a, DWORD b), (a, b))
    PROP(listener, float, DistanceFactor)
    PROP(listener, float, DopplerFactor)
    PROP(listener, float, RolloffFactor)
    PROP(spatial, float, MinDistance)
    PROP(spatial, float, MaxDistance)
    PROP(spatial, LONG, ConeOutsideVolume)
    PROP(spatial, DWORD, Mode)
#define VECTOR(n)                                                                                                      \
    METHOD Get##n(D3DVECTOR *a) override                                                                               \
    {                                                                                                                  \
        Guard g;                                                                                                       \
        return listener ? listener->Get##n(a) : spatial->Get##n(a);                                                    \
    }                                                                                                                  \
    METHOD Set##n(float a, float b, float c, DWORD d) override                                                         \
    {                                                                                                                  \
        Guard g;                                                                                                       \
        return listener ? listener->Set##n(a, b, c, d) : spatial->Set##n(a, b, c, d);                                  \
    }
    VECTOR(Position)
    VECTOR(Velocity)
    HRESULT copyTo(IDirectSound8 *, State &);
};
#define TRY(x)                                                                                                         \
    do                                                                                                                 \
    {                                                                                                                  \
        HRESULT result = (x);                                                                                          \
        if (FAILED(result))                                                                                            \
            return result;                                                                                             \
    } while (0)
HRESULT Buffer::copyTo(IDirectSound8 *dest, State &s)
{
    DSBUFFERDESC a = desc;
    WAVEFORMATEXTENSIBLE fmt{};
    bool primary = a.dwFlags & DSBCAPS_PRIMARYBUFFER;
    TRY(p->GetFormat(&fmt.Format, sizeof(fmt), nullptr));
    if (!primary)
        a.lpwfxFormat = &fmt.Format;
    TRY(dest->CreateSoundBuffer(&a, &s.p, nullptr));
    if (primary)
        s.p->SetFormat(&fmt.Format);
    else
    {
        void *src = nullptr, *dst = nullptr;
        DWORD n = 0, m = 0;
        TRY(p->Lock(0, 0, &src, &n, nullptr, nullptr, DSBLOCK_ENTIREBUFFER));
        HRESULT hr = s.p->Lock(0, 0, &dst, &m, nullptr, nullptr, DSBLOCK_ENTIREBUFFER);
        if (SUCCEEDED(hr))
        {
            if (n == m)
                memcpy(dst, src, n);
            hr = s.p->Unlock(dst, m, nullptr, 0);
            if (n != m)
                hr = E_FAIL;
        }
        p->Unlock(src, n, nullptr, 0);
        TRY(hr);
    }
    LONG v;
    DWORD freq;
    if (SUCCEEDED(p->GetVolume(&v)))
        s.p->SetVolume(v);
    if (SUCCEEDED(p->GetPan(&v)))
        s.p->SetPan(v);
    if (SUCCEEDED(p->GetFrequency(&freq)))
        s.p->SetFrequency(freq);
    if (ext)
    {
        TRY(s.p->QueryInterface(IID_IDirectSoundBuffer8, (void **)s.ext.ReleaseAndGetAddressOf()));
    }
    if (listener)
    {
        DS3DLISTENER x{};
        x.dwSize = sizeof(x);
        TRY(s.p->QueryInterface(IID_IDirectSound3DListener, (void **)s.listener.ReleaseAndGetAddressOf()));
        TRY(listener->GetAllParameters(&x));
        TRY(s.listener->SetAllParameters(&x, DS3D_IMMEDIATE));
    }
    if (spatial)
    {
        DS3DBUFFER x{};
        x.dwSize = sizeof(x);
        TRY(s.p->QueryInterface(IID_IDirectSound3DBuffer, (void **)s.spatial.ReleaseAndGetAddressOf()));
        TRY(spatial->GetAllParameters(&x));
        TRY(s.spatial->SetAllParameters(&x, DS3D_IMMEDIATE));
    }
    if (notify)
    {
        TRY(s.p->QueryInterface(IID_IDirectSoundNotify, (void **)s.notify.ReleaseAndGetAddressOf()));
        if (!events.empty())
        {
            TRY(s.notify->SetNotificationPositions(DWORD(events.size()), events.data()));
        }
    }
    return S_OK;
}
HRESULT Device::moveTo(const GUID &id)
{
    for (auto b : buffers)
        if (b->locks)
            return S_FALSE;
    ComPtr<IDirectSound8> dest;
    TRY(DirectSoundCreate8(&id, &dest, nullptr));
    TRY(dest->SetCooperativeLevel(wnd, level));
    std::vector<State> staged(buffers.size());
    for (size_t i = 0; i < buffers.size(); ++i)
    {
        TRY(buffers[i]->copyTo(dest.Get(), staged[i]));
    }
    for (size_t i = 0; i < buffers.size(); ++i)
    {
        auto b = buffers[i];
        DWORD status = 0, pos = 0;
        TRY(b->p->GetStatus(&status));
        if (!(b->desc.dwFlags & DSBCAPS_PRIMARYBUFFER) && SUCCEEDED(b->p->GetCurrentPosition(&pos, nullptr)))
            staged[i].p->SetCurrentPosition(pos);
        if (status & DSBSTATUS_PLAYING)
        {
            TRY(staged[i].p->Play(0, 0, (status & DSBSTATUS_LOOPING) ? DSBPLAY_LOOPING : 0));
        }
    }
    for (size_t i = 0; i < buffers.size(); ++i)
    {
        buffers[i]->p->Stop();
        static_cast<State &>(*buffers[i]) = std::move(staged[i]);
    }
    p = std::move(dest);
    current = id;
    logEvent("v2 switched to", id.Data1);
    return S_OK;
}
METHOD Device::CreateSoundBuffer(LPCDSBUFFERDESC a, IDirectSoundBuffer **out, IUnknown *u)
{
    Guard g;
    if (!out)
        return E_POINTER;
    *out = nullptr;
    poll();
    IDirectSoundBuffer *b = nullptr;
    TRY(p->CreateSoundBuffer(a, &b, u));
    *out = new Buffer(this, b, a);
    return S_OK;
}
METHOD Device::DuplicateSoundBuffer(IDirectSoundBuffer *src, IDirectSoundBuffer **out)
{
    Guard g;
    if (!out)
        return E_POINTER;
    *out = nullptr;
    for (auto b : buffers)
        if (static_cast<IDirectSoundBuffer *>(b) == src)
        {
            IDirectSoundBuffer *r = nullptr;
            TRY(p->DuplicateSoundBuffer(b->p.Get(), &r));
            *out = new Buffer(this, r, &b->desc);
            return S_OK;
        }
    return DSERR_INVALIDPARAM;
}
static DWORD WINAPI monitor(void *ctx)
{
    auto d = static_cast<Device *>(ctx);
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> e;
    DWORD retry = 0;
    GUID last{};
    for (;;)
    {
        Sleep(250);
        {
            Guard g;
            if (d->refs == 1)
                break;
        }
        if (!e)
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e));
        ComPtr<IMMDevice> endpoint;
        GUID id{};
        LPWSTR key = nullptr;
        bool resolved = false;
        if (e && SUCCEEDED(e->GetDefaultAudioEndpoint(eRender, eConsole, &endpoint)) &&
            SUCCEEDED(endpoint->GetId(&key)))
        {
            auto part = wcsrchr(key, L'{');
            resolved = part && SUCCEEDED(CLSIDFromString(part, &id));
            CoTaskMemFree(key);
        }
        else
            e.Reset();
        if (!resolved && FAILED(GetDeviceID(&DSDEVID_DefaultPlayback, &id)))
            continue;
        if (last != id)
        {
            last = id;
            retry = 0;
            logEvent("v2 default", id.Data1);
        }
        Guard g;
        if (!d->level || id == d->current || (retry && LONG(GetTickCount() - retry) < 0))
            continue;
        HRESULT hr = d->moveTo(id);
        if (FAILED(hr))
        {
            logEvent("v2 retry", hr);
            retry = GetTickCount() + 2000;
        }
    }
    e.Reset();
    d->Release();
    if (SUCCEEDED(init))
        CoUninitialize();
    return 0;
}
static HANDLE startMonitor(Device *d)
{
    d->AddRef();
    d->watching = true;
    HANDLE t = CreateThread(nullptr, 0, monitor, d, 0, nullptr);
    if (!t)
    {
        d->watching = false;
        d->Release();
        logEvent("v2 polling fallback");
    }
    return t;
}
using Factory = decltype(&DirectSoundCreate8);
static Factory fallback;
static HRESULT WINAPI create(LPCGUID guid, IDirectSound8 **out, IUnknown *u)
{
    if (guid || u || !out)
        return fallback(guid, out, u);
    GUID id{};
    IDirectSound8 *raw = nullptr;
    if (FAILED(GetDeviceID(&DSDEVID_DefaultPlayback, &id)) || FAILED(DirectSoundCreate8(&id, &raw, nullptr)))
    {
        logEvent("original audio fallback");
        return fallback(guid, out, u);
    }
    auto d = new Device;
    d->current = id;
    d->p.Attach(raw);
    *out = d;
    logEvent("v2 ready", id.Data1);
#ifndef AUDIO_TEST
    if (HANDLE t = startMonitor(d))
        CloseHandle(t);
#endif
    return S_OK;
}
#ifndef AUDIO_TEST
BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID)
{
    if (reason != DLL_PROCESS_ATTACH)
        return TRUE;
    auto base = (BYTE *)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (nt->OptionalHeader.SizeOfImage < 0x458020 || memcmp(base + 0xd99f0, "\xff\x15\x1c\x80\x85\x00", 6))
        return TRUE;
    auto slot = (Factory *)(base + 0x45801c);
    auto eax = GetModuleHandleW(L"eax.dll");
    if (!eax || *slot != (Factory)GetProcAddress(eax, MAKEINTRESOURCEA(6)))
        return TRUE;
    DWORD old;
    HMODULE pinned;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)self,
                            &pinned))
        return TRUE;
    InitializeCriticalSection(&mutex);
    if (VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
    {
        fallback = *slot;
        *slot = create;
        VirtualProtect(slot, sizeof(*slot), old, &old);
    }
    return TRUE;
}
#endif
