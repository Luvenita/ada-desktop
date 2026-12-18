#pragma once
// Display brightness: internal panel via WMI (root\wmi WmiMonitorBrightness),
// external monitors via DDC/CI (dxva2 high-level monitor API).
#include <memory>

namespace ada::sys {

class Brightness {
public:
    Brightness();
    ~Brightness();
    bool init();              // may be called on UI thread; heavy work is done on a worker
    void shutdown();
    bool available() const;
    int get() const;          // 0..100 (cached; refreshed in background)
    // Non-blocking. Coalesces rapid calls (slider drags): only the latest value is applied,
    // at most ~30 times per second, on a dedicated worker thread.
    void set(int percent);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace ada::sys
