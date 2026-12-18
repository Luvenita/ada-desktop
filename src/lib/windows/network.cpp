#include "pch.h"
#include "lib/windows/network.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"
#include "config/demo.h"

#include <wlanapi.h>
#include <winrt/Windows.Devices.Radios.h>

#pragma comment(lib, "wlanapi.lib")

namespace ada::sys {
namespace {

namespace WDR = winrt::Windows::Devices::Radios;

std::wstring ssid_to_wide(const DOT11_SSID& ssid) {
    if (ssid.uSSIDLength == 0) return {};
    const int byteLen = static_cast<int>(std::min<ULONG>(ssid.uSSIDLength, DOT11_SSID_MAX_LENGTH));
    const char* raw = reinterpret_cast<const char*>(ssid.ucSSID);

    int wlen = MultiByteToWideChar(CP_UTF8, 0, raw, byteLen, nullptr, 0);
    UINT cp = CP_UTF8;
    if (wlen <= 0) {
        cp = CP_ACP;
        wlen = MultiByteToWideChar(cp, 0, raw, byteLen, nullptr, 0);
        if (wlen <= 0) return {};
    }

    std::wstring out(static_cast<size_t>(wlen), L'\0');
    if (MultiByteToWideChar(cp, 0, raw, byteLen, out.data(), wlen) <= 0) {
        return {};
    }

    // Strip embedded or trailing NUL characters (some hidden APs advertise NUL-filled SSIDs).
    out.erase(std::remove(out.begin(), out.end(), L'\0'), out.end());
    return out;
}

WDR::RadioKind to_winrt_kind(RadioKind k) {
    switch (k) {
    case RadioKind::WiFi:      return WDR::RadioKind::WiFi;
    case RadioKind::Bluetooth: return WDR::RadioKind::Bluetooth;
    }
    return WDR::RadioKind::Other;
}

struct ProfileInfo {
    std::wstring profileName;
    DOT11_BSS_TYPE bssType = dot11_BSS_type_infrastructure;
};

struct WifiState : std::enable_shared_from_this<WifiState> {
    Wifi* owner = nullptr; // Accessed only on UI thread while alive == true.

    std::atomic<bool> initialized{ false };
    std::atomic<bool> alive{ false };
    std::atomic<bool> notifyPending{ false };
    std::atomic<bool> refreshInFlight{ false };
    std::atomic<bool> refreshDirty{ false };
    std::atomic<bool> needReEnum{ false };

    // Protects WLAN API handle usage and closing. Never locked inside wlan_callback.
    std::mutex apiMx;
    HANDLE handle = nullptr;
    GUID ifaceGuid{};
    bool hasInterface = false;

    // Protects cached UI-facing state.
    mutable std::mutex stateMx;
    bool available = false;
    bool connected = false;
    std::wstring currentSsid;
    int signalQuality = 0;
    std::vector<WifiNetwork> networks;
    std::unordered_map<std::wstring, ProfileInfo> profilesBySsid;

    void post_changed() {
        if (!alive.load(std::memory_order_acquire)) return;
        if (notifyPending.exchange(true, std::memory_order_acq_rel)) return;

        std::weak_ptr<WifiState> weak = weak_from_this();
        ada::ui_post([weak] {
            auto s = weak.lock();
            if (!s) return;
            s->notifyPending.store(false, std::memory_order_release);
            if (!s->alive.load(std::memory_order_acquire)) return;
            if (!s->owner) return;
            auto cb = s->owner->on_changed;
            if (cb) cb();
        });
    }

    void schedule_refresh(bool reEnum) {
        if (!alive.load(std::memory_order_acquire)) return;
        if (reEnum) {
            needReEnum.store(true, std::memory_order_release);
        }
        refreshDirty.store(true, std::memory_order_release);
        if (refreshInFlight.exchange(true, std::memory_order_acq_rel)) {
            return;
        }

        std::weak_ptr<WifiState> weak = weak_from_this();
        ada::bg_run([weak] {
            auto s = weak.lock();
            if (!s) return;

            for (;;) {
                while (s->refreshDirty.exchange(false, std::memory_order_acq_rel)) {
                    if (!s->alive.load(std::memory_order_acquire)) break;
                    const bool doReEnum = s->needReEnum.exchange(false, std::memory_order_acq_rel);
                    s->refresh_on_bg(doReEnum);
                }

                s->refreshInFlight.store(false, std::memory_order_release);
                if (!s->alive.load(std::memory_order_acquire)) break;
                if (!s->refreshDirty.load(std::memory_order_acquire)) break;
                if (s->refreshInFlight.exchange(true, std::memory_order_acq_rel)) break;
            }
        });
    }

    void refresh_on_bg(bool reEnum) {
        bool newAvailable = false;
        bool newConnected = false;
        std::wstring newSsid;
        int newSignal = 0;
        std::vector<WifiNetwork> newNetworks;
        std::unordered_map<std::wstring, ProfileInfo> newProfiles;

        {
            std::lock_guard apiLk(apiMx);
            if (!alive.load(std::memory_order_acquire) || !handle) return;

            if (reEnum) {
                hasInterface = false;
                ifaceGuid = GUID{};
                PWLAN_INTERFACE_INFO_LIST ifList = nullptr;
                DWORD err = WlanEnumInterfaces(handle, nullptr, &ifList);
                if (err == ERROR_SUCCESS && ifList) {
                    if (ifList->dwNumberOfItems > 0) {
                        ifaceGuid = ifList->InterfaceInfo[0].InterfaceGuid;
                        hasInterface = true;
                    }
                    WlanFreeMemory(ifList);
                } else if (err != ERROR_SUCCESS) {
                    ADA_LOG(L"Wifi: WlanEnumInterfaces failed (%lu)", err);
                }
            }

            newAvailable = hasInterface;

            if (hasInterface) {
                // 1. Current connection attributes.
                DWORD dataSize = 0;
                PWLAN_CONNECTION_ATTRIBUTES connAttrs = nullptr;
                WLAN_OPCODE_VALUE_TYPE opCode = wlan_opcode_value_type_invalid;
                DWORD err = WlanQueryInterface(
                    handle,
                    &ifaceGuid,
                    wlan_intf_opcode_current_connection,
                    nullptr,
                    &dataSize,
                    reinterpret_cast<PVOID*>(&connAttrs),
                    &opCode);
                if (err == ERROR_SUCCESS && connAttrs) {
                    if (connAttrs->isState == wlan_interface_state_connected) {
                        newConnected = true;
                        newSsid = ssid_to_wide(connAttrs->wlanAssociationAttributes.dot11Ssid);
                        newSignal = static_cast<int>(
                            std::min<ULONG>(connAttrs->wlanAssociationAttributes.wlanSignalQuality, 100UL));
                    }
                    WlanFreeMemory(connAttrs);
                } else if (err != ERROR_INVALID_STATE && err != ERROR_NOT_FOUND) {
                    ADA_LOG(L"Wifi: WlanQueryInterface(current_connection) failed (%lu)", err);
                }

                // 2. Available network list.
                PWLAN_AVAILABLE_NETWORK_LIST netList = nullptr;
                err = WlanGetAvailableNetworkList(
                    handle,
                    &ifaceGuid,
                    WLAN_AVAILABLE_NETWORK_INCLUDE_ALL_MANUAL_HIDDEN_PROFILES,
                    nullptr,
                    &netList);
                if (err == ERROR_SUCCESS && netList) {
                    std::unordered_map<std::wstring, WifiNetwork> deduped;
                    deduped.reserve(netList->dwNumberOfItems);

                    for (DWORD i = 0; i < netList->dwNumberOfItems; ++i) {
                        const WLAN_AVAILABLE_NETWORK& item = netList->Network[i];
                        std::wstring ssid = ssid_to_wide(item.dot11Ssid);
                        if (ssid.empty()) continue;

                        const bool isConn = (item.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0;
                        const bool hasProf = ((item.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0) &&
                                             (item.strProfileName[0] != L'\0');
                        const int sig = static_cast<int>(std::min<ULONG>(item.wlanSignalQuality, 100UL));
                        const bool sec = (item.bSecurityEnabled != FALSE);

                        auto [it, inserted] = deduped.emplace(ssid, WifiNetwork{});
                        if (inserted) {
                            it->second.ssid = ssid;
                            it->second.signal = sig;
                            it->second.secured = sec;
                            it->second.connected = isConn;
                            it->second.hasProfile = hasProf;
                        } else {
                            it->second.signal = std::max(it->second.signal, sig);
                            it->second.secured = it->second.secured || sec;
                            it->second.connected = it->second.connected || isConn;
                            it->second.hasProfile = it->second.hasProfile || hasProf;
                        }

                        if (hasProf) {
                            auto pIt = newProfiles.find(ssid);
                            if (pIt == newProfiles.end() || isConn) {
                                DOT11_BSS_TYPE bss = item.dot11BssType;
                                if (bss != dot11_BSS_type_infrastructure &&
                                    bss != dot11_BSS_type_independent) {
                                    bss = dot11_BSS_type_infrastructure;
                                }
                                newProfiles[ssid] = ProfileInfo{ std::wstring(item.strProfileName), bss };
                            }
                        }
                    }

                    WlanFreeMemory(netList);

                    newNetworks.reserve(deduped.size());
                    for (auto& kv : deduped) {
                        if (newConnected && !newSsid.empty() && kv.second.ssid == newSsid) {
                            kv.second.connected = true;
                            if (newSignal > 0) kv.second.signal = newSignal;
                        }
                        newNetworks.push_back(std::move(kv.second));
                    }

                    std::sort(newNetworks.begin(), newNetworks.end(),
                        [](const WifiNetwork& a, const WifiNetwork& b) {
                            if (a.connected != b.connected) return a.connected > b.connected;
                            if (a.signal != b.signal) return a.signal > b.signal;
                            return a.ssid < b.ssid;
                        });
                } else if (err != ERROR_SUCCESS && err != ERROR_INVALID_STATE) {
                    ADA_LOG(L"Wifi: WlanGetAvailableNetworkList failed (%lu)", err);
                }
            }
        }

        {
            std::lock_guard lk(stateMx);
            available = newAvailable;
            connected = newConnected;
            currentSsid = std::move(newSsid);
            signalQuality = newConnected ? newSignal : 0;
            networks = std::move(newNetworks);
            profilesBySsid = std::move(newProfiles);
        }

        post_changed();
    }

    static VOID WINAPI wlan_callback(PWLAN_NOTIFICATION_DATA data, PVOID ctx) {
        if (!data || !ctx) return;
        auto* st = static_cast<WifiState*>(ctx);
        if (!st->alive.load(std::memory_order_acquire)) return;

        if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_MSM) {
            switch (data->NotificationCode) {
            case wlan_notification_msm_signal_quality_change:
                if (data->pData && data->dwDataSize >= sizeof(WLAN_SIGNAL_QUALITY)) {
                    const ULONG rawQ = *static_cast<const WLAN_SIGNAL_QUALITY*>(data->pData);
                    const int q = static_cast<int>(std::min<ULONG>(rawQ, 100UL));
                    {
                        std::lock_guard lk(st->stateMx);
                        if (st->connected) {
                            st->signalQuality = q;
                            for (auto& net : st->networks) {
                                if (net.connected) {
                                    net.signal = q;
                                }
                            }
                        }
                    }
                    st->post_changed();
                }
                break;

            case wlan_notification_msm_connected:
            case wlan_notification_msm_disconnected:
            case wlan_notification_msm_radio_state_change:
                st->schedule_refresh(false);
                break;

            default:
                break;
            }
        } else if (data->NotificationSource == WLAN_NOTIFICATION_SOURCE_ACM) {
            switch (data->NotificationCode) {
            case wlan_notification_acm_interface_arrival:
            case wlan_notification_acm_interface_removal:
                st->schedule_refresh(true);
                break;

            case wlan_notification_acm_disconnected:
                {
                    std::lock_guard lk(st->stateMx);
                    st->connected = false;
                    st->currentSsid.clear();
                    st->signalQuality = 0;
                    for (auto& net : st->networks) {
                        net.connected = false;
                    }
                }
                st->post_changed();
                st->schedule_refresh(false);
                break;

            case wlan_notification_acm_connection_complete:
            case wlan_notification_acm_connection_attempt_fail:
            case wlan_notification_acm_scan_complete:
            case wlan_notification_acm_scan_fail:
            case wlan_notification_acm_scan_list_refresh:
            case wlan_notification_acm_profile_change:
            case wlan_notification_acm_profiles_exhausted:
            case wlan_notification_acm_network_available:
            case wlan_notification_acm_network_not_available:
                st->schedule_refresh(false);
                break;

            default:
                break;
            }
        }
    }
};

struct RadioEntry {
    WDR::Radio radio{ nullptr };
    WDR::Radio::StateChanged_revoker revoker;
    WDR::RadioKind kind = WDR::RadioKind::Other;
    WDR::RadioState state = WDR::RadioState::Unknown;
    bool rememberedOn = false;
};

struct RadiosState : std::enable_shared_from_this<RadiosState> {
    Radios* owner = nullptr; // Accessed only on UI thread while alive == true.

    std::atomic<bool> initialized{ false };
    std::atomic<bool> alive{ false };
    std::atomic<bool> notifyPending{ false };

    mutable std::mutex mx;
    std::vector<RadioEntry> radios;
    bool airplaneActive = false;
    bool hasRemembered = false;

    void post_changed() {
        if (!alive.load(std::memory_order_acquire)) return;
        if (notifyPending.exchange(true, std::memory_order_acq_rel)) return;

        std::weak_ptr<RadiosState> weak = weak_from_this();
        ada::ui_post([weak] {
            auto s = weak.lock();
            if (!s) return;
            s->notifyPending.store(false, std::memory_order_release);
            if (!s->alive.load(std::memory_order_acquire)) return;
            if (!s->owner) return;
            auto cb = s->owner->on_changed;
            if (cb) cb();
        });
    }
};

} // namespace

// -----------------------------------------------------------------------------
// Wifi
// -----------------------------------------------------------------------------

struct Wifi::Impl {
    std::shared_ptr<WifiState> st;
    explicit Impl(Wifi* owner) : st(std::make_shared<WifiState>()) {
        st->owner = owner;
    }
};

Wifi::Wifi() : d(std::make_unique<Impl>(this)) {}

Wifi::~Wifi() {
    shutdown();
}

bool Wifi::init() {
    auto& st = d->st;
    if (st->initialized.load(std::memory_order_acquire)) {
        return true;
    }

    DWORD negotiated = 0;
    HANDLE h = nullptr;
    DWORD err = WlanOpenHandle(2, nullptr, &negotiated, &h);
    if (err != ERROR_SUCCESS || !h) {
        ADA_LOG(L"Wifi: WlanOpenHandle failed (%lu)", err);
        return false;
    }

    GUID firstGuid{};
    bool hasIface = false;
    PWLAN_INTERFACE_INFO_LIST ifList = nullptr;
    err = WlanEnumInterfaces(h, nullptr, &ifList);
    if (err == ERROR_SUCCESS && ifList) {
        if (ifList->dwNumberOfItems > 0) {
            firstGuid = ifList->InterfaceInfo[0].InterfaceGuid;
            hasIface = true;
        }
        WlanFreeMemory(ifList);
    } else if (err != ERROR_SUCCESS) {
        ADA_LOG(L"Wifi: WlanEnumInterfaces failed (%lu)", err);
    }

    {
        std::lock_guard apiLk(st->apiMx);
        st->handle = h;
        st->ifaceGuid = firstGuid;
        st->hasInterface = hasIface;
    }
    {
        std::lock_guard stLk(st->stateMx);
        st->available = hasIface;
    }

    st->owner = this;
    st->alive.store(true, std::memory_order_release);

    DWORD prevSource = 0;
    err = WlanRegisterNotification(
        h,
        WLAN_NOTIFICATION_SOURCE_ACM | WLAN_NOTIFICATION_SOURCE_MSM,
        TRUE,
        &WifiState::wlan_callback,
        st.get(),
        nullptr,
        &prevSource);
    if (err != ERROR_SUCCESS) {
        ADA_LOG(L"Wifi: WlanRegisterNotification failed (%lu)", err);
        st->alive.store(false, std::memory_order_release);
        {
            std::lock_guard apiLk(st->apiMx);
            WlanCloseHandle(h, nullptr);
            st->handle = nullptr;
            st->hasInterface = false;
        }
        {
            std::lock_guard stLk(st->stateMx);
            st->available = false;
        }
        return false;
    }

    st->initialized.store(true, std::memory_order_release);
    st->schedule_refresh(false);
    return true;
}

void Wifi::shutdown() {
    if (!d || !d->st) return;
    auto& st = d->st;
    if (!st->initialized.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    st->alive.store(false, std::memory_order_release);
    st->owner = nullptr;

    HANDLE h = nullptr;
    {
        std::lock_guard apiLk(st->apiMx);
        h = st->handle;
    }

    if (h) {
        // Unregister notifications BEFORE closing the handle so any active
        // notification callback finishes before resources are torn down.
        DWORD prevSource = 0;
        DWORD err = WlanRegisterNotification(
            h,
            WLAN_NOTIFICATION_SOURCE_NONE,
            TRUE,
            nullptr,
            nullptr,
            nullptr,
            &prevSource);
        if (err != ERROR_SUCCESS) {
            ADA_LOG(L"Wifi: WlanRegisterNotification(NONE) failed (%lu)", err);
        }

        std::lock_guard apiLk(st->apiMx);
        if (st->handle) {
            WlanCloseHandle(st->handle, nullptr);
            st->handle = nullptr;
        }
        st->hasInterface = false;
    }

    {
        std::lock_guard stLk(st->stateMx);
        st->available = false;
        st->connected = false;
        st->currentSsid.clear();
        st->signalQuality = 0;
        st->networks.clear();
        st->profilesBySsid.clear();
    }
}

bool Wifi::available() const {
    std::lock_guard lk(d->st->stateMx);
    return d->st->available;
}

bool Wifi::connected() const {
    std::lock_guard lk(d->st->stateMx);
    return d->st->connected;
}

std::wstring Wifi::current_ssid() const {
    if (demo_on()) return L"Home Wi-Fi";
    std::lock_guard lk(d->st->stateMx);
    return d->st->currentSsid;
}

int Wifi::signal_quality() const {
    std::lock_guard lk(d->st->stateMx);
    return d->st->signalQuality;
}

void Wifi::scan_async() {
    auto& st = d->st;
    if (!st->alive.load(std::memory_order_acquire)) return;

    std::weak_ptr<WifiState> weak = st;
    ada::bg_run([weak] {
        auto s = weak.lock();
        if (!s || !s->alive.load(std::memory_order_acquire)) return;

        std::lock_guard apiLk(s->apiMx);
        if (!s->alive.load(std::memory_order_acquire) || !s->handle || !s->hasInterface) return;

        DWORD err = WlanScan(s->handle, &s->ifaceGuid, nullptr, nullptr, nullptr);
        if (err != ERROR_SUCCESS) {
            ADA_LOG(L"Wifi: WlanScan failed (%lu)", err);
        }
    });
}

std::vector<WifiNetwork> Wifi::networks() const {
    std::lock_guard lk(d->st->stateMx);
    return d->st->networks;
}

bool Wifi::connect(const std::wstring& ssid) {
    auto& st = d->st;
    if (!st->alive.load(std::memory_order_acquire) || ssid.empty()) return false;

    ProfileInfo prof;
    {
        std::lock_guard stLk(st->stateMx);
        auto it = st->profilesBySsid.find(ssid);
        if (it == st->profilesBySsid.end() || it->second.profileName.empty()) {
            return false;
        }
        prof = it->second;
    }

    std::lock_guard apiLk(st->apiMx);
    if (!st->alive.load(std::memory_order_acquire) || !st->handle || !st->hasInterface) {
        return false;
    }

    WLAN_CONNECTION_PARAMETERS params{};
    params.wlanConnectionMode = wlan_connection_mode_profile;
    params.strProfile = prof.profileName.c_str();
    params.pDot11Ssid = nullptr;
    params.pDesiredBssidList = nullptr;
    params.dot11BssType = prof.bssType;
    params.dwFlags = 0;

    DWORD err = WlanConnect(st->handle, &st->ifaceGuid, &params, nullptr);
    if (err != ERROR_SUCCESS) {
        ADA_LOG(L"Wifi: WlanConnect(%s) failed (%lu)", prof.profileName.c_str(), err);
        return false;
    }
    return true;
}

void Wifi::disconnect() {
    auto& st = d->st;
    if (!st->alive.load(std::memory_order_acquire)) return;

    std::weak_ptr<WifiState> weak = st;
    ada::bg_run([weak] {
        auto s = weak.lock();
        if (!s || !s->alive.load(std::memory_order_acquire)) return;

        std::lock_guard apiLk(s->apiMx);
        if (!s->alive.load(std::memory_order_acquire) || !s->handle || !s->hasInterface) return;

        DWORD err = WlanDisconnect(s->handle, &s->ifaceGuid, nullptr);
        if (err != ERROR_SUCCESS && err != ERROR_INVALID_STATE) {
            ADA_LOG(L"Wifi: WlanDisconnect failed (%lu)", err);
        }
    });
}

// -----------------------------------------------------------------------------
// Radios
// -----------------------------------------------------------------------------

struct Radios::Impl {
    std::shared_ptr<RadiosState> st;
    explicit Impl(Radios* owner) : st(std::make_shared<RadiosState>()) {
        st->owner = owner;
    }
};

Radios::Radios() : d(std::make_unique<Impl>(this)) {}

Radios::~Radios() {
    shutdown();
}

bool Radios::init() {
    auto& st = d->st;
    if (st->initialized.exchange(true, std::memory_order_acq_rel)) {
        return true;
    }

    st->owner = this;
    st->alive.store(true, std::memory_order_release);

    std::weak_ptr<RadiosState> weak = st;
    ada::bg_run([weak] {
        auto s = weak.lock();
        if (!s || !s->alive.load(std::memory_order_acquire)) return;

        try {
            auto access = WDR::Radio::RequestAccessAsync().get();
            if (access != WDR::RadioAccessStatus::Allowed) {
                ADA_LOG(L"Radios: RequestAccessAsync returned %d", static_cast<int>(access));
            }

            if (!s->alive.load(std::memory_order_acquire)) return;

            auto found = WDR::Radio::GetRadiosAsync().get();
            if (!s->alive.load(std::memory_order_acquire)) return;

            std::vector<RadioEntry> entries;
            if (found) {
                entries.reserve(found.Size());
                for (WDR::Radio const& r : found) {
                    if (!r) continue;
                    RadioEntry entry;
                    entry.radio = r;
                    entry.kind = r.Kind();
                    entry.state = r.State();
                    entry.revoker = r.StateChanged(
                        winrt::auto_revoke,
                        [weak](WDR::Radio const& sender, winrt::Windows::Foundation::IInspectable const&) {
                            auto stLocked = weak.lock();
                            if (!stLocked || !stLocked->alive.load(std::memory_order_acquire)) return;

                            WDR::RadioState newState = WDR::RadioState::Unknown;
                            try {
                                newState = sender.State();
                            } catch (winrt::hresult_error const& e) {
                                ADA_LOG(L"Radios: State() failed 0x%08X %s",
                                    static_cast<unsigned>(e.code().value), e.message().c_str());
                                return;
                            }

                            {
                                std::lock_guard lk(stLocked->mx);
                                for (auto& e : stLocked->radios) {
                                    if (e.radio == sender) {
                                        e.state = newState;
                                        break;
                                    }
                                }
                                if (newState == WDR::RadioState::On) {
                                    stLocked->airplaneActive = false;
                                }
                            }
                            stLocked->post_changed();
                        });
                    entries.push_back(std::move(entry));
                }
            }

            bool committed = false;
            {
                std::lock_guard lk(s->mx);
                if (s->alive.load(std::memory_order_acquire)) {
                    s->radios = std::move(entries);
                    committed = true;
                }
            }

            if (!committed) {
                for (auto& e : entries) {
                    e.revoker.revoke();
                }
                return;
            }

            s->post_changed();
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"Radios: init winrt error 0x%08X %s",
                static_cast<unsigned>(e.code().value), e.message().c_str());
        } catch (std::exception const& e) {
            ADA_LOG(L"Radios: init exception %S", e.what());
        }
    });

    return true;
}

void Radios::shutdown() {
    if (!d || !d->st) return;
    auto& st = d->st;
    if (!st->initialized.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    st->alive.store(false, std::memory_order_release);
    st->owner = nullptr;

    std::vector<RadioEntry> toRelease;
    {
        std::lock_guard lk(st->mx);
        toRelease.swap(st->radios);
        st->airplaneActive = false;
        st->hasRemembered = false;
    }

    // Revoke and release outside the mutex to prevent callback lock inversion.
    try {
        for (auto& e : toRelease) {
            e.revoker.revoke();
        }
        toRelease.clear();
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"Radios: shutdown winrt error 0x%08X %s",
            static_cast<unsigned>(e.code().value), e.message().c_str());
    } catch (...) {
    }
}

bool Radios::available(RadioKind k) const {
    const auto target = to_winrt_kind(k);
    std::lock_guard lk(d->st->mx);
    for (const auto& e : d->st->radios) {
        if (e.kind == target) return true;
    }
    return false;
}

bool Radios::is_on(RadioKind k) const {
    const auto target = to_winrt_kind(k);
    std::lock_guard lk(d->st->mx);
    for (const auto& e : d->st->radios) {
        if (e.kind == target && e.state == WDR::RadioState::On) {
            return true;
        }
    }
    return false;
}

void Radios::set_on(RadioKind k, bool on) {
    auto& st = d->st;
    if (!st->alive.load(std::memory_order_acquire)) return;

    const auto targetKind = to_winrt_kind(k);
    std::vector<WDR::Radio> targets;
    {
        std::lock_guard lk(st->mx);
        if (on) {
            st->airplaneActive = false;
        }
        for (const auto& e : st->radios) {
            if (e.kind == targetKind && e.radio) {
                targets.push_back(e.radio);
            }
        }
    }

    if (targets.empty()) return;

    std::weak_ptr<RadiosState> weak = st;
    ada::bg_run([weak, targets = std::move(targets), on] {
        auto s = weak.lock();
        if (!s || !s->alive.load(std::memory_order_acquire)) return;

        const auto desired = on ? WDR::RadioState::On : WDR::RadioState::Off;
        for (const auto& r : targets) {
            if (!s->alive.load(std::memory_order_acquire)) return;
            try {
                auto status = r.SetStateAsync(desired).get();
                if (status != WDR::RadioAccessStatus::Allowed) {
                    ADA_LOG(L"Radios: SetStateAsync returned %d", static_cast<int>(status));
                }
                const auto actual = r.State();
                {
                    std::lock_guard lk(s->mx);
                    for (auto& e : s->radios) {
                        if (e.radio == r) {
                            e.state = actual;
                            break;
                        }
                    }
                    if (actual == WDR::RadioState::On) {
                        s->airplaneActive = false;
                    }
                }
            } catch (winrt::hresult_error const& e) {
                ADA_LOG(L"Radios: SetStateAsync winrt error 0x%08X %s",
                    static_cast<unsigned>(e.code().value), e.message().c_str());
            } catch (std::exception const& e) {
                ADA_LOG(L"Radios: SetStateAsync exception %S", e.what());
            }
        }
        s->post_changed();
    });
}

bool Radios::airplane() const {
    std::lock_guard lk(d->st->mx);
    if (!d->st->airplaneActive || d->st->radios.empty()) {
        return false;
    }
    for (const auto& e : d->st->radios) {
        if (e.state == WDR::RadioState::On) {
            return false;
        }
    }
    return true;
}

void Radios::set_airplane(bool on) {
    auto& st = d->st;
    if (!st->alive.load(std::memory_order_acquire)) return;

    std::vector<WDR::Radio> targets;
    {
        std::lock_guard lk(st->mx);
        if (st->radios.empty()) return;

        if (on) {
            if (!st->airplaneActive) {
                bool anyOn = false;
                for (auto& e : st->radios) {
                    e.rememberedOn = (e.state == WDR::RadioState::On);
                    if (e.rememberedOn) anyOn = true;
                }
                st->hasRemembered = anyOn;
            }
            st->airplaneActive = true;
            for (const auto& e : st->radios) {
                if (e.radio) targets.push_back(e.radio);
            }
        } else {
            st->airplaneActive = false;
            const bool restoreSpecific = st->hasRemembered;
            for (auto& e : st->radios) {
                if (e.radio && (!restoreSpecific || e.rememberedOn)) {
                    targets.push_back(e.radio);
                }
                e.rememberedOn = false;
            }
            st->hasRemembered = false;
        }
    }

    if (targets.empty()) {
        st->post_changed();
        return;
    }

    const auto desired = on ? WDR::RadioState::Off : WDR::RadioState::On;
    std::weak_ptr<RadiosState> weak = st;
    ada::bg_run([weak, targets = std::move(targets), desired] {
        auto s = weak.lock();
        if (!s || !s->alive.load(std::memory_order_acquire)) return;

        for (const auto& r : targets) {
            if (!s->alive.load(std::memory_order_acquire)) return;
            try {
                auto status = r.SetStateAsync(desired).get();
                if (status != WDR::RadioAccessStatus::Allowed) {
                    ADA_LOG(L"Radios: airplane SetStateAsync returned %d", static_cast<int>(status));
                }
                const auto actual = r.State();
                {
                    std::lock_guard lk(s->mx);
                    for (auto& e : s->radios) {
                        if (e.radio == r) {
                            e.state = actual;
                            break;
                        }
                    }
                    if (actual == WDR::RadioState::On) {
                        s->airplaneActive = false;
                    }
                }
            } catch (winrt::hresult_error const& e) {
                ADA_LOG(L"Radios: airplane SetStateAsync winrt error 0x%08X %s",
                    static_cast<unsigned>(e.code().value), e.message().c_str());
            } catch (std::exception const& e) {
                ADA_LOG(L"Radios: airplane SetStateAsync exception %S", e.what());
            }
        }
        s->post_changed();
    });
}

} // namespace ada::sys
