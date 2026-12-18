#define AUDIO_TEST
#include "AudioSwitch.cpp"
#include <cassert>
std::vector<GUID> ids;
BOOL CALLBACK list(LPGUID id, LPCWSTR, LPCWSTR, LPVOID)
{
    if (id)
        ids.push_back(*id);
    return TRUE;
}
int main()
{
    InitializeCriticalSection(&mutex);
    CoInitialize(nullptr);
    fallback = DirectSoundCreate8;
    DirectSoundEnumerateW(list, nullptr);
    printf("outputs %u\n", unsigned(ids.size()));
    ComPtr<IDirectSound8> api;
    HRESULT hr = create(nullptr, &api, nullptr);
    printf("create %lx\n", hr);
    if (FAILED(hr) || ids.empty())
        return 1;
    auto d = static_cast<Device *>(api.Get());
    assert(SUCCEEDED(d->SetCooperativeLevel(GetDesktopWindow(), DSSCL_PRIORITY)));
    DSBUFFERDESC a{};
    a.dwSize = sizeof(a);
    a.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRL3D;
    ComPtr<IDirectSoundBuffer> master, buf;
    assert(SUCCEEDED(d->CreateSoundBuffer(&a, &master, nullptr)));
    ComPtr<IDirectSound3DListener> listener;
    assert(SUCCEEDED(master->QueryInterface(IID_IDirectSound3DListener, (void **)listener.ReleaseAndGetAddressOf())));
    WAVEFORMATEX fmt = {1, 1, 22050, 44100, 2, 16, 0};
    a.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRL3D | DSBCAPS_CTRLFREQUENCY | DSBCAPS_GLOBALFOCUS;
    a.dwBufferBytes = 44100;
    a.lpwfxFormat = &fmt;
    assert(SUCCEEDED(d->CreateSoundBuffer(&a, &buf, nullptr)));
    ComPtr<IDirectSound3DBuffer> spatial;
    assert(SUCCEEDED(buf->QueryInterface(IID_IDirectSound3DBuffer, (void **)spatial.ReleaseAndGetAddressOf())));
    ComPtr<IDirectSoundBuffer8> ext;
    assert(SUCCEEDED(buf->QueryInterface(IID_IDirectSoundBuffer8, (void **)ext.ReleaseAndGetAddressOf())));
    spatial->SetPosition(2, 3, 4, 0);
    buf->SetVolume(-1500);
    void *x;
    DWORD n;
    assert(SUCCEEDED(buf->Lock(0, 0, &x, &n, nullptr, nullptr, DSBLOCK_ENTIREBUFFER)));
    memset(x, 0, n);
    assert(d->moveTo(ids[0]) == S_FALSE);
    buf->Unlock(x, n, nullptr, 0);
    assert(SUCCEEDED(buf->Play(0, 0, DSBPLAY_LOOPING)));
    GUID orig = d->current, target = orig;
    for (auto id : ids)
        if (id != orig)
        {
            target = id;
            break;
        }
    printf("different %d\n", target != orig);
    for (auto id : {target, orig})
    {
        if (id == orig && target != orig)
        {
            d->next = 0;
            d->poll();
            hr = d->current == orig ? S_OK : E_FAIL;
        }
        else
            hr = d->moveTo(id);
        printf("move %lx\n", hr);
        if (hr != S_OK)
            return 2;
        d->next = GetTickCount() + 3000;
        LONG vol = 0;
        DWORD status = 0;
        D3DVECTOR pos{};
        ext->GetStatus(&status);
        buf->GetVolume(&vol);
        spatial->GetPosition(&pos);
        assert((status & DSBSTATUS_LOOPING) && vol == -1500 && pos.x == 2);
    }
    assert(target != orig);
    assert(d->moveTo(target) == S_OK);
    HANDLE worker = startMonitor(d);
    assert(worker);
    Sleep(1400);
    {
        Guard g;
        assert(d->current == orig);
    }
    ext.Reset();
    spatial.Reset();
    buf.Reset();
    listener.Reset();
    master.Reset();
    api.Reset();
    assert(WaitForSingleObject(worker, 3000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    puts("PASS");
    return 0;
}
