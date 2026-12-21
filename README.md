# Valoradar

A native Windows directional sound radar for Valorant. It captures what your game plays through your speakers or headset, works out **which direction** each notable sound comes from, and shows it as a Fortnite-style compass of fading sound arcs around your crosshair — fully transparent, click-through, and drawn on top of the game — plus a live preview and full control panel in a regular desktop window.

By default the overlay is a **transparent crosshair compass**: no disc, no box, no background, nothing over the crosshair. Only coloured arcs appear at the rim around the middle of the screen, one per sound, pointing toward where it came from. A classic opaque radar disc style is also available.

It is a real native application: C++20, Win32, Direct3D 11 + Dear ImGui for the control window, GDI+ layered window (`UpdateLayeredWindow`) for the overlay, and WASAPI loopback for audio. No Python, no Electron, no injection.

```
valoradar/
  CMakeLists.txt
  README.md
  src/
    main.cpp      app shell: window, D3D11, hotkeys, main loop, lifecycle
    app.h         shared application state
    ui.h / .cpp   ImGui control panel (preview, tabs, presets, dialogs)
    audio.h / .cpp  WASAPI loopback capture + lock-free sample ring
    dsp.h / .cpp  FFT analyzer, direction finding, onsets, classification, heat
    radar.h / .cpp  radar drawing (ImGui preview + GDI+ overlay share one look)
    overlay.h / .cpp  transparent, topmost, click-through layered window
    config.h / .cpp  JSON settings and presets in %APPDATA%\Valoradar
    json.h / .cpp  small dependency-free JSON reader/writer
    common.h      Settings, events, snapshot types
  third_party/imgui  vendored Dear ImGui 1.90.9 (core + win32 + dx11)
  build/            CMake output (Valoradar.exe); not tracked
```

## Quick start

Download [**Valoradar.exe**](https://github.com/Nyeoom/valoradar/releases/latest) from the Releases page and run it, or build it yourself (see below). It is statically linked (only Windows system DLLs are imported), so the single executable is all you need.

On launch it loads `%APPDATA%\Valoradar\settings.json` (created on first exit), starts capturing the system default output device, and centers the transparent compass on the primary monitor so the arcs surround the game crosshair.

- **Header**: live/idle status, Start/Stop capture, **Demo** (synthesised indicators to try the radar without audio), **Overlay** toggle, Save settings.
- **Left panel**: live radar preview, indicator count, peak level, total events, source format.
- **Right panel**: `Audio`, `Detection`, `Appearance`, `Overlay`, `Presets`, `About` tabs.

## Hotkeys (global)

| Keys | Action |
| --- | --- |
| `Ctrl + Alt + R` | Show / hide the overlay |
| `Ctrl + Alt + C` | Toggle click-through (off = grab and drag the radar with the mouse) |
| `Ctrl + Alt + D` | Toggle demo mode |
| `Ctrl + Alt + O` | Bring the control window to the front |
| `Ctrl + S` | Save settings (when the control window is focused) |

If another application already owns a hotkey, the app reports which one failed to register in the header.

## Getting 360° sound (7.1)

The quality of direction finding depends entirely on how many channels the game outputs:

1. **Set Windows to 7.1.** Open `mmsys.cpl` → select your playback device → **Configure** → *7.1 Surround* → test and finish. (Windows Settings → System → Sound → your device → *Format* should then show 8 channels.)
2. **Turn spatial sound off.** Same device page → *Spatial sound* → **Off**. Windows Sonic / Dolby Atmos for Headphones / DTS virtualise the mix into stereo before it reaches the loopback tap, which defeats surround mapping.
3. In Valorant choose the matching audio device and any in-game setting that outputs surround (or leave it on automatic).
4. In the app, **Audio → Channel mode** can stay on **Auto**: 4+ channel devices use the full-circle speaker mapping, stereo devices use left/right.

With a true 7.1 mix, front-left, front-right, back-left, back-right, side channels and centre each map to an angle; per-band energy across the speakers gives a vector whose direction is drawn on the radar. The **Audio** tab shows every captured channel (FL, FR, FC, LFE, BL, BR, SL, SR) with live level meters so you can confirm the surround mix is arriving.

### Stereo limitation

If the device only delivers stereo (the common case for headsets), front and back cannot be distinguished: both collapse to the same left/right pan. In that mode the app shows angles between −90° and +90° only and labels the preview `STEREO`. `Stereo` channel mode on a surround device deliberately folds left/right speakers together to emulate this.

## What the radar shows

Two styles, switchable in **Appearance → Style**:

- **Crosshair compass (default)** — completely transparent. No disc, no background, no centre marker. Each sound is an arc hugging the rim of an invisible circle around the crosshair; faint optional guide rings help orientation. This is the Fortnite-like look.
- **Disc** — the classic radar: translucent filled circle, rings, sweep, centre arrow. Position it in a corner or anywhere else.

Both styles draw the same data:

- **Arcs / wedges** = detected sound transients, coloured by class, sized by intensity, direction = angle, half-width = uncertainty, fading over the configured lifetime. Newer sounds are brighter; merged repeats refresh the arc.
- **F/R/B/L ticks** (F = front/up, R = right, B = back/down, L = left), optional 90° rotation and left/right inversion for setups where the image feels mirrored.
- **Sweep** line for a radar feel (speed adjustable, can be turned off; in compass style it starts outside the crosshair area).
- **Directional heat**: a faint glow that lingers in directions that recently carried sound, so you keep a short-term sense of where activity was.
- **Class letters** (optional): `F` footstep, `G` gunshot, `R` reload, `A` ability, `?` unknown.

### Sound classes

Classification is a band-ratio heuristic, not a trained model, and is only a colour/label hint — direction is computed the same way regardless:

- **Gunshot** — strong low + high-mid energy at high level (broadband crack).
- **Reload** — mostly high-frequency energy with little low end.
- **Ability** — mid/high-mid dominated.
- **Footstep** — low-frequency dominated.
- **Unknown** — anything that does not clearly match.

Every class can be disabled (its indicators are dropped) or recoloured in **Detection → Sound classes** and **Appearance → Colors**.

## Features

**Audio**
- WASAPI loopback of any active render endpoint (or the system default), with device enumeration, refresh and auto-restart on device change.
- Handles float32/64 and PCM 16/24/32 mix formats; 1–8 channels; 44.1/48 kHz and other rates.
- Event-driven capture with polling fallback for drivers that refuse event-driven loopback.
- Channel mode: Auto / Stereo (left-right fold-down) / 7.1-multichannel.
- Master gain, per-channel meters, 64-bin log spectrum, capture status (rate, channels, buffered ms, dropped samples).
- Auto-start on launch toggle.

**Detection**
- 2048-point FFT per channel, 512-sample hop (43 ms window, 10.7 ms update at 48 kHz), Hann window.
- Six configurable bands (Sub 20–120 Hz, Low 120–400, Mid 400–1500, High-mid 1.5–4 k, High 4–10 k, Air 10–20 k): on/off, per-band gain, live level meter. Bands drive both detection and direction.
- Adaptive per-band noise floor, sensitivity, noise gate, spectral-flux onset test.
- Event merging by time window and angle, configurable lifetime and maximum indicator count.
- Directional heat map with adjustable strength and optional 90° rotation + L/R invert.

**Appearance**
- Style: transparent crosshair compass or classic disc.
- Radar diameter, number of range rings, background opacity (disc only), ring opacity, sweep on/off + speed, ticks/cardinals, class letters, heat on/off + strength.
- Colour pickers (RGBA) for ring, accent and all five sound classes; reset appearance.

**Overlay**
- Layered, per-monitor-DPI-aware, topmost, never steals focus; click-through by default.
- Crosshair position (default) centers the compass on any monitor; corner presets with pixel offsets, custom coordinates, "Move to cursor" and reset position are also available. Drag the radar directly when click-through is off (position and monitor are saved).
- Refresh rate 30 / 60 / 120 FPS.

**Presets & persistence**
- Save, load and delete named presets (`%APPDATA%\Valoradar\presets\<name>.json`).
- Settings auto-save on exit and on demand; Reload settings; Reset everything; Open config folder.

**Demo mode**
- Synthesises realistic random events, heat, meters and spectrum so you can evaluate the look and tune settings without launching the game or capturing audio.

## Building from source

Requirements: Windows 10/11 x64, CMake ≥ 3.20, a C++20 compiler. Dependencies are vendored, nothing is downloaded at configure time.

### MSVC (Visual Studio 2022 Build Tools or IDE)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

### MinGW-w64 + Ninja

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_CXX_COMPILER=C:/path/to/mingw64/bin/g++.exe `
      -DCMAKE_MAKE_PROGRAM=C:/path/to/ninja.exe
cmake --build build
```

> MinGW note: put the toolchain at a path **without spaces** (e.g. `C:\mingw64`). The GNU linker fails on object paths containing spaces such as `...\Default Project\...`. MSVC does not have this restriction.

The result is `build\Valoradar.exe` (or `build\Release\Valoradar.exe` for the MSVC generator). MinGW builds are linked with `-static -static-libgcc -static-libstdc++`.

## Files

| Path | Purpose |
| --- | --- |
| `%APPDATA%\Valoradar\settings.json` | All settings; written on exit and with Save settings |
| `%APPDATA%\Valoradar\presets\*.json` | Named presets |

## How it works

1. `AudioCapture` opens the chosen render endpoint with `AUDCLNT_STREAMFLAGS_LOOPBACK`, requests the shared mix format and pushes interleaved float samples into a lock-free single-producer/single-consumer ring buffer.
2. `Analyzer::process` drains the ring on the UI/overlay thread, keeps a sliding 2048-sample window per channel, and advances by 512 samples per hop. Each channel gets a windowed FFT; power is summed into the six bands.
3. For every band the direction is computed from speaker geometry: the energy-weighted vector sum of the speaker unit vectors for multichannel layouts (from the channel mask), or the left/right inter-channel level difference for stereo. Rotate/invert are applied here.
4. An adaptive per-band baseline tracks the noise floor. When a band jumps above the baseline by a sensitivity-scaled margin, exceeds the noise gate and shows positive flux, the strongest band spawns an event (or refreshes an existing nearby one within the merge window/angle). The event inherits that band's direction, a loudness-derived intensity and an uncertainty half-width.
5. Events fade over their lifetime and are drawn by the same routine shape in two renderers: Dear ImGui's draw list for the preview and GDI+ into a 32-bpp premultiplied ARGB bitmap which is pushed to the layered overlay window with `UpdateLayeredWindow`.

No game process is opened, no memory is read and no network traffic is generated — the app only listens to the Windows audio render endpoint.

## Notes and limitations

- **Loopback captures everything** played on that device: game, music, voice chat, browser. Mute music and chat for clean cues. Other people's voice chat in Valorant is *not* positional and will appear as extra sound.
- **Exclusive fullscreen covers the overlay.** Run Valorant in Borderless / Windowed Fullscreen so the topmost layered window can draw over it.
- **Stereo cannot resolve front/back**; see above. Some games downmix their own audio to stereo even on 7.1 Windows configurations — if all channels light up identically, the game is not outputting surround.
- **Classification is heuristic** and may mislabel, especially with music or overlapping sounds. Turn it off or hide classes you do not trust.
- **Overlay over anti-cheat games:** the overlay is an ordinary external topmost window and does not inject into or hook the game. Riot's third-party policy still applies to overlays in general — use at your own discretion; this project is not affiliated with or endorsed by Riot Games. Valorant is a trademark of Riot Games, Inc.
- Peak level is uncalibrated band power in dB, useful for comparing loudness rather than as dBFS.
- The control window is rendered with Direct3D 11 (WARP software fallback is used automatically if no hardware device is available).

## Third-party

- [Dear ImGui](https://github.com/ocornut/imgui) v1.90.9 (MIT), vendored under `third_party/imgui`.
- Segoe UI and Consolas are loaded from `C:\Windows\Fonts` when present; ImGui's built-in font is the fallback.
