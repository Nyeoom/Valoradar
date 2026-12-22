#include "ui.h"
#include "app.h"
#include "config.h"
#include "radar.h"
#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include <mmreg.h>
#include <shellapi.h>
#include <string>
#include <vector>

namespace ui {
namespace {

ImFont* g_title = nullptr;
ImFont* g_mono = nullptr;

const ImVec4 kAccent = ImVec4(1.00f, 0.28f, 0.34f, 1.00f);
const ImVec4 kTextDim = ImVec4(0.49f, 0.53f, 0.60f, 1.00f);
const ImVec4 kGreen = ImVec4(0.35f, 0.88f, 0.55f, 1.00f);
const ImVec4 kRed = ImVec4(1.00f, 0.36f, 0.36f, 1.00f);
const ImVec4 kYellow = ImVec4(1.00f, 0.78f, 0.30f, 1.00f);

bool fileExists(const wchar_t* path) {
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

void section(const char* label) {
    ImGui::Spacing();
    ImGui::SeparatorText(label);
}

void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s", text);
    }
}

void levelBar(float value, ImVec2 size, ImU32 color) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y),
                      ImGui::GetColorU32(ImGuiCol_FrameBg), 3.0f);
    float w = std::clamp(value, 0.0f, 1.0f) * size.x;
    if (w > 1.0f) {
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + size.y), color, 3.0f);
    }
    ImGui::Dummy(size);
}

// The item rect of a labelled slider includes the label, so the value is placed
// relative to the frame itself (min.x + width) to keep it clear of the label.
void paintSliderValue(const char* text, float frameWidth) {
    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 mx = ImGui::GetItemRectMax();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const ImVec2 pos(mn.x + frameWidth - ts.x - 8.0f, (mn.y + mx.y - ts.y) * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 170), text);
    dl->AddText(pos, ImGui::GetColorU32(ImGuiCol_Text), text);
}

// Sliders keep their value text right-aligned so the grab never hides the digits.
bool sliderFloat(const char* label, float* v, float lo, float hi, const char* fmt, float width) {
    ImGui::SetNextItemWidth(width);
    bool changed = ImGui::SliderFloat(label, v, lo, hi, "");
    char text[64];
    std::snprintf(text, sizeof(text), fmt, static_cast<double>(*v));
    paintSliderValue(text, width);
    return changed;
}

bool sliderInt(const char* label, int* v, int lo, int hi, const char* fmt, float width) {
    ImGui::SetNextItemWidth(width);
    bool changed = ImGui::SliderInt(label, v, lo, hi, "");
    char text[64];
    std::snprintf(text, sizeof(text), fmt, *v);
    paintSliderValue(text, width);
    return changed;
}

void saveSettingsNow(App& app) {
    if (config::save(app.settings, config::settingsPath())) {
        app.statusMessage = "Settings saved.";
        app.statusError.clear();
    } else {
        app.statusError = "Could not write settings file.";
    }
}

float* classColorMutable(Settings& s, int index) {
    switch (index) {
        case 0: return s.colFootstep;
        case 1: return s.colGunshot;
        case 2: return s.colReload;
        case 3: return s.colAbilityType[static_cast<int>(AbilityType::Generic)];
        case 4: return s.colImpact;
        default: return s.colUnknown;
    }
}

float* abilityColorMutable(Settings& s, int index) {
    return s.colAbilityType[std::clamp(index, 0, static_cast<int>(AbilityType::Count) - 1)];
}

const char* bandName(int b) {
    static const char* names[kBandCount] = { "Sub", "Low", "Mid", "High-mid", "High", "Air" };
    return names[std::clamp(b, 0, kBandCount - 1)];
}

const char* bandRange(int b) {
    static const char* ranges[kBandCount] = {
        "20-120 Hz", "120-400 Hz", "400-1500 Hz", "1.5-4 kHz", "4-10 kHz", "10-20 kHz"
    };
    return ranges[std::clamp(b, 0, kBandCount - 1)];
}

const char* speakerName(uint32_t flag) {
    switch (flag) {
        case SPEAKER_FRONT_LEFT: return "FL";
        case SPEAKER_FRONT_RIGHT: return "FR";
        case SPEAKER_FRONT_CENTER: return "FC";
        case SPEAKER_LOW_FREQUENCY: return "LFE";
        case SPEAKER_BACK_LEFT: return "BL";
        case SPEAKER_BACK_RIGHT: return "BR";
        case SPEAKER_FRONT_LEFT_OF_CENTER: return "FLC";
        case SPEAKER_FRONT_RIGHT_OF_CENTER: return "FRC";
        case SPEAKER_BACK_CENTER: return "BC";
        case SPEAKER_SIDE_LEFT: return "SL";
        case SPEAKER_SIDE_RIGHT: return "SR";
        default: return "CH";
    }
}

const char* channelName(int index, uint32_t mask, int channels) {
    if (mask != 0) {
        int ch = 0;
        for (int bit = 0; bit < 32; ++bit) {
            uint32_t flag = 1u << bit;
            if (!(mask & flag)) continue;
            if (ch == index) return speakerName(flag);
            ++ch;
        }
        return "CH";
    }
    static const char* n6[] = { "FL", "FR", "FC", "LFE", "BL", "BR" };
    static const char* n8[] = { "FL", "FR", "FC", "LFE", "BL", "BR", "SL", "SR" };
    if (channels == 1) return "M";
    if (channels == 2) return index == 0 ? "L" : "R";
    if (channels == 6) return n6[std::clamp(index, 0, 5)];
    if (channels == 8) return n8[std::clamp(index, 0, 7)];
    return "CH";
}

void drawPreview(App& app, float height) {
    ImGui::BeginChild("##preview", ImVec2(0, height), true);
    const RadarSnapshot& snap = app.analyzer.snapshot();

    ImGui::TextDisabled("LIVE PREVIEW");
    ImGui::SameLine();
    ImGui::TextColored(kAccent, "%s", snap.multichannel ? "7.1 / MULTI" : "STEREO");

    float availW = ImGui::GetContentRegionAvail().x;
    float availH = ImGui::GetContentRegionAvail().y;
    float size = std::min(availW, availH - 96.0f * app.uiScale);
    size = std::clamp(size, 180.0f, 560.0f);

    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 center(p.x + availW * 0.5f, p.y + size * 0.5f);
    radar::drawImGui(ImGui::GetWindowDrawList(), center, size * 0.46f, snap, app.settings, app.now);
    ImGui::Dummy(ImVec2(availW, size));

    if (!app.capture.running() && !app.settings.demo) {
        ImGui::TextDisabled("No signal. Start capture or enable Demo.");
    } else if (app.capture.running() && !snap.multichannel) {
        ImGui::TextDisabled("Stereo: left/right only. 7.1 gives 360.");
    } else {
        ImGui::TextDisabled("Front is up. Wedges fade as they age.");
    }

    ImGui::Spacing();
    ImGui::PushFont(g_mono);
    ImGui::Text("INDICATORS  %d", static_cast<int>(snap.events.size()));
    ImGui::SameLine(155.0f * app.uiScale);
    ImGui::Text("PEAK  %6.1f dB", snap.peakDb);
    ImGui::Text("TOTAL       %llu", static_cast<unsigned long long>(snap.totalEvents));
    ImGui::SameLine(155.0f * app.uiScale);
    ImGui::Text("SOURCE  %d Hz / %d ch", snap.sampleRate, snap.channels);
    ImGui::PopFont();
    ImGui::EndChild();
}

void drawHeader(App& app) {
    Settings& s = app.settings;
    ImGui::PushFont(g_title);
    ImGui::TextColored(kAccent, "VALORADAR");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("VALORANT AUDIO VECTOR");
    ImGui::SameLine(ImGui::GetWindowWidth() - 74.0f * app.uiScale);
    ImGui::TextDisabled("v1.3");

    bool running = app.capture.running();
    ImGui::TextColored(running ? kGreen : kTextDim, running ? "● LIVE" : "● IDLE");
    ImGui::SameLine();
    if (running) {
        if (ImGui::Button("Stop capture", ImVec2(126.0f * app.uiScale, 0))) appStopCapture(app);
    } else {
        if (ImGui::Button("Start capture", ImVec2(126.0f * app.uiScale, 0))) appStartCapture(app);
    }
    ImGui::SameLine();
    ImGui::Checkbox("Demo", &s.demo);
    hint("Synthesize indicators without audio. Useful for previewing the radar.");
    ImGui::SameLine();
    ImGui::Checkbox("Overlay", &s.overlayEnabled);
    hint("Show the click-through radar over your game.");
    ImGui::SameLine();
    if (ImGui::Button("Save settings")) saveSettingsNow(app);
    hint("Writes to %APPDATA%\\Valoradar\\settings.json (Ctrl+S)");

    if (!app.statusError.empty()) {
        ImGui::TextColored(kRed, "%s", app.statusError.c_str());
    } else if (!app.statusMessage.empty()) {
        ImGui::TextColored(kGreen, "%s", app.statusMessage.c_str());
    }
    ImGui::Separator();
}

void drawMenu(App& app) {
    Settings& s = app.settings;
    if (!ImGui::BeginMenuBar()) return;

    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Save settings", "Ctrl+S")) saveSettingsNow(app);
        if (ImGui::MenuItem("Reload settings")) {
            Settings loaded = s;
            if (config::load(loaded, config::settingsPath())) {
                s = loaded;
                app.statusMessage = "Settings reloaded.";
                app.statusError.clear();
            } else {
                app.statusError = "Could not read settings file.";
            }
        }
        if (ImGui::MenuItem("Open config folder")) {
            ShellExecuteW(nullptr, L"open", config::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Exit")) app.running = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Overlay", nullptr, &s.overlayEnabled);
        ImGui::MenuItem("Click-through", nullptr, &s.clickThrough);
        ImGui::MenuItem("Demo mode", nullptr, &s.demo);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("Shortcuts")) app.showShortcuts = true;
        if (ImGui::MenuItem("About")) app.showAbout = true;
        ImGui::EndMenu();
    }
    ImGui::EndMenuBar();
}

void drawAudioTab(App& app) {
    Settings& s = app.settings;
    const RadarSnapshot& snap = app.analyzer.snapshot();

    section("CAPTURE DEVICE");
    if (app.devices.empty()) {
        ImGui::TextColored(kYellow, "No render devices found.");
        if (ImGui::Button("Refresh devices")) appRefreshDevices(app);
    } else {
        std::vector<const char*> names;
        names.reserve(app.devices.size());
        int current = 0;
        for (size_t i = 0; i < app.devices.size(); ++i) {
            names.push_back(app.devices[i].name.c_str());
            if (app.devices[i].id == s.deviceId) current = static_cast<int>(i);
        }
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 96.0f * app.uiScale);
        if (ImGui::Combo("##device", &current, names.data(), static_cast<int>(names.size()))) {
            s.deviceId = app.devices[static_cast<size_t>(current)].id;
            if (app.capture.running()) {
                appStopCapture(app);
                appStartCapture(app);
            } else {
                app.statusMessage = "Device selected. Start capture to apply.";
            }
        }
        hint("Loopback captures the selected output device, not a microphone.");
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) appRefreshDevices(app);
    }

    if (app.capture.running()) {
        if (ImGui::Button("Stop capture")) appStopCapture(app);
    } else {
        if (ImGui::Button("Start capture")) appStartCapture(app);
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart")) {
        appStopCapture(app);
        appStartCapture(app);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", app.capture.running() ? app.capture.deviceName().c_str() : "not running");

    int mode = static_cast<int>(s.mode);
    const char* modes[] = { "Auto", "Stereo (left/right)", "7.1 / multichannel" };
    ImGui::SetNextItemWidth(240.0f * app.uiScale);
    if (ImGui::Combo("Channel mode", &mode, modes, 3)) {
        s.mode = static_cast<ChannelMode>(mode);
    }
    hint("Auto: 4+ channel devices resolve 360 degrees, stereo devices resolve left/right. "
         "Stereo folds any device down to left/right. 7.1 forces surround mapping on 4+ channels.");
    sliderFloat("Master gain", &s.masterGain, 0.0f, 3.0f, "%.2fx", 240.0f * app.uiScale);
    hint("Pre-amplifies the captured signal before analysis.");
    ImGui::Checkbox("Start capture automatically on launch", &s.autoStart);

    if (app.capture.running() && !snap.multichannel) {
        ImGui::TextColored(kYellow,
            snap.channels <= 2
                ? "Stereo source: front/back is ambiguous. Set Windows speaker configuration to 7.1 and turn spatial sound off for 360 degrees."
                : "Stereo mode is forced: surround channels are folded to left/right, so front/back is ambiguous.");
    }

    section("CHANNELS");
    int shown = std::max(2, snap.channels);
    for (int c = 0; c < shown && c < kMaxChannels; ++c) {
        ImGui::Text("%-3s", channelName(c, app.capture.channelMask(), snap.channels));
        ImGui::SameLine(48.0f * app.uiScale);
        levelBar(snap.channelLevel[static_cast<size_t>(c)], ImVec2(200.0f * app.uiScale, 9.0f * app.uiScale),
                 ImGui::GetColorU32(kAccent));
        ImGui::SameLine();
        ImGui::TextDisabled("%3.0f%%", snap.channelLevel[static_cast<size_t>(c)] * 100.0f);
    }

    section("SPECTRUM");
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float h = 68.0f * app.uiScale;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ImGui::GetColorU32(ImGuiCol_FrameBg), 4.0f);
    float bw = w / kSpectrumBins;
    for (int i = 0; i < kSpectrumBins; ++i) {
        float v = std::clamp(snap.spectrum[static_cast<size_t>(i)], 0.0f, 1.0f);
        if (v < 0.01f) continue;
        float alpha = 0.35f + 0.55f * v;
        dl->AddRectFilled(ImVec2(p.x + i * bw + 1.0f, p.y + h * (1.0f - v)),
                          ImVec2(p.x + (i + 1) * bw - 1.0f, p.y + h),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(kAccent.x, kAccent.y, kAccent.z, alpha)), 1.5f);
    }
    ImGui::Dummy(ImVec2(w, h));

    section("CAPTURE STATUS");
    ImGui::PushFont(g_mono);
    ImGui::Text("Sample rate   %d Hz", snap.sampleRate);
    ImGui::Text("Channels      %d", snap.channels);
    if (app.capture.running() && snap.sampleRate > 0 && snap.channels > 0) {
        double ms = static_cast<double>(app.capture.ring().available()) * 1000.0 /
                    (static_cast<double>(snap.sampleRate) * snap.channels);
        ImGui::Text("Buffered      %.1f ms", ms);
    }
    ImGui::Text("Dropped       %llu samples", static_cast<unsigned long long>(app.capture.ring().dropped()));
    ImGui::PopFont();
    ImGui::TextDisabled("Loopback records every application on that device. Mute music and chat for clean cues.");
}

void drawDetectionTab(App& app) {
    Settings& s = app.settings;
    const RadarSnapshot& snap = app.analyzer.snapshot();

    section("TRANSIENT DETECTION");
    const float sw = 260.0f * app.uiScale;
    sliderFloat("Sensitivity", &s.sensitivity, 0.2f, 3.0f, "%.2fx", sw);
    hint("Higher values lower the adaptive threshold above the noise floor.");
    sliderFloat("Noise gate", &s.noiseGateDb, -80.0f, -30.0f, "%.0f dB", sw);
    hint("Bands quieter than this never produce an indicator.");
    sliderFloat("Merge window", &s.mergeMs, 0.0f, 200.0f, "%.0f ms", sw);
    hint("Onsets inside this window and angle merge into one indicator.");
    sliderFloat("Indicator lifetime", &s.lifetime, 0.4f, 3.0f, "%.1f s", sw);
    hint("How long an indicator stays on the radar before fading out.");
    sliderInt("Max indicators", &s.maxEvents, 1, 32, "%d", sw);
    hint("Oldest indicators are dropped first when the limit is exceeded.");
    ImGui::Checkbox("Classify sounds", &s.classify);
    hint("Band-ratio heuristic: footstep, gunshot, reload, ability. Direction is unaffected.");

    section("SOUND CLASSES");
    for (int i = 0; i < static_cast<int>(SoundClass::Count); ++i) {
        auto cls = static_cast<SoundClass>(i);
        ImGui::Checkbox((std::string(soundClassName(cls)) + "##classOn" + std::to_string(i)).c_str(),
                        &s.classEnabled[i]);
        hint("Show or hide this sound class on the radar and overlay. Colours live in Appearance.");
        ImGui::SameLine(190.0f * app.uiScale);
        ImGui::ColorEdit4(("##class" + std::to_string(i)).c_str(), classColorMutable(s, i),
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar |
                          ImGuiColorEditFlags_AlphaPreviewHalf);
    }

    section("ABILITY SUBCLASSES");
    const float abW = 210.0f * app.uiScale;
    const int abCols = std::max(2, static_cast<int>(ImGui::GetContentRegionAvail().x / abW));
    if (ImGui::BeginTable("##abilitygrid", abCols, ImGuiTableFlags_SizingStretchSame)) {
        for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) {
            ImGui::TableNextColumn();
            auto a = static_cast<AbilityType>(i);
            ImGui::Checkbox((std::string(abilityTypeName(a)) + "##ab" + std::to_string(i)).c_str(),
                            &s.abilityEnabled[i]);
        }
        ImGui::EndTable();
    }
    if (ImGui::SmallButton("All subclasses")) {
        for (bool& b : s.abilityEnabled) b = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Hide all subclasses")) {
        for (bool& b : s.abilityEnabled) b = false;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Default subclasses")) {
        Settings def;
        for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) s.abilityEnabled[i] = def.abilityEnabled[i];
    }
    hint("Toggle individual ability subtypes without disabling the Ability class itself. "
         "Smoke is hidden by default; each subtype also has its own icon and colour.");

    section("ORIGIN ANCHORING");
    ImGui::Checkbox("Gunshots point at the shooter", &s.gunshotShooterOnly);
    hint("Muzzle boom lives in the low/mid bands; the high crack and bullet whiz can come from the "
         "other direction. With this on, the gunshot icon stays on the shooter.");
    ImGui::BeginDisabled(!s.gunshotShooterOnly);
    sliderInt("Muzzle bands 0..N", &s.gunshotDirBandMax, 0, 4, "%d", sw);
    hint("Highest band that contributes to gunshot direction: 0 = sub only, 2 = sub/low/mid (default), "
         "4 adds highs.");
    ImGui::EndDisabled();
    sliderFloat("Impact suppression", &s.impactSuppressMs, 100.0f, 1000.0f, "%.0f ms", sw);
    hint("Pure high-frequency cues arriving within this window after a gunshot are treated as "
         "bullet whiz / impact instead of a new sound.");
    ImGui::Checkbox("Abilities point at the thrower", &s.abilityThrowerAnchor);
    hint("The first cue of a cast anchors on the thrower. Later effect cues (detonation, landing, "
         "blinding light) are merged back into that anchor.");
    ImGui::BeginDisabled(!s.abilityThrowerAnchor);
    ImGui::Checkbox("Suppress separate effect cues", &s.abilitySuppressEffects);
    hint("When off, the effect cue is also drawn at its own location as a second indicator.");
    sliderFloat("Effect chain window", &s.abilityChainMs, 150.0f, 2500.0f, "%.0f ms", sw);
    hint("How long after the cast cue a matching ability cue still counts as the same cast.");
    ImGui::EndDisabled();

    section("FREQUENCY BANDS");
    if (ImGui::BeginTable("bands", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("##on", ImGuiTableColumnFlags_WidthFixed, 26.0f * app.uiScale);
        ImGui::TableSetupColumn("Band", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Gain", ImGuiTableColumnFlags_WidthFixed, 150.0f * app.uiScale);
        ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthFixed, 120.0f * app.uiScale);
        ImGui::TableHeadersRow();
        for (int b = 0; b < kBandCount; ++b) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Checkbox(("##band" + std::to_string(b)).c_str(), &s.bandEnabled[b]);
            ImGui::TableNextColumn();
            ImGui::Text("%s", bandName(b));
            ImGui::TextDisabled("%s", bandRange(b));
            ImGui::TableNextColumn();
            sliderFloat(("##gain" + std::to_string(b)).c_str(), &s.bandGain[b], 0.0f, 2.0f, "%.2fx",
                        120.0f * app.uiScale);
            ImGui::TableNextColumn();
            levelBar(snap.bandLevel[static_cast<size_t>(b)], ImVec2(100.0f * app.uiScale, 8.0f * app.uiScale),
                     ImGui::GetColorU32(ImGuiCol_SliderGrab));
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Bands feed both detection and direction. Disable a band to ignore that part of the spectrum.");
}

void drawAppearanceTab(App& app);
void drawAntiFlashTab(App& app);
void drawOverlayTab(App& app);
void drawPresetsTab(App& app);
void drawAboutTab(App& app);

void drawShortcutsPopup(App& app) {
    if (app.showShortcuts) {
        ImGui::OpenPopup("Shortcuts");
        app.showShortcuts = false;
    }
    if (ImGui::BeginPopupModal("Shortcuts", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Ctrl + Alt + R    Toggle overlay");
        ImGui::Text("Ctrl + Alt + C    Toggle click-through");
        ImGui::Text("Ctrl + Alt + D    Toggle demo mode");
        ImGui::Text("Ctrl + Alt + O    Focus this window");
        ImGui::Text("Ctrl + Alt + F    Test the anti-flash warning");
        ImGui::Spacing();
        if (ImGui::Button("Close", ImVec2(120.0f * app.uiScale, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

} // namespace

void initFonts(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    ImFont* body = nullptr;
    if (fileExists(L"C:\\Windows\\Fonts\\segoeui.ttf")) {
        body = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 16.0f * scale);
    }
    if (!body) body = io.Fonts->AddFontDefault();

    g_title = body;
    if (fileExists(L"C:\\Windows\\Fonts\\segoeuib.ttf")) {
        if (ImFont* f = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 23.0f * scale)) {
            g_title = f;
        }
    }
    g_mono = body;
    if (fileExists(L"C:\\Windows\\Fonts\\consola.ttf")) {
        if (ImFont* f = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 13.0f * scale)) {
            g_mono = f;
        }
    }
}

void applyTheme(float scale) {
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowPadding = ImVec2(16, 12);
    st.FramePadding = ImVec2(10, 6);
    st.CellPadding = ImVec2(8, 5);
    st.ItemSpacing = ImVec2(10, 8);
    st.ItemInnerSpacing = ImVec2(8, 6);
    st.ScrollbarSize = 12;
    st.GrabMinSize = 10;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 1;
    st.PopupBorderSize = 1;
    st.FrameBorderSize = 0;
    st.TabBorderSize = 0;
    st.WindowRounding = 10;
    st.ChildRounding = 8;
    st.FrameRounding = 5;
    st.PopupRounding = 8;
    st.ScrollbarRounding = 8;
    st.GrabRounding = 5;
    st.TabRounding = 6;

    auto C = [](int r, int g, int b, int a = 255) {
        return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
    };
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = C(230, 233, 239);
    c[ImGuiCol_TextDisabled] = C(124, 133, 148);
    c[ImGuiCol_WindowBg] = C(13, 15, 19);
    c[ImGuiCol_ChildBg] = C(18, 21, 27);
    c[ImGuiCol_PopupBg] = C(23, 27, 34);
    c[ImGuiCol_Border] = C(38, 44, 54);
    c[ImGuiCol_BorderShadow] = C(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = C(27, 32, 41);
    c[ImGuiCol_FrameBgHovered] = C(35, 42, 53);
    c[ImGuiCol_FrameBgActive] = C(42, 50, 63);
    c[ImGuiCol_TitleBg] = C(13, 15, 19);
    c[ImGuiCol_TitleBgActive] = C(13, 15, 19);
    c[ImGuiCol_TitleBgCollapsed] = C(13, 15, 19);
    c[ImGuiCol_MenuBarBg] = C(10, 12, 15);
    c[ImGuiCol_ScrollbarBg] = C(15, 18, 23);
    c[ImGuiCol_ScrollbarGrab] = C(44, 52, 64);
    c[ImGuiCol_ScrollbarGrabHovered] = C(58, 68, 84);
    c[ImGuiCol_ScrollbarGrabActive] = C(76, 88, 108);
    c[ImGuiCol_CheckMark] = kAccent;
    c[ImGuiCol_SliderGrab] = C(255, 70, 85);
    c[ImGuiCol_SliderGrabActive] = C(255, 107, 119);
    c[ImGuiCol_Button] = C(52, 26, 31);
    c[ImGuiCol_ButtonHovered] = C(82, 34, 42);
    c[ImGuiCol_ButtonActive] = C(255, 70, 85);
    c[ImGuiCol_Header] = C(33, 39, 50);
    c[ImGuiCol_HeaderHovered] = C(45, 53, 67);
    c[ImGuiCol_HeaderActive] = C(55, 65, 82);
    c[ImGuiCol_Separator] = C(38, 44, 54);
    c[ImGuiCol_SeparatorHovered] = C(90, 104, 126);
    c[ImGuiCol_SeparatorActive] = C(255, 70, 85);
    c[ImGuiCol_ResizeGrip] = C(52, 60, 74);
    c[ImGuiCol_ResizeGripHovered] = C(255, 70, 85);
    c[ImGuiCol_ResizeGripActive] = C(255, 70, 85);
    c[ImGuiCol_Tab] = C(23, 27, 34);
    c[ImGuiCol_TabHovered] = C(66, 32, 38);
    c[ImGuiCol_TabActive] = C(38, 44, 54);
    c[ImGuiCol_TabUnfocused] = C(19, 23, 29);
    c[ImGuiCol_TabUnfocusedActive] = C(28, 33, 42);
    c[ImGuiCol_PlotLines] = C(255, 70, 85);
    c[ImGuiCol_PlotHistogram] = C(255, 70, 85);
    c[ImGuiCol_TextSelectedBg] = ImVec4(1.0f, 0.28f, 0.34f, 0.35f);
    c[ImGuiCol_NavHighlight] = kAccent;

    st.ScaleAllSizes(scale);
}

void draw(App& app) {
    Settings& s = app.settings;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S) && !ImGui::IsAnyItemActive()) {
        saveSettingsNow(app);
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                             ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::Begin("##root", nullptr, flags);
    drawMenu(app);
    drawHeader(app);

    const RadarSnapshot& snap = app.analyzer.snapshot();
    float footer = ImGui::GetFrameHeightWithSpacing() + 12.0f * app.uiScale;
    float bodyH = std::max(240.0f, ImGui::GetContentRegionAvail().y - footer);

    if (ImGui::BeginTable("##body", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("preview", ImGuiTableColumnFlags_WidthStretch, 0.40f);
        ImGui::TableSetupColumn("panel", ImGuiTableColumnFlags_WidthStretch, 0.60f);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        drawPreview(app, bodyH);
        ImGui::TableNextColumn();
        ImGui::BeginChild("##panel", ImVec2(0, bodyH), false);
        if (ImGui::BeginTabBar("##tabs", ImGuiTabBarFlags_None)) {
            if (ImGui::BeginTabItem("Audio")) { drawAudioTab(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Detection")) { drawDetectionTab(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Anti-Flash")) { drawAntiFlashTab(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Appearance")) { drawAppearanceTab(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Overlay")) { drawOverlayTab(app); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Presets")) { drawPresetsTab(app); ImGui::EndTabItem(); }
            ImGuiTabItemFlags aboutFlags = app.showAbout ? ImGuiTabItemFlags_SetSelected : 0;
            if (ImGui::BeginTabItem("About", nullptr, aboutFlags)) { drawAboutTab(app); ImGui::EndTabItem(); }
            app.showAbout = false;
            ImGui::EndTabBar();
        }
        ImGui::EndChild();
        ImGui::EndTable();
    }

    ImGui::Separator();
    ImGui::TextDisabled("FPS %.0f   |   %s   |   %d Hz / %d ch   |   %d indicators   |   Overlay %s",
                        app.fps,
                        app.capture.running() ? "capture live" : "capture idle",
                        snap.sampleRate,
                        snap.channels,
                        static_cast<int>(snap.events.size()),
                        s.overlayEnabled ? "on" : "off");

    drawShortcutsPopup(app);
    ImGui::End();
}

namespace {

void drawAppearanceTab(App& app) {
    Settings& s = app.settings;

    section("RADAR");
    const float w = 260.0f * app.uiScale;
    const char* styles[] = { "Disc (opaque radar)", "Crosshair compass (transparent)" };
    ImGui::SetNextItemWidth(w);
    ImGui::Combo("Style", &s.style, styles, 2);
    hint("Crosshair compass draws only sound arcs around the middle of the screen: "
         "no disc, no background, nothing over the crosshair itself.");
    sliderInt("Size", &s.radarSize, 180, 700, "%d px", w);
    hint("Overlay diameter in logical pixels; monitor DPI scaling applies.");
    sliderInt("Range rings", &s.rings, 0, 8, "%d", w);
    if (s.style == 0) {
        sliderInt("Background opacity", &s.bgAlpha, 0, 255, "%d", w);
    }
    sliderInt("Ring opacity", &s.ringAlpha, 0, 255, "%d", w);
    ImGui::Checkbox("Sweep", &s.sweep);
    ImGui::SameLine();
    sliderFloat("Speed", &s.sweepSpeed, 10.0f, 300.0f, "%.0f deg/s", 180.0f * app.uiScale);
    ImGui::Checkbox("Ticks and cardinals", &s.ticks);
    hint("Tick marks on the rim and F/R/B/L cardinal letters.");
    ImGui::Checkbox("Class letters", &s.labels);
    hint("Draw the sound class letter (F, G, R, A) inside each indicator wedge.");

    section("INDICATORS");
    ImGui::Checkbox("Precision needle", &s.indicatorNeedle);
    hint("Bright radial needle and rim arrow at the exact measured bearing, drawn on every indicator "
         "so direction reads as a pinpoint regardless of block width.");
    sliderFloat("Block width", &s.indicatorWidth, 0.5f, 3.0f, "%.2fx", w);
    hint("Scales the width of the sound blocks (wedges). 1.00x is the pinpoint default (a few degrees "
         "wide, derived from the measured spread). Widen it for a softer general-direction look.");

    section("ICONS");
    ImGui::Checkbox("Sound icons", &s.icons);
    hint("Fortnite-style glyph on every indicator: footstep, gunshot, reload, and a distinct icon "
         "per ability subtype (flash, blind, pull, smoke, molly, concuss, reveal, heal, barrier, slow, mobility).");
    ImGui::BeginDisabled(!s.icons);
    const char* iconStyles[] = { "Coloured badge + dark glyph", "Glyph only (drop shadow)" };
    ImGui::SetNextItemWidth(w);
    ImGui::Combo("Icon style", &s.iconStyle, iconStyles, 2);
    sliderFloat("Icon size", &s.iconScale, 0.6f, 1.8f, "%.2fx", w);
    ImGui::EndDisabled();

    ImGui::Checkbox("Directional heat", &s.heat);
    hint("Faint glow that lingers in directions where sound was recently detected.");
    ImGui::SameLine();
    sliderFloat("Strength", &s.heatStrength, 0.0f, 1.5f, "%.2f", 180.0f * app.uiScale);

    ImGui::Checkbox("Invert left/right", &s.invertLR);
    hint("Mirror the stereo image if your headset or game presents it reversed.");
    int rotation = s.rotateDeg / 90;
    const char* rotations[] = { "0 degrees", "90 degrees", "180 degrees", "270 degrees" };
    ImGui::SetNextItemWidth(180.0f * app.uiScale);
    if (ImGui::Combo("Rotation", &rotation, rotations, 4)) {
        s.rotateDeg = rotation * 90;
    }

    section("COLORS");
    ImGuiColorEditFlags flags = ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf;
    ImGui::ColorEdit4("Ring", s.colRing, flags);
    ImGui::ColorEdit4("Accent", s.colAccent, flags);
    for (int i = 0; i < static_cast<int>(SoundClass::Count); ++i) {
        if (i == static_cast<int>(SoundClass::Ability)) continue; // shaded per subclass below
        const std::string label = std::string("Class: ") + soundClassName(static_cast<SoundClass>(i));
        ImGui::ColorEdit4(label.c_str(), classColorMutable(s, i), flags);
    }
    ImGui::TextDisabled("Ability subclass colors");
    for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) {
        const std::string label = std::string("Ability: ") + abilityTypeName(static_cast<AbilityType>(i));
        ImGui::ColorEdit4(label.c_str(), abilityColorMutable(s, i), flags);
    }
    ImGui::ColorEdit4("Anti-flash warning", s.colAntiFlash, flags);

    if (ImGui::Button("Reset appearance")) {
        Settings def;
        s.style = def.style;
        s.radarSize = def.radarSize;
        s.rings = def.rings;
        s.bgAlpha = def.bgAlpha;
        s.ringAlpha = def.ringAlpha;
        s.sweep = def.sweep;
        s.sweepSpeed = def.sweepSpeed;
        s.ticks = def.ticks;
        s.labels = def.labels;
        s.icons = def.icons;
        s.iconStyle = def.iconStyle;
        s.iconScale = def.iconScale;
        s.indicatorWidth = def.indicatorWidth;
        s.indicatorNeedle = def.indicatorNeedle;
        s.heat = def.heat;
        s.heatStrength = def.heatStrength;
        s.invertLR = def.invertLR;
        s.rotateDeg = def.rotateDeg;
        std::memcpy(s.colFootstep, def.colFootstep, sizeof(s.colFootstep));
        std::memcpy(s.colGunshot, def.colGunshot, sizeof(s.colGunshot));
        std::memcpy(s.colReload, def.colReload, sizeof(s.colReload));
        std::memcpy(s.colImpact, def.colImpact, sizeof(s.colImpact));
        for (int i = 0; i < static_cast<int>(AbilityType::Count); ++i) {
            std::memcpy(abilityColorMutable(s, i), abilityColorMutable(def, i), sizeof(s.colAbilityType[0]));
        }
        std::memcpy(s.colAntiFlash, def.colAntiFlash, sizeof(s.colAntiFlash));
        std::memcpy(s.colUnknown, def.colUnknown, sizeof(s.colUnknown));
        std::memcpy(s.colRing, def.colRing, sizeof(s.colRing));
        std::memcpy(s.colAccent, def.colAccent, sizeof(s.colAccent));
        app.statusMessage = "Appearance reset.";
    }
}

void drawAntiFlashTab(App& app) {
    Settings& s = app.settings;
    const float sw = 270.0f * app.uiScale;

    section("PRE-FLASH WARNING");
    ImGui::TextDisabled("Fires from the sound cue before the flash effect pops, and only when\n"
                        "the flash would land inside the front cone of your screen.");
    ImGui::Checkbox("Enable anti-flash warning", &s.antiFlashEnabled);
    ImGui::BeginDisabled(!s.antiFlashEnabled);
    ImGui::Checkbox("Include Blind cues", &s.antiFlashIncludeBlind);
    hint("Also treat cues classified as Blind (not just Flash) as a flash warning.");
    ImGui::Checkbox("Trigger on the cast cue", &s.antiFlashTriggerOnCast);
    hint("On: the first cast cue can raise the warning by itself. Off: wait for the follow-up effect cue.");
    ImGui::Checkbox("Only when the flash is on screen", &s.antiFlashRequireFront);
    hint("Skip the warning when the flash comes from behind you.");
    ImGui::BeginDisabled(!s.antiFlashRequireFront);
    sliderFloat("Front cone", &s.antiFlashConeDeg, 15.0f, 180.0f, "%.0f deg", sw);
    hint("Half-angle around the centre of your view: 75 deg covers anything within 75 deg of the crosshair.");
    ImGui::EndDisabled();
    sliderInt("Lead time", &s.antiFlashLeadMs, 150, 1500, "%d ms", sw);
    hint("How long the warning stays visible after the cue.");
    sliderInt("Minimum re-trigger gap", &s.antiFlashMinIntervalMs, 0, 1000, "%d ms", sw);
    hint("Repeat cues within this gap extend the warning without restarting the banner pulse.");
    ImGui::Checkbox("Banner and direction dial", &s.antiFlashBanner);
    ImGui::SameLine();
    ImGui::Checkbox("Screen edge glow", &s.antiFlashEdge);
    ImGui::SameLine();
    ImGui::Checkbox("Pulse", &s.antiFlashPulse);
    sliderFloat("Warning scale", &s.antiFlashScale, 0.6f, 1.8f, "%.2fx", sw);
    ImGui::ColorEdit4("Warning color", s.colAntiFlash,
                      ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf);
    ImGui::EndDisabled();

    section("TEST");
    if (ImGui::Button("Test warning", ImVec2(150.0f * app.uiScale, 0))) {
        app.analyzer.testAntiFlash(app.now, 0.0f);
        app.statusMessage = "Anti-flash test warning fired.";
        app.statusError.clear();
    }
    hint("Shows the warning immediately for its lead time, bypassing the front-cone test. Also Ctrl+Alt+F.");
    const AntiFlashState& af = app.analyzer.snapshot().antiFlash;
    ImGui::TextDisabled("State: %s   direction %.0f deg   triggers %u",
                        af.active ? "ACTIVE" : "idle", af.angleDeg, af.seq);
    ImGui::Spacing();
    ImGui::TextDisabled("The overlay draws the warning even when the radar overlay itself is off.\n"
                        "Stereo cannot resolve front/back, so the cone test needs 7.1 speaker layout and spatial sound off.");
}

void drawOverlayTab(App& app) {
    Settings& s = app.settings;

    section("OVERLAY WINDOW");
    ImGui::Checkbox("Enable overlay", &s.overlayEnabled);
    ImGui::Checkbox("Click-through", &s.clickThrough);
    hint("When off, drag the radar with the left mouse button to place it.");
    ImGui::TextDisabled("Ctrl+Alt+R toggles the overlay. Ctrl+Alt+C toggles click-through.");

    int monitorCount = std::max(1, GetSystemMetrics(SM_CMONITORS));
    s.monitor = std::clamp(s.monitor, 0, monitorCount - 1);
    std::vector<std::string> monitorNames;
    std::vector<const char*> monitorLabels;
    for (int i = 0; i < monitorCount; ++i) {
        monitorNames.push_back("Monitor " + std::to_string(i + 1));
        monitorLabels.push_back(monitorNames.back().c_str());
    }
    ImGui::SetNextItemWidth(220.0f * app.uiScale);
    ImGui::Combo("Monitor", &s.monitor, monitorLabels.data(), monitorCount);

    const char* corners[] = { "Top left", "Top right", "Bottom left", "Bottom right",
                              "Custom", "Crosshair (screen center)" };
    ImGui::SetNextItemWidth(220.0f * app.uiScale);
    ImGui::Combo("Position", &s.corner, corners, 6);

    if (s.corner != 4) {
        sliderInt("Horizontal offset", &s.offsetX, -200, 200, "%d px", 200.0f * app.uiScale);
        sliderInt("Vertical offset", &s.offsetY, -200, 200, "%d px", 200.0f * app.uiScale);
    } else {
        ImGui::SetNextItemWidth(200.0f * app.uiScale);
        ImGui::InputInt("Custom X", &s.customX);
        ImGui::SetNextItemWidth(200.0f * app.uiScale);
        ImGui::InputInt("Custom Y", &s.customY);
    }

    if (ImGui::Button("Move to cursor")) {
        POINT pt{};
        GetCursorPos(&pt);
        float scale = app.uiScale;
        s.corner = 4;
        s.customX = pt.x - static_cast<int>((s.radarSize + 16.0f) * scale * 0.5f);
        s.customY = pt.y - static_cast<int>((s.radarSize + 16.0f) * scale * 0.5f);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset position")) {
        s.corner = 5;
        s.offsetX = 0;
        s.offsetY = 0;
    }

    int fpsIndex = s.overlayFps >= 120 ? 2 : (s.overlayFps >= 60 ? 1 : 0);
    const char* fpsOptions[] = { "30 FPS", "60 FPS", "120 FPS" };
    ImGui::SetNextItemWidth(160.0f * app.uiScale);
    if (ImGui::Combo("Refresh rate", &fpsIndex, fpsOptions, 3)) {
        s.overlayFps = fpsIndex == 0 ? 30 : (fpsIndex == 1 ? 60 : 120);
    }

    ImGui::Spacing();
    ImGui::TextDisabled("Crosshair position centers the radar on the monitor; use Borderless / Windowed Fullscreen so the game crosshair matches.");
    ImGui::TextDisabled("Run Valorant in Borderless or Windowed Fullscreen. Exclusive fullscreen draws over the overlay.");
    ImGui::TextDisabled("The overlay never injects into the game: it is a separate topmost layered window fed by loopback audio.");
}

void drawPresetsTab(App& app) {
    Settings& s = app.settings;
    if (app.presetDirty) {
        app.presets = config::listPresets();
        app.presetDirty = false;
        if (app.selectedPreset >= static_cast<int>(app.presets.size())) app.selectedPreset = -1;
    }

    section("PRESETS");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 130.0f * app.uiScale);
    ImGui::InputText("##presetname", app.presetName, sizeof(app.presetName));
    ImGui::SameLine();
    if (ImGui::Button("Save preset")) {
        if (config::savePreset(s, app.presetName)) {
            app.statusMessage = std::string("Preset saved: ") + app.presetName;
            app.statusError.clear();
            app.presetDirty = true;
        } else {
            app.statusError = "Preset name is empty or invalid.";
        }
    }

    ImGui::BeginChild("##presetlist", ImVec2(0, 190.0f * app.uiScale), true);
    if (app.presets.empty()) {
        ImGui::TextDisabled("No presets yet.");
    } else {
        for (int i = 0; i < static_cast<int>(app.presets.size()); ++i) {
            if (ImGui::Selectable(app.presets[static_cast<size_t>(i)].c_str(), app.selectedPreset == i)) {
                app.selectedPreset = i;
                std::snprintf(app.presetName, sizeof(app.presetName), "%s", app.presets[static_cast<size_t>(i)].c_str());
            }
        }
    }
    ImGui::EndChild();

    bool hasSelection = app.selectedPreset >= 0 && app.selectedPreset < static_cast<int>(app.presets.size());
    ImGui::BeginDisabled(!hasSelection);
    if (ImGui::Button("Load selected")) {
        Settings loaded = s;
        if (config::loadPreset(loaded, app.presets[static_cast<size_t>(app.selectedPreset)])) {
            s = loaded;
            app.statusMessage = "Preset loaded.";
            app.statusError.clear();
        } else {
            app.statusError = "Could not load preset.";
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete selected")) {
        app.pendingDelete = app.presets[static_cast<size_t>(app.selectedPreset)];
        ImGui::OpenPopup("Delete preset?");
    }
    ImGui::EndDisabled();

    if (ImGui::BeginPopupModal("Delete preset?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete \"%s\"?", app.pendingDelete.c_str());
        if (ImGui::Button("Delete", ImVec2(110.0f * app.uiScale, 0))) {
            config::deletePreset(app.pendingDelete);
            app.presetDirty = true;
            app.selectedPreset = -1;
            app.statusMessage = "Preset deleted.";
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f * app.uiScale, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    section("SETTINGS FILE");
    if (ImGui::Button("Save settings now")) saveSettingsNow(app);
    ImGui::SameLine();
    if (ImGui::Button("Open config folder")) {
        ShellExecuteW(nullptr, L"open", config::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset everything")) {
        Settings def = defaultSettings();
        s = def;
        app.statusMessage = "Defaults restored.";
        app.statusError.clear();
    }
    ImGui::TextDisabled("Presets live in %%APPDATA%%\\Valoradar\\presets. Settings save on exit.");
}

void drawAboutTab(App&) {
    ImGui::PushFont(g_title);
    ImGui::TextColored(kAccent, "VALORADAR");
    ImGui::PopFont();
    ImGui::TextDisabled("Real-time directional audio overlay for Windows. Version 1.3.0.");

    section("HOW IT WORKS");
    ImGui::BulletText("WASAPI loopback captures the selected render device as float PCM.");
    ImGui::BulletText("2048-point FFT per channel, 512-sample hop (43 ms window, 10.7 ms update).");
    ImGui::BulletText("Per-band energy drives direction: discrete speaker mapping for 5.1/7.1, inter-channel amplitude balance for stereo.");
    ImGui::BulletText("A cue's bearing merges all active bands and onset frames; a centre needle and narrow block show it.");
    ImGui::BulletText("Gliding: each cue keeps an ID and spectral fingerprint; while audible, live audio steers its bearing.");
    ImGui::BulletText("The block, needle and icon ease along the shortest arc; on 7.1 a detected camera turn rotates every indicator.");
    ImGui::BulletText("Adaptive noise floor plus spectral flux triggers one indicator per transient.");
    ImGui::BulletText("Classifier labels Footstep, Gunshot, Reload, Ability, Impact and Unknown; each gets a distinct icon.");
    ImGui::BulletText("Ability subtypes: Flash, Blind, Pull, Smoke, Molly, Concuss, Reveal, Heal, Barrier, Slow, Mobility, Generic.");
    ImGui::BulletText("Gunshots anchor to the shooter's low/mid muzzle bands; ability casts anchor to the thrower and merge later effect cues.");
    ImGui::BulletText("Anti-flash warning fires from a flash-like cue inside the front cone and draws a banner, edge glow and direction dial before the effect.");
    ImGui::BulletText("Indicators fade over the configured lifetime; the overlays are layered, click-through windows.");
    ImGui::BulletText("No injection, no game memory reads, no network traffic.");

    section("LIMITS");
    ImGui::BulletText("Stereo mixes resolve left/right and approximate angle, not front/back.");
    ImGui::BulletText("7.1 needs Windows speaker configuration set to 7.1 and spatial sound disabled for full-circle gliding.");
    ImGui::BulletText("Gliding is audio-only: a finished cue holds its last bearing and fades; overlapping loud sounds can blur the bearing.");
    ImGui::BulletText("Sound classification is a band-ratio heuristic, not a trained model.");
    ImGui::BulletText("The anti-flash warning is audio-only and depends on a flash cue being audible before the effect; it is not a screen reader.");
    ImGui::BulletText("Loopback includes every app on the device. Mute music and voice chat.");
    ImGui::BulletText("Exclusive fullscreen games cover the overlay. Use borderless or windowed fullscreen.");

    section("HOTKEYS");
    ImGui::Text("Ctrl+Alt+R   toggle overlay");
    ImGui::Text("Ctrl+Alt+C   toggle click-through");
    ImGui::Text("Ctrl+Alt+D   toggle demo mode");
    ImGui::Text("Ctrl+Alt+O   focus control window");
    ImGui::Text("Ctrl+Alt+F   test anti-flash warning");

    section("BUILD");
    ImGui::PushFont(g_mono);
#if defined(__GNUC__)
    ImGui::Text("Compiler  GCC %d.%d.%d", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#elif defined(_MSC_VER)
    ImGui::Text("Compiler  MSVC %d", _MSC_VER);
#else
    ImGui::Text("Compiler  unknown");
#endif
    ImGui::Text("Built     %s %s", __DATE__, __TIME__);
    ImGui::Text("Config    %s", config::settingsPath().string().c_str());
    ImGui::PopFont();

    if (ImGui::Button("Open config folder")) {
        ShellExecuteW(nullptr, L"open", config::dataDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("Demo mode is in the header; audio capture is in the Audio tab.");
}

} // namespace

} // namespace ui
