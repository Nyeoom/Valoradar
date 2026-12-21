#pragma once

#include "audio.h"
#include "common.h"
#include "dsp.h"
#include "overlay.h"

#include <string>
#include <vector>

struct App {
    HINSTANCE instance = nullptr;
    HWND mainHwnd = nullptr;

    Settings settings;
    AudioCapture capture;
    Analyzer analyzer;
    Overlay overlay;

    std::vector<DeviceInfo> devices;
    std::string statusError;
    std::string statusMessage;

    double now = 0.0;
    double fps = 0.0;
    bool running = true;
    float uiScale = 1.0f;

    std::vector<std::string> presets;
    bool presetDirty = true;
    int selectedPreset = -1;
    std::string pendingDelete;
    char presetName[64] = "Default";

    bool showShortcuts = false;
    bool showAbout = false;
};

bool appStartCapture(App& app);
void appStopCapture(App& app);
void appRefreshDevices(App& app);
