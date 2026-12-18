#include "pch.h"
#include "lib/windows/audio.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <mmsystem.h>
#include <mmreg.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>

namespace ada::sys {
namespace {

// Undocumented but stable since Vista: used by every "audio switcher" tool.
interface DECLSPEC_UUID("f8679f50-850a-41cf-9c72-430f290290c8") IPolicyConfig : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, struct DeviceShareMode*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};
const CLSID CLSID_CPolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};

const GUID kOurContext = {0x7a3f1c52, 0x9b0e, 0x4d1a, {0x8e, 0x6c, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc}};

class VolumeCallback : public IAudioEndpointVolumeCallback {
public:
    std::function<void(float, bool, bool)> fn;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (!r) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioEndpointVolumeCallback)) {
            *ppv = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA data) override {
        if (data && fn) fn(data->fMasterVolume, data->bMuted != FALSE, data->guidEventContext == kOurContext);
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
};

class DeviceCallback : public IMMNotificationClient {
public:
    std::function<void()> fn;
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (!r) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppv = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { fire(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { fire(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { fire(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override {
        if (flow == eRender && role == eConsole) fire();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    void fire() {
        if (fn) fn();
    }
    std::atomic<ULONG> ref_{1};
};

} // namespace

struct Audio::Impl {
    ComPtr<IMMDeviceEnumerator> enumr;
    ComPtr<IMMDevice> device;
    ComPtr<IAudioEndpointVolume> vol;
    ComPtr<IAudioMeterInformation> meter;
    VolumeCallback* volCb = nullptr;
    DeviceCallback* devCb = nullptr;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> devicePending{false};
    float cachedVol = 0.5f;
    bool cachedMute = false;
    Audio* owner = nullptr;

    void bind_default() {
        if (vol && volCb) vol->UnregisterControlChangeNotify(volCb);
        vol.Reset();
        meter.Reset();
        device.Reset();
        if (FAILED(enumr->GetDefaultAudioEndpoint(eRender, eConsole, &device))) return;
        device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(vol.GetAddressOf()));
        device->Activate(__uuidof(IAudioMeterInformation), CLSCTX_ALL, nullptr,
                         reinterpret_cast<void**>(meter.GetAddressOf()));
        if (vol) {
            vol->GetMasterVolumeLevelScalar(&cachedVol);
            BOOL m = FALSE;
            vol->GetMute(&m);
            cachedMute = m != FALSE;
            if (volCb) vol->RegisterControlChangeNotify(volCb);
        }
    }
};

Audio::Audio() : d(std::make_unique<Impl>()) { d->owner = this; }
Audio::~Audio() { shutdown(); }

bool Audio::init() {
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&d->enumr)))) {
        ADA_LOG(L"MMDeviceEnumerator unavailable");
        return false;
    }
    auto alive = d->alive;
    d->volCb = new VolumeCallback();
    d->volCb->fn = [this, alive](float v, bool m, bool ours) {
        ui_post([this, alive, v, m, ours] {
            if (!*alive) return;
            d->cachedVol = v;
            d->cachedMute = m;
            if (on_volume) on_volume(v, m, ours);
        });
    };
    d->devCb = new DeviceCallback();
    d->devCb->fn = [this, alive] {
        if (d->devicePending.exchange(true)) return;
        ui_post([this, alive] {
            if (!*alive) return;
            d->devicePending = false;
            d->bind_default();
            if (on_devices_changed) on_devices_changed();
        });
    };
    d->enumr->RegisterEndpointNotificationCallback(d->devCb);
    d->bind_default();
    return true;
}

void Audio::shutdown() {
    if (!d || !d->enumr) return;
    *d->alive = false;
    if (d->vol && d->volCb) d->vol->UnregisterControlChangeNotify(d->volCb);
    if (d->devCb) d->enumr->UnregisterEndpointNotificationCallback(d->devCb);
    if (d->volCb) d->volCb->Release();
    if (d->devCb) d->devCb->Release();
    d->volCb = nullptr;
    d->devCb = nullptr;
    d->vol.Reset();
    d->meter.Reset();
    d->device.Reset();
    d->enumr.Reset();
}

float Audio::volume() const { return d->cachedVol; }
bool Audio::muted() const { return d->cachedMute; }

void Audio::set_volume(float v) {
    v = std::clamp(v, 0.f, 1.f);
    d->cachedVol = v;
    if (d->vol) d->vol->SetMasterVolumeLevelScalar(v, &kOurContext);
    if (d->vol && d->cachedMute && v > 0) {
        d->vol->SetMute(FALSE, &kOurContext);
        d->cachedMute = false;
    }
}

void Audio::set_muted(bool m) {
    d->cachedMute = m;
    if (d->vol) d->vol->SetMute(m ? TRUE : FALSE, &kOurContext);
}

float Audio::peak() {
    float p = 0;
    if (d->meter) d->meter->GetPeakValue(&p);
    return p;
}

std::vector<AudioDevice> Audio::outputs() {
    std::vector<AudioDevice> out;
    if (!d->enumr) return out;
    std::wstring defId;
    if (d->device) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(d->device->GetId(&id))) {
            defId = id;
            CoTaskMemFree(id);
        }
    }
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(d->enumr->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &coll))) return out;
    UINT n = 0;
    coll->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(coll->Item(i, &dev))) continue;
        LPWSTR id = nullptr;
        if (FAILED(dev->GetId(&id))) continue;
        AudioDevice ad;
        ad.id = id;
        CoTaskMemFree(id);
        ComPtr<IPropertyStore> ps;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) ad.name = pv.pwszVal;
            PropVariantClear(&pv);
        }
        ad.isDefault = ad.id == defId;
        out.push_back(std::move(ad));
    }
    return out;
}

void Audio::set_default_output(const std::wstring& id) {
    ComPtr<IPolicyConfig> pc;
    if (FAILED(CoCreateInstance(CLSID_CPolicyConfigClient, nullptr, CLSCTX_ALL, __uuidof(IPolicyConfig),
                                reinterpret_cast<void**>(pc.GetAddressOf())))) {
        ADA_LOG(L"IPolicyConfig unavailable");
        return;
    }
    pc->SetDefaultEndpoint(id.c_str(), eConsole);
    pc->SetDefaultEndpoint(id.c_str(), eMultimedia);
    pc->SetDefaultEndpoint(id.c_str(), eCommunications);
}

std::wstring Audio::default_output_name() {
    for (auto& o : outputs())
        if (o.isDefault) return o.name;
    return L"";
}

} // namespace ada::sys
