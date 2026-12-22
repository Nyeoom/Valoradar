#pragma once

#include "common.h"

#include <windows.h>
#include <propidl.h>
#include <gdiplus.h>

class Overlay {
public:
    Overlay() = default;
    ~Overlay();

    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool create(HINSTANCE instance, Settings* settings);
    void destroy();

    void applySettings(const Settings& settings);
    // Renders the radar overlay (when enabled) and the full-monitor anti-flash
    // warning (when a warning is active). Safe to call with either feature off.
    void update(const RadarSnapshot& snapshot, const Settings& settings, double now);

    void setVisible(bool visible);
    bool visible() const { return visible_; }
    HWND hwnd() const { return hwnd_; }

private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    void recreateSurface(int width, int height);
    void releaseSurface();
    void positionWindow(const Settings& settings, int width, int height);

    bool createAntiFlashWindow(HINSTANCE instance);
    void destroyAntiFlashWindow();
    void recreateAntiFlashSurface(int width, int height);
    void releaseAntiFlashSurface();
    void updateAntiFlash(const AntiFlashState& state, const Settings& settings, double now);

    HWND hwnd_ = nullptr;
    Settings* settings_ = nullptr;

    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* dibBits_ = nullptr;
    Gdiplus::Bitmap* bitmap_ = nullptr;
    Gdiplus::Graphics* graphics_ = nullptr;

    int width_ = 0;
    int height_ = 0;
    bool visible_ = false;

    // Separate click-through layered window covering the selected monitor.
    HWND antiHwnd_ = nullptr;
    HDC antiDC_ = nullptr;
    HBITMAP antiDib_ = nullptr;
    void* antiBits_ = nullptr;
    Gdiplus::Bitmap* antiBitmap_ = nullptr;
    Gdiplus::Graphics* antiGraphics_ = nullptr;
    int antiW_ = 0;
    int antiH_ = 0;
    bool antiVisible_ = false;
};
