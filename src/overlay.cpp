#include "overlay.h"
#include "radar.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

struct MonitorRect {
    RECT work;
    RECT full;
    HMONITOR handle;
};

BOOL CALLBACK monitorProc(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto* out = reinterpret_cast<std::vector<MonitorRect>*>(data);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info)) {
        out->push_back({ info.rcWork, info.rcMonitor, monitor });
    }
    return TRUE;
}

std::vector<MonitorRect> monitors() {
    std::vector<MonitorRect> out;
    EnumDisplayMonitors(nullptr, nullptr, monitorProc, reinterpret_cast<LPARAM>(&out));
    if (out.empty()) {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        out.push_back({ work, work, nullptr });
    }
    return out;
}

float dpiScaleFor(HWND hwnd) {
    UINT dpi = 96;
    if (hwnd) {
        dpi = GetDpiForWindow(hwnd);
    }
    if (dpi == 0) dpi = 96;
    return static_cast<float>(dpi) / 96.0f;
}

} // namespace

Overlay::~Overlay() {
    destroy();
}

bool Overlay::create(HINSTANCE instance, Settings* settings) {
    settings_ = settings;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Overlay::wndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SoundRadarOverlay";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE;
    if (settings && settings->clickThrough) exStyle |= WS_EX_TRANSPARENT;

    hwnd_ = CreateWindowExW(exStyle, L"SoundRadarOverlay", L"Valoradar", WS_POPUP,
                            0, 0, 200, 200, nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    // The warning window is optional; the radar still works if it fails.
    createAntiFlashWindow(instance);

    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    visible_ = true;
    if (settings) applySettings(*settings);
    return true;
}

bool Overlay::createAntiFlashWindow(HINSTANCE instance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Overlay::wndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SoundRadarAntiFlash";
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST |
                          WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    antiHwnd_ = CreateWindowExW(exStyle, L"SoundRadarAntiFlash", L"Valoradar Anti-Flash",
                                WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    return antiHwnd_ != nullptr;
}

void Overlay::destroy() {
    releaseAntiFlashSurface();
    if (antiHwnd_) {
        DestroyWindow(antiHwnd_);
        antiHwnd_ = nullptr;
    }
    releaseSurface();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    visible_ = false;
}

void Overlay::releaseSurface() {
    delete graphics_;
    graphics_ = nullptr;
    delete bitmap_;
    bitmap_ = nullptr;
    if (memDC_) {
        DeleteDC(memDC_);
        memDC_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    dibBits_ = nullptr;
    width_ = 0;
    height_ = 0;
}

void Overlay::recreateSurface(int width, int height) {
    releaseSurface();
    if (width <= 0 || height <= 0) return;

    bitmap_ = new Gdiplus::Bitmap(width, height, PixelFormat32bppPARGB);
    if (!bitmap_ || bitmap_->GetLastStatus() != Gdiplus::Ok) {
        releaseSurface();
        return;
    }
    graphics_ = new Gdiplus::Graphics(bitmap_);
    graphics_->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics_->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics_->SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    graphics_->SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    dib_ = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
    if (!dib_) {
        releaseSurface();
        return;
    }
    memDC_ = CreateCompatibleDC(nullptr);
    if (!memDC_) {
        releaseSurface();
        return;
    }
    SelectObject(memDC_, dib_);
    width_ = width;
    height_ = height;
}

void Overlay::releaseAntiFlashSurface() {
    delete antiGraphics_;
    antiGraphics_ = nullptr;
    delete antiBitmap_;
    antiBitmap_ = nullptr;
    if (antiDC_) {
        DeleteDC(antiDC_);
        antiDC_ = nullptr;
    }
    if (antiDib_) {
        DeleteObject(antiDib_);
        antiDib_ = nullptr;
    }
    antiBits_ = nullptr;
    antiW_ = 0;
    antiH_ = 0;
    antiVisible_ = false;
}

void Overlay::recreateAntiFlashSurface(int width, int height) {
    releaseAntiFlashSurface();
    if (width <= 0 || height <= 0) return;

    antiBitmap_ = new Gdiplus::Bitmap(width, height, PixelFormat32bppPARGB);
    if (!antiBitmap_ || antiBitmap_->GetLastStatus() != Gdiplus::Ok) {
        releaseAntiFlashSurface();
        return;
    }
    antiGraphics_ = new Gdiplus::Graphics(antiBitmap_);
    antiGraphics_->SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    antiGraphics_->SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    antiGraphics_->SetCompositingMode(Gdiplus::CompositingModeSourceOver);
    antiGraphics_->SetCompositingQuality(Gdiplus::CompositingQualityHighQuality);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    antiDib_ = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &antiBits_, nullptr, 0);
    if (!antiDib_) {
        releaseAntiFlashSurface();
        return;
    }
    antiDC_ = CreateCompatibleDC(nullptr);
    if (!antiDC_) {
        releaseAntiFlashSurface();
        return;
    }
    SelectObject(antiDC_, antiDib_);
    antiW_ = width;
    antiH_ = height;
}

void Overlay::updateAntiFlash(const AntiFlashState& state, const Settings& settings, double now) {
    if (!antiHwnd_) return;

    // The analyzer only raises state for enabled warnings (or the explicit
    // test trigger), so the state itself is the source of truth here.
    const bool show = state.active &&
                      now >= state.start && now <= state.until &&
                      (settings.antiFlashBanner || settings.antiFlashEdge);
    if (!show) {
        if (antiVisible_) {
            ShowWindow(antiHwnd_, SW_HIDE);
            antiVisible_ = false;
        }
        return;
    }

    auto list = monitors();
    const int index = std::clamp(settings.monitor, 0, static_cast<int>(list.size()) - 1);
    const RECT& full = list[static_cast<size_t>(index)].full;
    const int w = static_cast<int>(full.right - full.left);
    const int h = static_cast<int>(full.bottom - full.top);
    if (w <= 0 || h <= 0) return;
    if (w != antiW_ || h != antiH_ || !antiBitmap_ || !antiGraphics_ || !antiDC_) {
        recreateAntiFlashSurface(w, h);
    }
    if (!antiBitmap_ || !antiGraphics_ || !antiDC_) return;

    antiGraphics_->Clear(Gdiplus::Color(0, 0, 0, 0));
    radar::drawAntiFlashGdiplus(*antiGraphics_, w, h, state, settings, now);

    Gdiplus::BitmapData data{};
    Gdiplus::Rect rect(0, 0, w, h);
    if (antiBitmap_->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok) {
        return;
    }
    for (int y = 0; y < h; ++y) {
        const auto* src = static_cast<const uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride;
        auto* dst = static_cast<uint8_t*>(antiBits_) + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        std::memcpy(dst, src, static_cast<size_t>(w) * 4);
    }
    antiBitmap_->UnlockBits(&data);

    POINT dstPoint{ full.left, full.top };
    SIZE size{ w, h };
    POINT srcPoint{ 0, 0 };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(antiHwnd_, screen, &dstPoint, &size, antiDC_, &srcPoint, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);

    if (!antiVisible_) {
        SetWindowPos(antiHwnd_, HWND_TOPMOST, full.left, full.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        antiVisible_ = true;
    }
}

void Overlay::positionWindow(const Settings& settings, int width, int height) {
    auto list = monitors();
    int index = std::clamp(settings.monitor, 0, static_cast<int>(list.size()) - 1);
    const MonitorRect& m = list[static_cast<size_t>(index)];

    int x = 0;
    int y = 0;
    switch (settings.corner) {
        case 0:
            x = m.work.left + settings.offsetX;
            y = m.work.top + settings.offsetY;
            break;
        case 1:
            x = m.work.right - width - settings.offsetX;
            y = m.work.top + settings.offsetY;
            break;
        case 2:
            x = m.work.left + settings.offsetX;
            y = m.work.bottom - height - settings.offsetY;
            break;
        case 4:
            x = settings.customX;
            y = settings.customY;
            break;
        case 5:
            // Centered on the monitor so the arcs surround the game crosshair.
            x = static_cast<int>((m.full.left + m.full.right) / 2) - width / 2 + settings.offsetX;
            y = static_cast<int>((m.full.top + m.full.bottom) / 2) - height / 2 + settings.offsetY;
            break;
        default:
            x = m.work.right - width - settings.offsetX;
            y = m.work.bottom - height - settings.offsetY;
            break;
    }

    // Keep the window reachable even after a monitor change. Custom positions
    // may live on any monitor, so they are clamped to the virtual desktop.
    if (settings.corner == 4) {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        x = std::clamp(x, vx - width + 64, vx + vw - 64);
        y = std::clamp(y, vy - height + 64, vy + vh - 64);
    } else {
        x = std::clamp(x, static_cast<int>(m.full.left) - width + 64, static_cast<int>(m.full.right) - 64);
        y = std::clamp(y, static_cast<int>(m.full.top) - height + 64, static_cast<int>(m.full.bottom) - 64);
    }

    SetWindowPos(hwnd_, settings.overlayEnabled ? HWND_TOPMOST : HWND_NOTOPMOST,
                 x, y, width, height, SWP_NOACTIVATE | (settings.overlayEnabled ? SWP_SHOWWINDOW : 0));
}

void Overlay::applySettings(const Settings& settings) {
    if (!hwnd_) return;

    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (settings.clickThrough) {
        ex |= WS_EX_TRANSPARENT;
    } else {
        ex &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    }
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);

    float scale = dpiScaleFor(hwnd_);
    int size = std::max(80, static_cast<int>(std::lround((settings.radarSize + 16.0f) * scale)));
    if (size != width_ || size != height_) {
        recreateSurface(size, size);
    }
    if (!dib_ || !bitmap_) return;

    if (settings.overlayEnabled) {
        if (!visible_) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
        positionWindow(settings, size, size);
    } else {
        ShowWindow(hwnd_, SW_HIDE);
        visible_ = false;
    }
}

void Overlay::setVisible(bool visible) {
    if (!hwnd_) return;
    visible_ = visible;
    ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void Overlay::update(const RadarSnapshot& snapshot, const Settings& settings, double now) {
    updateAntiFlash(snapshot.antiFlash, settings, now);

    if (!hwnd_ || !visible_ || !graphics_ || !bitmap_ || !dib_ || !memDC_) return;
    if (width_ <= 0 || height_ <= 0) return;

    graphics_->Clear(Gdiplus::Color(0, 0, 0, 0));
    float scale = dpiScaleFor(hwnd_);
    float radius = (static_cast<float>(width_) - 8.0f * scale) * 0.5f;
    float cx = static_cast<float>(width_) * 0.5f;
    float cy = static_cast<float>(height_) * 0.5f;
    radar::drawGdiplus(*graphics_, cx, cy, radius, snapshot, settings, now);

    Gdiplus::BitmapData data{};
    Gdiplus::Rect rect(0, 0, width_, height_);
    if (bitmap_->LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok) {
        return;
    }
    for (int y = 0; y < height_; ++y) {
        const auto* src = static_cast<const uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride;
        auto* dst = static_cast<uint8_t*>(dibBits_) + static_cast<size_t>(y) * width_ * 4;
        std::memcpy(dst, src, static_cast<size_t>(width_) * 4);
    }
    bitmap_->UnlockBits(&data);

    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    POINT dstPoint{ wr.left, wr.top };
    SIZE size{ width_, height_ };
    POINT srcPoint{ 0, 0 };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(hwnd_, screen, &dstPoint, &size, memDC_, &srcPoint, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK Overlay::wndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    Overlay* self = reinterpret_cast<Overlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_NCHITTEST:
            if (!self || !self->settings_ || self->settings_->clickThrough) return HTTRANSPARENT;
            return HTCAPTION;
        case WM_NCLBUTTONDBLCLK:
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_EXITSIZEMOVE:
            if (self && self->settings_) {
                RECT r{};
                GetWindowRect(hwnd, &r);
                self->settings_->corner = 4;
                self->settings_->customX = r.left;
                self->settings_->customY = r.top;
                HMONITOR current = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
                auto list = monitors();
                for (size_t i = 0; i < list.size(); ++i) {
                    if (list[i].handle == current) {
                        self->settings_->monitor = static_cast<int>(i);
                        break;
                    }
                }
            }
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}
