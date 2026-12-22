#include "app.h"
#include "config.h"
#include "ui.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include <d3d11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <windows.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
IDXGISwapChain* g_swapChain = nullptr;
ID3D11RenderTargetView* g_renderTarget = nullptr;
UINT g_resizeW = 0;
UINT g_resizeH = 0;
bool g_deviceLost = false;

double steadyNow() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

void createRenderTarget() {
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(g_swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer) {
        g_device->CreateRenderTargetView(backBuffer, nullptr, &g_renderTarget);
        backBuffer->Release();
    }
}

void cleanupRenderTarget() {
    if (g_context) g_context->OMSetRenderTargets(0, nullptr, nullptr);
    if (g_renderTarget) {
        g_renderTarget->Release();
        g_renderTarget = nullptr;
    }
}

void cleanupDevice() {
    cleanupRenderTarget();
    if (g_swapChain) { g_swapChain->Release(); g_swapChain = nullptr; }
    if (g_context) { g_context->Release(); g_context = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

bool createDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
        &sd, &g_swapChain, &g_device, &obtained, &g_context);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
            &sd, &g_swapChain, &g_device, &obtained, &g_context);
    }
    if (FAILED(hr)) return false;
    createRenderTarget();
    return g_renderTarget != nullptr;
}

LRESULT WINAPI mainWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return 1;

    switch (msg) {
        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                g_resizeW = 0;
                g_resizeH = 0;
            } else {
                g_resizeW = LOWORD(lparam);
                g_resizeH = HIWORD(lparam);
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wparam & 0xfff0) == SC_KEYMENU) return 0;
            break;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
            info->ptMinTrackSize.x = 1040;
            info->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void handleHotkey(App& app, int id) {
    switch (id) {
        case 1:
            app.settings.overlayEnabled = !app.settings.overlayEnabled;
            app.statusMessage = app.settings.overlayEnabled ? "Overlay shown." : "Overlay hidden.";
            break;
        case 2:
            app.settings.clickThrough = !app.settings.clickThrough;
            app.statusMessage = app.settings.clickThrough ? "Overlay click-through on." : "Overlay draggable.";
            break;
        case 3:
            app.settings.demo = !app.settings.demo;
            app.statusMessage = app.settings.demo ? "Demo mode on." : "Demo mode off.";
            break;
        case 4:
            ShowWindow(app.mainHwnd, SW_RESTORE);
            SetForegroundWindow(app.mainHwnd);
            break;
        case 5:
            app.analyzer.testAntiFlash(app.now, 0.0f);
            app.statusMessage = "Anti-flash warning test fired (front).";
            break;
        default:
            break;
    }
}

// Draws the radar glyph at runtime so the executable needs no resource file.
HICON createRadarIcon(int size) {
    Gdiplus::Bitmap bmp(size, size, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        const float s = static_cast<float>(size);
        const float cx = s * 0.5f;
        const float cy = s * 0.5f;
        const float r = s * 0.5f - 1.5f;

        Gdiplus::SolidBrush bg(Gdiplus::Color(255, 15, 18, 26));
        g.FillEllipse(&bg, cx - r, cy - r, r * 2.0f, r * 2.0f);
        Gdiplus::Pen ring(Gdiplus::Color(255, 214, 226, 255), std::max(1.2f, s * 0.045f));
        g.DrawEllipse(&ring, cx - r, cy - r, r * 2.0f, r * 2.0f);
        Gdiplus::Pen ring2(Gdiplus::Color(130, 214, 226, 255), 1.0f);
        g.DrawEllipse(&ring2, cx - r * 0.52f, cy - r * 0.52f, r * 1.04f, r * 1.04f);

        Gdiplus::Pen sweep(Gdiplus::Color(255, 255, 71, 87), std::max(1.4f, s * 0.06f));
        g.DrawLine(&sweep, cx, cy, cx + r * 0.74f, cy - r * 0.74f);
        Gdiplus::SolidBrush blip(Gdiplus::Color(255, 255, 71, 87));
        const float br = std::max(1.5f, s * 0.09f);
        g.FillEllipse(&blip, cx + r * 0.48f - br, cy - r * 0.30f - br, br * 2.0f, br * 2.0f);

        Gdiplus::SolidBrush arrow(Gdiplus::Color(255, 238, 242, 252));
        Gdiplus::PointF tri[3] = {
            Gdiplus::PointF(cx, cy - r * 0.34f),
            Gdiplus::PointF(cx - r * 0.28f, cy + r * 0.24f),
            Gdiplus::PointF(cx + r * 0.28f, cy + r * 0.24f)
        };
        g.FillPolygon(&arrow, tri, 3);
    }

    Gdiplus::Rect rect(0, 0, size, size);
    Gdiplus::BitmapData data{};
    if (bmp.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &data) != Gdiplus::Ok) {
        return nullptr;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = size;
    bmi.bmiHeader.biHeight = -size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (color && bits) {
        for (int y = 0; y < size; ++y) {
            std::memcpy(static_cast<uint8_t*>(bits) + static_cast<size_t>(y) * size * 4,
                        static_cast<const uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride,
                        static_cast<size_t>(size) * 4);
        }
    }
    bmp.UnlockBits(&data);
    ReleaseDC(nullptr, screen);

    HICON icon = nullptr;
    if (color) {
        HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
        ICONINFO info{};
        info.fIcon = TRUE;
        info.hbmColor = color;
        info.hbmMask = mask;
        icon = CreateIconIndirect(&info);
        if (mask) DeleteObject(mask);
        DeleteObject(color);
    }
    return icon;
}

void registerHotkey(HWND hwnd, int id, UINT vk, const char* name, std::string& failures) {
    if (!RegisterHotKey(hwnd, id, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, vk)) {
        if (!failures.empty()) failures += ", ";
        failures += name;
    }
}

} // namespace

bool appStartCapture(App& app) {
    std::string error;
    app.statusMessage.clear();
    if (!app.capture.start(app.settings.deviceId, error)) {
        app.statusError = error;
        return false;
    }
    app.analyzer.configure(app.capture.sampleRate(), app.capture.channels(), app.capture.channelMask());
    app.statusError.clear();
    app.statusMessage = "Capturing: " + app.capture.deviceName();
    return true;
}

void appStopCapture(App& app) {
    app.capture.stop();
    app.analyzer.configure(48000, 2, 0);
    app.statusMessage = "Capture stopped.";
    app.statusError.clear();
}

void appRefreshDevices(App& app) {
    std::string previous = app.settings.deviceId;
    app.devices = AudioCapture::enumerate();
    bool stillPresent = false;
    for (const auto& d : app.devices) {
        if (d.id == previous) stillPresent = true;
    }
    if (!stillPresent) app.settings.deviceId.clear();
    app.statusMessage = "Devices refreshed.";
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    ImGui_ImplWin32_EnableDpiAwareness();

    Gdiplus::GdiplusStartupInput gdipInput;
    ULONG_PTR gdipToken = 0;
    if (Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr) != Gdiplus::Ok) {
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = mainWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SoundRadarMain";
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    float scale = dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
    scale = std::clamp(scale, 1.0f, 2.5f);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int workW = work.right - work.left;
    int workH = work.bottom - work.top;
    int winW = std::min(static_cast<int>(1440.0f * scale), static_cast<int>(workW * 0.94f));
    int winH = std::min(static_cast<int>(920.0f * scale), static_cast<int>(workH * 0.94f));
    int winX = work.left + (workW - winW) / 2;
    int winY = work.top + (workH - winH) / 2;

    HWND hwnd = CreateWindowExW(0, L"SoundRadarMain", L"Valoradar", WS_OVERLAPPEDWINDOW,
                                winX, winY, winW, winH, nullptr, nullptr, instance, nullptr);
    if (!hwnd) {
        Gdiplus::GdiplusShutdown(gdipToken);
        return 1;
    }

    // Dark title bar on Windows 10 2004+ / Windows 11 (attribute 20, older builds used 19).
    BOOL darkTitle = TRUE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &darkTitle, sizeof(darkTitle)))) {
        DwmSetWindowAttribute(hwnd, 19, &darkTitle, sizeof(darkTitle));
    }
    HICON iconBig = createRadarIcon(32);
    HICON iconSmall = createRadarIcon(16);
    if (iconBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(iconBig));
    if (iconSmall) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(iconSmall));

    if (!createDevice(hwnd)) {
        DestroyWindow(hwnd);
        Gdiplus::GdiplusShutdown(gdipToken);
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    ui::applyTheme(scale);
    ui::initFonts(scale);
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    App app;
    app.instance = instance;
    app.mainHwnd = hwnd;
    app.uiScale = scale;
    app.devices = AudioCapture::enumerate();
    app.analyzer.configure(48000, 2, 0);

    bool hadSettings = config::load(app.settings, config::settingsPath());
    app.presets = config::listPresets();
    app.presetDirty = false;

    if (app.devices.empty()) {
        app.statusError = "No audio render devices were found.";
    } else if (app.settings.autoStart) {
        appStartCapture(app);
    }
    if (hadSettings && app.statusError.empty()) {
        app.statusMessage = "Settings loaded and capture started.";
    }

    if (!app.overlay.create(instance, &app.settings)) {
        app.statusError = "Overlay window could not be created.";
    }

    std::string hotkeyFailures;
    registerHotkey(hwnd, 1, 'R', "Ctrl+Alt+R", hotkeyFailures);
    registerHotkey(hwnd, 2, 'C', "Ctrl+Alt+C", hotkeyFailures);
    registerHotkey(hwnd, 3, 'D', "Ctrl+Alt+D", hotkeyFailures);
    registerHotkey(hwnd, 4, 'O', "Ctrl+Alt+O", hotkeyFailures);
    registerHotkey(hwnd, 5, 'F', "Ctrl+Alt+F", hotkeyFailures);
    if (!hotkeyFailures.empty()) {
        app.statusError = "Hotkeys already in use: " + hotkeyFailures;
    }

    // Overlay settings are pushed to the layered window only when they change,
    // so the per-frame UI loop never fights a user drag.
    bool lastEnabled = app.settings.overlayEnabled;
    bool lastClick = app.settings.clickThrough;
    int lastSize = app.settings.radarSize;
    int lastMonitor = app.settings.monitor;
    int lastCorner = app.settings.corner;
    int lastOffsetX = app.settings.offsetX;
    int lastOffsetY = app.settings.offsetY;
    int lastCustomX = app.settings.customX;
    int lastCustomY = app.settings.customY;
    int lastFps = app.settings.overlayFps;

    double lastOverlay = 0.0;
    double fpsTimer = steadyNow();
    int frameCounter = 0;

    MSG msg{};
    bool quit = false;
    while (!quit && app.running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true;
                break;
            }
            if (msg.message == WM_HOTKEY) {
                handleHotkey(app, static_cast<int>(msg.wParam));
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit || !app.running) break;

        const double now = steadyNow();
        app.now = now;

        app.analyzer.process(app.capture.ring(), app.settings, now, app.settings.demo);

        const Settings& s = app.settings;
        bool overlayChanged = s.overlayEnabled != lastEnabled || s.clickThrough != lastClick ||
                              s.radarSize != lastSize || s.monitor != lastMonitor ||
                              s.corner != lastCorner || s.offsetX != lastOffsetX ||
                              s.offsetY != lastOffsetY || s.customX != lastCustomX ||
                              s.customY != lastCustomY || s.overlayFps != lastFps;
        if (overlayChanged && app.overlay.hwnd()) {
            app.overlay.applySettings(s);
            lastEnabled = s.overlayEnabled;
            lastClick = s.clickThrough;
            lastSize = s.radarSize;
            lastMonitor = s.monitor;
            lastCorner = s.corner;
            lastOffsetX = s.offsetX;
            lastOffsetY = s.offsetY;
            lastCustomX = s.customX;
            lastCustomY = s.customY;
            lastFps = s.overlayFps;
        }

        const double overlayInterval = 1.0 / static_cast<double>(std::clamp(s.overlayFps, 15, 144));
        if (app.overlay.hwnd() && now - lastOverlay >= overlayInterval) {
            app.overlay.update(app.analyzer.snapshot(), s, now);
            lastOverlay = now;
        }

        if (IsIconic(hwnd)) {
            Sleep(10);
            continue;
        }

        if (g_resizeW > 0 && g_resizeH > 0 && g_swapChain) {
            cleanupRenderTarget();
            if (SUCCEEDED(g_swapChain->ResizeBuffers(0, g_resizeW, g_resizeH, DXGI_FORMAT_UNKNOWN, 0))) {
                createRenderTarget();
            }
            g_resizeW = 0;
            g_resizeH = 0;
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        ui::draw(app);
        ImGui::Render();

        const float clearColor[4] = { 0.05f, 0.06f, 0.075f, 1.0f };
        g_context->OMSetRenderTargets(1, &g_renderTarget, nullptr);
        g_context->ClearRenderTargetView(g_renderTarget, clearColor);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        HRESULT present = g_swapChain->Present(1, 0);
        if (present == DXGI_ERROR_DEVICE_REMOVED || present == DXGI_ERROR_DEVICE_RESET) {
            g_deviceLost = true;
            app.statusError = "Direct3D device lost; restart the app.";
            break;
        }

        ++frameCounter;
        if (now - fpsTimer >= 0.5) {
            app.fps = static_cast<double>(frameCounter) / (now - fpsTimer);
            frameCounter = 0;
            fpsTimer = now;
        }
    }

    config::save(app.settings, config::settingsPath());
    for (int id = 1; id <= 5; ++id) UnregisterHotKey(hwnd, id);
    app.capture.stop();
    app.overlay.destroy();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    cleanupDevice();
    DestroyWindow(hwnd);
    UnregisterClassW(L"SoundRadarMain", instance);
    if (iconBig) DestroyIcon(iconBig);
    if (iconSmall) DestroyIcon(iconSmall);
    Gdiplus::GdiplusShutdown(gdipToken);
    (void)g_deviceLost;
    return 0;
}
