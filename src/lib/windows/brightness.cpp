#include "pch.h"
#include "lib/windows/brightness.h"
#include "lib/runtime/log.h"

#include <objbase.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <physicalmonitorenumerationapi.h>
#include <highlevelmonitorconfigurationapi.h>

#include <condition_variable>
#include <thread>

#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "dxva2.lib")

namespace ada::sys {
namespace {

struct ScopedBstr {
    BSTR b = nullptr;
    explicit ScopedBstr(const wchar_t* s) : b(s ? SysAllocString(s) : nullptr) {}
    ~ScopedBstr() {
        if (b) SysFreeString(b);
    }
    ScopedBstr(const ScopedBstr&) = delete;
    ScopedBstr& operator=(const ScopedBstr&) = delete;
    operator BSTR() const { return b; }
};

struct ScopedVariant {
    VARIANT v{};
    ScopedVariant() { VariantInit(&v); }
    ~ScopedVariant() { VariantClear(&v); }
    ScopedVariant(const ScopedVariant&) = delete;
    ScopedVariant& operator=(const ScopedVariant&) = delete;
};

struct DdcMonitor {
    PHYSICAL_MONITOR pm{};
    DWORD minB = 0;
    DWORD maxB = 100;
};

BOOL CALLBACK enum_monitors_proc(HMONITOR hMon, HDC, LPRECT, LPARAM lp) {
    auto* list = reinterpret_cast<std::vector<HMONITOR>*>(lp);
    if (list && hMon) {
        list->push_back(hMon);
    }
    return TRUE;
}

class WmiBackend {
public:
    bool init(int& outCurrent) {
        ComPtr<IWbemLocator> locator;
        HRESULT hr = CoCreateInstance(
            CLSID_WbemLocator,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&locator));
        if (FAILED(hr) || !locator) {
            ADA_LOG(L"Brightness(WMI): CoCreateInstance(WbemLocator) failed 0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        ScopedBstr ns(L"ROOT\\WMI");
        ComPtr<IWbemServices> services;
        hr = locator->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &services);
        if (FAILED(hr) || !services) {
            ADA_LOG(L"Brightness(WMI): ConnectServer(ROOT\\WMI) failed 0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        hr = CoSetProxyBlanket(
            services.Get(),
            RPC_C_AUTHN_WINNT,
            RPC_C_AUTHZ_NONE,
            nullptr,
            RPC_C_AUTHN_LEVEL_CALL,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE);
        if (FAILED(hr)) {
            ADA_LOG(L"Brightness(WMI): CoSetProxyBlanket failed 0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        // 1. Read CurrentBrightness from WmiMonitorBrightness.
        ScopedBstr wql(L"WQL");
        ScopedBstr qCur(L"SELECT CurrentBrightness FROM WmiMonitorBrightness");
        ComPtr<IEnumWbemClassObject> curEnum;
        hr = services->ExecQuery(
            wql,
            qCur,
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
            nullptr,
            &curEnum);
        if (FAILED(hr) || !curEnum) {
            return false;
        }

        int readBrightness = -1;
        {
            ComPtr<IWbemClassObject> obj;
            ULONG returned = 0;
            hr = curEnum->Next(WBEM_INFINITE, 1, &obj, &returned);
            if (SUCCEEDED(hr) && returned == 1 && obj) {
                ScopedVariant vBright;
                if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &vBright.v, nullptr, nullptr))) {
                    switch (vBright.v.vt) {
                    case VT_UI1: readBrightness = static_cast<int>(vBright.v.bVal); break;
                    case VT_I2:  readBrightness = static_cast<int>(vBright.v.iVal); break;
                    case VT_UI2: readBrightness = static_cast<int>(vBright.v.uiVal); break;
                    case VT_I4:  readBrightness = static_cast<int>(vBright.v.lVal); break;
                    case VT_UI4: readBrightness = static_cast<int>(vBright.v.ulVal); break;
                    default: break;
                    }
                }
            }
        }
        if (readBrightness < 0) {
            return false;
        }

        // 2. Enumerate WmiMonitorBrightnessMethods instance paths.
        ScopedBstr qMethods(L"SELECT * FROM WmiMonitorBrightnessMethods");
        ComPtr<IEnumWbemClassObject> methEnum;
        hr = services->ExecQuery(
            wql,
            qMethods,
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
            nullptr,
            &methEnum);
        if (FAILED(hr) || !methEnum) {
            return false;
        }

        std::vector<std::wstring> paths;
        for (;;) {
            ComPtr<IWbemClassObject> obj;
            ULONG returned = 0;
            hr = methEnum->Next(WBEM_INFINITE, 1, &obj, &returned);
            if (FAILED(hr) || returned == 0 || !obj) break;

            ScopedVariant vPath;
            if (SUCCEEDED(obj->Get(L"__RELPATH", 0, &vPath.v, nullptr, nullptr)) &&
                vPath.v.vt == VT_BSTR && vPath.v.bstrVal && vPath.v.bstrVal[0] != L'\0') {
                paths.emplace_back(vPath.v.bstrVal);
            }
        }
        if (paths.empty()) {
            return false;
        }

        // 3. Cache the WmiSetBrightness in-parameters signature.
        ScopedBstr className(L"WmiMonitorBrightnessMethods");
        ComPtr<IWbemClassObject> methodClass;
        hr = services->GetObject(className, 0, nullptr, &methodClass, nullptr);
        if (FAILED(hr) || !methodClass) {
            ADA_LOG(L"Brightness(WMI): GetObject(WmiMonitorBrightnessMethods) failed 0x%08X",
                static_cast<unsigned>(hr));
            return false;
        }

        ComPtr<IWbemClassObject> inSig;
        hr = methodClass->GetMethod(L"WmiSetBrightness", 0, &inSig, nullptr);
        if (FAILED(hr) || !inSig) {
            ADA_LOG(L"Brightness(WMI): GetMethod(WmiSetBrightness) failed 0x%08X",
                static_cast<unsigned>(hr));
            return false;
        }

        svc_ = std::move(services);
        inParamsSig_ = std::move(inSig);
        instancePaths_ = std::move(paths);
        outCurrent = std::clamp(readBrightness, 0, 100);
        return true;
    }

    bool apply(int percent) {
        if (!svc_ || !inParamsSig_ || instancePaths_.empty()) return false;

        ComPtr<IWbemClassObject> inParams;
        HRESULT hr = inParamsSig_->SpawnInstance(0, &inParams);
        if (FAILED(hr) || !inParams) {
            ADA_LOG(L"Brightness(WMI): SpawnInstance failed 0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        // Timeout is CIM_UINT32 (OLE Automation maps uint32 to VT_I4; fall back to VT_UI4 if needed).
        ScopedVariant vTimeout;
        vTimeout.v.vt = VT_I4;
        vTimeout.v.lVal = 0;
        hr = inParams->Put(L"Timeout", 0, &vTimeout.v, 0);
        if (FAILED(hr)) {
            vTimeout.v.vt = VT_UI4;
            vTimeout.v.ulVal = 0;
            hr = inParams->Put(L"Timeout", 0, &vTimeout.v, 0);
            if (FAILED(hr)) {
                ADA_LOG(L"Brightness(WMI): Put(Timeout) failed 0x%08X", static_cast<unsigned>(hr));
                return false;
            }
        }

        // Brightness is CIM_UINT8 (VT_UI1).
        ScopedVariant vBrightness;
        vBrightness.v.vt = VT_UI1;
        vBrightness.v.bVal = static_cast<BYTE>(std::clamp(percent, 0, 100));
        hr = inParams->Put(L"Brightness", 0, &vBrightness.v, 0);
        if (FAILED(hr)) {
            ADA_LOG(L"Brightness(WMI): Put(Brightness) failed 0x%08X", static_cast<unsigned>(hr));
            return false;
        }

        ScopedBstr methodName(L"WmiSetBrightness");
        bool anyOk = false;
        for (const auto& path : instancePaths_) {
            ScopedBstr objPath(path.c_str());
            hr = svc_->ExecMethod(objPath, methodName, 0, nullptr, inParams.Get(), nullptr, nullptr);
            if (SUCCEEDED(hr)) {
                anyOk = true;
            } else {
                ADA_LOG(L"Brightness(WMI): ExecMethod(%s) failed 0x%08X",
                    path.c_str(), static_cast<unsigned>(hr));
            }
        }
        return anyOk;
    }

    void reset() {
        instancePaths_.clear();
        inParamsSig_.Reset();
        svc_.Reset();
    }

private:
    ComPtr<IWbemServices> svc_;
    ComPtr<IWbemClassObject> inParamsSig_;
    std::vector<std::wstring> instancePaths_;
};

class DdcBackend {
public:
    bool init(int& outCurrent) {
        std::vector<HMONITOR> hMonitors;
        EnumDisplayMonitors(nullptr, nullptr, enum_monitors_proc, reinterpret_cast<LPARAM>(&hMonitors));

        bool haveInitial = false;
        int initialPct = 50;

        for (HMONITOR hMon : hMonitors) {
            DWORD count = 0;
            if (!GetNumberOfPhysicalMonitorsFromHMONITOR(hMon, &count) || count == 0) {
                continue;
            }

            std::vector<PHYSICAL_MONITOR> pms(count);
            if (!GetPhysicalMonitorsFromHMONITOR(hMon, count, pms.data())) {
                continue;
            }

            for (auto& pm : pms) {
                DWORD minB = 0;
                DWORD curB = 0;
                DWORD maxB = 0;
                if (GetMonitorBrightness(pm.hPhysicalMonitor, &minB, &curB, &maxB) && maxB > minB) {
                    if (!haveInitial) {
                        const double ratio = static_cast<double>(curB - minB) /
                                             static_cast<double>(maxB - minB);
                        initialPct = std::clamp(static_cast<int>(std::lround(ratio * 100.0)), 0, 100);
                        haveInitial = true;
                    }
                    monitors_.push_back(DdcMonitor{ pm, minB, maxB });
                } else {
                    DestroyPhysicalMonitors(1, &pm);
                }
            }
        }

        if (monitors_.empty()) {
            return false;
        }
        outCurrent = initialPct;
        return true;
    }

    bool apply(int percent) {
        if (monitors_.empty()) return false;
        const int clamped = std::clamp(percent, 0, 100);
        bool anyOk = false;
        for (auto& m : monitors_) {
            const double scaled = static_cast<double>(clamped) *
                                  static_cast<double>(m.maxB - m.minB) / 100.0;
            DWORD raw = m.minB + static_cast<DWORD>(std::lround(scaled));
            raw = std::clamp(raw, m.minB, m.maxB);
            if (SetMonitorBrightness(m.pm.hPhysicalMonitor, raw)) {
                anyOk = true;
            }
        }
        return anyOk;
    }

    void shutdown() {
        if (monitors_.empty()) return;
        std::vector<PHYSICAL_MONITOR> raw;
        raw.reserve(monitors_.size());
        for (const auto& m : monitors_) {
            raw.push_back(m.pm);
        }
        DestroyPhysicalMonitors(static_cast<DWORD>(raw.size()), raw.data());
        monitors_.clear();
    }

private:
    std::vector<DdcMonitor> monitors_;
};

} // namespace

struct Brightness::Impl {
    std::atomic<bool> available{ false };
    std::atomic<int> cached{ 0 };

    std::mutex mx;
    std::condition_variable cv;
    bool stop = false;
    std::optional<int> pendingTarget;
    std::thread worker;

    void worker_main() {
        const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool comInit = SUCCEEDED(hrCom);
        if (FAILED(hrCom) && hrCom != RPC_E_CHANGED_MODE) {
            ADA_LOG(L"Brightness: CoInitializeEx failed 0x%08X", static_cast<unsigned>(hrCom));
        }

        const HRESULT hrSec = CoInitializeSecurity(
            nullptr,
            -1,
            nullptr,
            nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT,
            RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr,
            EOAC_NONE,
            nullptr);
        if (FAILED(hrSec) && hrSec != RPC_E_TOO_LATE) {
            ADA_LOG(L"Brightness: CoInitializeSecurity failed 0x%08X", static_cast<unsigned>(hrSec));
        }

        WmiBackend wmi;
        DdcBackend ddc;
        bool useWmi = false;
        bool useDdc = false;
        int initialBrightness = 0;

        try {
            if (wmi.init(initialBrightness)) {
                useWmi = true;
            } else if (ddc.init(initialBrightness)) {
                useDdc = true;
            }
        } catch (std::exception const& e) {
            ADA_LOG(L"Brightness: backend init exception %S", e.what());
        } catch (...) {
            ADA_LOG(L"Brightness: backend init unknown exception");
        }

        if (useWmi || useDdc) {
            {
                std::lock_guard lk(mx);
                if (!pendingTarget.has_value()) {
                    cached.store(initialBrightness, std::memory_order_relaxed);
                }
            }
            available.store(true, std::memory_order_release);

            constexpr auto kMinInterval = std::chrono::milliseconds(33); // ~30 Hz
            auto lastApply = std::chrono::steady_clock::now() - kMinInterval;

            for (;;) {
                int target = -1;
                {
                    std::unique_lock lk(mx);
                    cv.wait(lk, [this] { return stop || pendingTarget.has_value(); });
                    if (stop) break;

                    const auto now = std::chrono::steady_clock::now();
                    const auto nextAllowed = lastApply + kMinInterval;
                    if (now < nextAllowed) {
                        cv.wait_until(lk, nextAllowed, [this] { return stop; });
                        if (stop) break;
                    }

                    if (!pendingTarget.has_value()) continue;
                    target = *pendingTarget;
                    pendingTarget.reset();
                }

                try {
                    if (useWmi) {
                        wmi.apply(target);
                    } else if (useDdc) {
                        ddc.apply(target);
                    }
                } catch (std::exception const& e) {
                    ADA_LOG(L"Brightness: apply exception %S", e.what());
                } catch (...) {
                    ADA_LOG(L"Brightness: apply unknown exception");
                }

                lastApply = std::chrono::steady_clock::now();
            }
        } else {
            available.store(false, std::memory_order_release);
        }

        // Release all COM objects and physical monitor handles before CoUninitialize.
        ddc.shutdown();
        wmi.reset();

        if (comInit) {
            CoUninitialize();
        }
    }
};

Brightness::Brightness() : d(std::make_unique<Impl>()) {}

Brightness::~Brightness() {
    shutdown();
}

bool Brightness::init() {
    if (d->worker.joinable()) {
        return true;
    }

    {
        std::lock_guard lk(d->mx);
        d->stop = false;
        d->pendingTarget.reset();
    }
    d->available.store(false, std::memory_order_release);

    try {
        d->worker = std::thread([impl = d.get()] { impl->worker_main(); });
        return true;
    } catch (std::exception const& e) {
        ADA_LOG(L"Brightness: failed to start worker thread %S", e.what());
        return false;
    }
}

void Brightness::shutdown() {
    if (!d) return;

    {
        std::lock_guard lk(d->mx);
        d->stop = true;
        d->pendingTarget.reset();
    }
    d->cv.notify_all();

    if (d->worker.joinable()) {
        try {
            d->worker.join();
        } catch (std::exception const& e) {
            ADA_LOG(L"Brightness: worker join exception %S", e.what());
        } catch (...) {
        }
    }

    d->available.store(false, std::memory_order_release);
}

bool Brightness::available() const {
    return d->available.load(std::memory_order_acquire);
}

int Brightness::get() const {
    return d->cached.load(std::memory_order_relaxed);
}

void Brightness::set(int percent) {
    const int clamped = std::clamp(percent, 0, 100);
    d->cached.store(clamped, std::memory_order_relaxed);
    {
        std::lock_guard lk(d->mx);
        if (d->stop) return;
        d->pendingTarget = clamped;
    }
    d->cv.notify_one();
}

} // namespace ada::sys
