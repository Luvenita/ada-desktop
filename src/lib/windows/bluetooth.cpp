#include "pch.h"
#include "lib/windows/bluetooth.h"
#include "lib/runtime/dispatch.h"
#include "lib/runtime/log.h"

#include <cwchar>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Enumeration.h>

#pragma comment(lib, "shell32.lib")

namespace ada::sys {
namespace {

namespace WDB = winrt::Windows::Devices::Bluetooth;
namespace WDE = winrt::Windows::Devices::Enumeration;
namespace WF  = winrt::Windows::Foundation;
namespace WFC = winrt::Windows::Foundation::Collections;

constexpr wchar_t kPropIsConnected[] = L"System.Devices.Aep.IsConnected";

std::optional<bool> read_connected_prop(
    WFC::IMapView<winrt::hstring, WF::IInspectable> const& props) {
    if (!props) return std::nullopt;
    auto val = props.TryLookup(kPropIsConnected);
    if (!val) return std::nullopt;
    if (auto ref = val.try_as<WF::IReference<bool>>()) {
        return ref.Value();
    }
    return std::nullopt;
}

BtKind map_classic_major_class(WDB::BluetoothMajorClass major) {
    switch (major) {
    case WDB::BluetoothMajorClass::AudioVideo: return BtKind::Audio;
    case WDB::BluetoothMajorClass::Phone:      return BtKind::Phone;
    case WDB::BluetoothMajorClass::Peripheral: return BtKind::Input;
    case WDB::BluetoothMajorClass::Computer:   return BtKind::Computer;
    case WDB::BluetoothMajorClass::Wearable:   return BtKind::Wearable;
    default:                                   return BtKind::Other;
    }
}

BtKind map_le_appearance_category(uint16_t cat) {
    if (cat == WDB::BluetoothLEAppearanceCategories::Phone()) {
        return BtKind::Phone;
    }
    if (cat == WDB::BluetoothLEAppearanceCategories::Computer()) {
        return BtKind::Computer;
    }
    if (cat == WDB::BluetoothLEAppearanceCategories::HumanInterfaceDevice() ||
        cat == WDB::BluetoothLEAppearanceCategories::RemoteControl()) {
        return BtKind::Input;
    }
    if (cat == WDB::BluetoothLEAppearanceCategories::Watch() ||
        cat == WDB::BluetoothLEAppearanceCategories::EyeGlasses() ||
        cat == WDB::BluetoothLEAppearanceCategories::HeartRate()) {
        return BtKind::Wearable;
    }
    // Bluetooth SIG Assigned Numbers appearance categories for audio devices:
    // 10 = MediaPlayer, 33 = Audio Sink, 34 = Audio Source,
    // 37 = Wearable Audio Device (Earbud/Headset/Headphones), 38 = Hearing Aid.
    if (cat == WDB::BluetoothLEAppearanceCategories::MediaPlayer() ||
        cat == 33 || cat == 34 || cat == 37 || cat == 38) {
        return BtKind::Audio;
    }
    return BtKind::Other;
}

BtKind query_bt_kind_bg(const std::wstring& id, bool isLe) {
    try {
        if (!isLe) {
            auto dev = WDB::BluetoothDevice::FromIdAsync(winrt::hstring(id)).get();
            if (!dev) return BtKind::Other;
            BtKind kind = BtKind::Other;
            if (auto cod = dev.ClassOfDevice()) {
                kind = map_classic_major_class(cod.MajorClass());
            }
            dev.Close();
            return kind;
        } else {
            auto dev = WDB::BluetoothLEDevice::FromIdAsync(winrt::hstring(id)).get();
            if (!dev) return BtKind::Other;
            BtKind kind = BtKind::Other;
            if (auto app = dev.Appearance()) {
                kind = map_le_appearance_category(app.Category());
            }
            dev.Close();
            return kind;
        }
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"Bluetooth: kind lookup failed for %s (0x%08X %s)",
            id.c_str(), static_cast<unsigned>(e.code().value), e.message().c_str());
    } catch (std::exception const& e) {
        ADA_LOG(L"Bluetooth: kind lookup exception %S", e.what());
    }
    return BtKind::Other;
}

struct WatcherSlot {
    WDE::DeviceWatcher watcher{ nullptr };
    WDE::DeviceWatcher::Added_revoker added;
    WDE::DeviceWatcher::Updated_revoker updated;
    WDE::DeviceWatcher::Removed_revoker removed;
    WDE::DeviceWatcher::EnumerationCompleted_revoker enumCompleted;
    WDE::DeviceWatcher::Stopped_revoker stopped;

    void stop_and_revoke() {
        try {
            added.revoke();
            updated.revoke();
            removed.revoke();
            enumCompleted.revoke();
            stopped.revoke();

            if (watcher) {
                auto status = watcher.Status();
                if (status == WDE::DeviceWatcherStatus::Started ||
                    status == WDE::DeviceWatcherStatus::EnumerationCompleted) {
                    watcher.Stop();
                }
                watcher = nullptr;
            }
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"Bluetooth: watcher stop error 0x%08X %s",
                static_cast<unsigned>(e.code().value), e.message().c_str());
            watcher = nullptr;
        } catch (...) {
            watcher = nullptr;
        }
    }
};

struct DeviceEntry {
    BtDevice device;
    bool isLe = false;
    bool kindQueued = false;
};

struct BtState : std::enable_shared_from_this<BtState> {
    Bluetooth* owner = nullptr; // Accessed only on UI thread while alive == true.

    std::atomic<bool> initialized{ false };
    std::atomic<bool> alive{ false };
    std::atomic<bool> notifyPending{ false };
    std::atomic<bool> classicDone{ true };
    std::atomic<bool> leDone{ true };

    mutable std::mutex mx;
    std::unordered_map<std::wstring, DeviceEntry> devices;
    WatcherSlot classicWatcher;
    WatcherSlot leWatcher;

    void post_changed() {
        if (!alive.load(std::memory_order_acquire)) return;
        if (notifyPending.exchange(true, std::memory_order_acq_rel)) return;

        std::weak_ptr<BtState> weak = weak_from_this();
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

    void on_added(WDE::DeviceInformation const& info, bool isLe) {
        if (!alive.load(std::memory_order_acquire) || !info) return;

        std::wstring id(info.Id());
        if (id.empty()) return;
        std::wstring name(info.Name());
        const bool conn = read_connected_prop(info.Properties()).value_or(false);

        bool shouldResolveKind = false;
        {
            std::lock_guard lk(mx);
            if (!alive.load(std::memory_order_acquire)) return;
            auto& entry = devices[id];
            entry.device.id = id;
            entry.device.name = std::move(name);
            entry.device.connected = conn;
            entry.isLe = isLe;
            if (!entry.kindQueued) {
                entry.kindQueued = true;
                shouldResolveKind = true;
            }
        }

        post_changed();

        if (shouldResolveKind) {
            std::weak_ptr<BtState> weak = weak_from_this();
            ada::bg_run([weak, id = std::move(id), isLe] {
                auto s = weak.lock();
                if (!s || !s->alive.load(std::memory_order_acquire)) return;

                const BtKind kind = query_bt_kind_bg(id, isLe);
                if (!s->alive.load(std::memory_order_acquire)) return;

                bool changed = false;
                {
                    std::lock_guard lk(s->mx);
                    auto it = s->devices.find(id);
                    if (it != s->devices.end() && it->second.device.kind != kind) {
                        it->second.device.kind = kind;
                        changed = true;
                    }
                }
                if (changed) {
                    s->post_changed();
                }
            });
        }
    }

    void on_updated(WDE::DeviceInformationUpdate const& upd) {
        if (!alive.load(std::memory_order_acquire) || !upd) return;

        std::wstring id(upd.Id());
        if (id.empty()) return;
        const auto connOpt = read_connected_prop(upd.Properties());
        if (!connOpt.has_value()) return;

        bool changed = false;
        {
            std::lock_guard lk(mx);
            auto it = devices.find(id);
            if (it != devices.end() && it->second.device.connected != *connOpt) {
                it->second.device.connected = *connOpt;
                changed = true;
            }
        }
        if (changed) {
            post_changed();
        }
    }

    void on_removed(WDE::DeviceInformationUpdate const& upd) {
        if (!alive.load(std::memory_order_acquire) || !upd) return;

        std::wstring id(upd.Id());
        if (id.empty()) return;

        bool removedAny = false;
        {
            std::lock_guard lk(mx);
            removedAny = (devices.erase(id) > 0);
        }
        if (removedAny) {
            post_changed();
        }
    }

    void on_enum_done(bool isLe) {
        if (!alive.load(std::memory_order_acquire)) return;
        if (isLe) {
            leDone.store(true, std::memory_order_release);
        } else {
            classicDone.store(true, std::memory_order_release);
        }
        post_changed();
    }

    bool start_watcher(WatcherSlot& slot, winrt::hstring const& selector, bool isLe) {
        try {
            const std::vector<winrt::hstring> props{ winrt::hstring(kPropIsConnected) };
            slot.watcher = WDE::DeviceInformation::CreateWatcher(
                selector,
                props,
                WDE::DeviceInformationKind::AssociationEndpoint);

            std::weak_ptr<BtState> weak = weak_from_this();

            slot.added = slot.watcher.Added(
                winrt::auto_revoke,
                [weak, isLe](WDE::DeviceWatcher const&, WDE::DeviceInformation const& info) {
                    if (auto s = weak.lock()) s->on_added(info, isLe);
                });

            slot.updated = slot.watcher.Updated(
                winrt::auto_revoke,
                [weak](WDE::DeviceWatcher const&, WDE::DeviceInformationUpdate const& upd) {
                    if (auto s = weak.lock()) s->on_updated(upd);
                });

            slot.removed = slot.watcher.Removed(
                winrt::auto_revoke,
                [weak](WDE::DeviceWatcher const&, WDE::DeviceInformationUpdate const& upd) {
                    if (auto s = weak.lock()) s->on_removed(upd);
                });

            slot.enumCompleted = slot.watcher.EnumerationCompleted(
                winrt::auto_revoke,
                [weak, isLe](WDE::DeviceWatcher const&, WF::IInspectable const&) {
                    if (auto s = weak.lock()) s->on_enum_done(isLe);
                });

            slot.stopped = slot.watcher.Stopped(
                winrt::auto_revoke,
                [weak, isLe](WDE::DeviceWatcher const&, WF::IInspectable const&) {
                    if (auto s = weak.lock()) s->on_enum_done(isLe);
                });

            slot.watcher.Start();
            return true;
        } catch (winrt::hresult_error const& e) {
            ADA_LOG(L"Bluetooth: start_watcher(%s) winrt error 0x%08X %s",
                isLe ? L"LE" : L"Classic",
                static_cast<unsigned>(e.code().value),
                e.message().c_str());
            slot.stop_and_revoke();
            return false;
        } catch (std::exception const& e) {
            ADA_LOG(L"Bluetooth: start_watcher(%s) exception %S",
                isLe ? L"LE" : L"Classic", e.what());
            slot.stop_and_revoke();
            return false;
        }
    }
};

} // namespace

struct Bluetooth::Impl {
    std::shared_ptr<BtState> st;
    explicit Impl(Bluetooth* owner) : st(std::make_shared<BtState>()) {
        st->owner = owner;
    }
};

Bluetooth::Bluetooth() : d(std::make_unique<Impl>(this)) {}

Bluetooth::~Bluetooth() {
    shutdown();
}

bool Bluetooth::init() {
    auto& st = d->st;
    if (st->initialized.exchange(true, std::memory_order_acq_rel)) {
        return true;
    }

    st->owner = this;
    st->alive.store(true, std::memory_order_release);
    st->classicDone.store(false, std::memory_order_release);
    st->leDone.store(false, std::memory_order_release);

    WatcherSlot classicSlot;
    WatcherSlot leSlot;

    bool classicOk = false;
    bool leOk = false;

    try {
        classicOk = st->start_watcher(
            classicSlot,
            WDB::BluetoothDevice::GetDeviceSelectorFromPairingState(true),
            false);
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"Bluetooth: classic selector error 0x%08X %s",
            static_cast<unsigned>(e.code().value), e.message().c_str());
    }

    try {
        leOk = st->start_watcher(
            leSlot,
            WDB::BluetoothLEDevice::GetDeviceSelectorFromPairingState(true),
            true);
    } catch (winrt::hresult_error const& e) {
        ADA_LOG(L"Bluetooth: LE selector error 0x%08X %s",
            static_cast<unsigned>(e.code().value), e.message().c_str());
    }

    if (!classicOk) st->classicDone.store(true, std::memory_order_release);
    if (!leOk)      st->leDone.store(true, std::memory_order_release);

    if (!classicOk && !leOk) {
        st->alive.store(false, std::memory_order_release);
        st->initialized.store(false, std::memory_order_release);
        return false;
    }

    {
        std::lock_guard lk(st->mx);
        st->classicWatcher = std::move(classicSlot);
        st->leWatcher = std::move(leSlot);
    }
    return true;
}

void Bluetooth::shutdown() {
    if (!d || !d->st) return;
    auto& st = d->st;
    if (!st->initialized.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

    st->alive.store(false, std::memory_order_release);
    st->owner = nullptr;

    WatcherSlot classicSlot;
    WatcherSlot leSlot;
    {
        std::lock_guard lk(st->mx);
        classicSlot = std::move(st->classicWatcher);
        leSlot = std::move(st->leWatcher);
        st->devices.clear();
    }

    classicSlot.stop_and_revoke();
    leSlot.stop_and_revoke();

    st->classicDone.store(true, std::memory_order_release);
    st->leDone.store(true, std::memory_order_release);
}

bool Bluetooth::loading() const {
    auto& st = d->st;
    if (!st->initialized.load(std::memory_order_acquire)) return false;
    return !(st->classicDone.load(std::memory_order_acquire) &&
             st->leDone.load(std::memory_order_acquire));
}

std::vector<BtDevice> Bluetooth::devices() const {
    std::vector<BtDevice> out;
    {
        std::lock_guard lk(d->st->mx);
        out.reserve(d->st->devices.size());
        for (const auto& kv : d->st->devices) {
            out.push_back(kv.second.device);
        }
    }

    std::sort(out.begin(), out.end(), [](const BtDevice& a, const BtDevice& b) {
        if (a.connected != b.connected) return a.connected > b.connected;
        const int cmp = _wcsicmp(a.name.c_str(), b.name.c_str());
        if (cmp != 0) return cmp < 0;
        return a.id < b.id;
    });

    return out;
}

void Bluetooth::open_settings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace ada::sys
