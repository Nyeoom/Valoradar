# Valoradar

A native Windows directional sound radar for Valorant. It captures what your game plays through your speakers or headset, works out **which direction** each notable sound comes from, labels **what kind of sound it is**, and shows it as a Fortnite-style compass of narrow fading sound blocks and icons around your crosshair — fully transparent, click-through, and drawn on top of the game — plus a live preview and full control panel in a regular desktop window.

By default the overlay is a **transparent crosshair compass**: no disc, no box, no background, nothing over the crosshair. Only narrow coloured blocks with a precision needle and a glyph icon appear at the rim around the middle of the screen, one per sound, pointing toward where it came from. A classic opaque radar disc style is also available.

New in **v1.4.0**:

- **Duplicate-free indicator refresh** — an ongoing sound now keeps **one** indicator instead of stacking a new one every time it is detected again. A second merge tier in `spawnOrMerge` recognises the same ongoing source across a per-class refresh window: footstep cadence (650 ms), gunfire bursts (500 ms), reload handling (1.1 s) and sustained ability loops (900 ms). A re-detected cue slides the existing indicator to the latest bearing, refreshes its lifetime/intensity and blends its spectral profile. Footsteps re-associate across up to 100° of bearing change between steps (a walking enemy or a quick turn) and slide to the new bearing as one icon; gunfire and reloads use 60°, while opposite sides (such as alternating left/right steps) still get their own indicators. Ability refreshes use 45° and additionally require the same subtype and anchor role, so an effect cue can never capture a thrower anchor.
- **Impulsiveness-aware classification** — the analyzer now measures peak onset flux (the largest single-hop dB jump across the onset window) and passes it to the classifier as an extra feature. It lets the gunshot gate recognise two shapes the old spectral window missed without turning sustained sounds into gunshots: a low-dominant **heavy-weapon boom** with a crack in the upper bands (previously misread as a footstep) and a high, airy **distant crack** with only a trace of low end (previously misread as reload or an ability). Both widened paths require a sharp impulsive onset and a loud peak; the same spectra rising slowly keep their soft class, and airy tonal pops (flash) and dry metallic clicks (reload) are explicitly protected. The footstep window also covers reverberant steps just past the old centroid limit.
- **No new settings** — audio format, detection, anchoring, anti-flash, appearance, overlay, config files and presets are unchanged and fully compatible with v1.3.0.

Introduced in **v1.3.0** and still included:

- **Gliding direction indicators** — indicators no longer sit at the bearing where they appeared. While a cue is still audible, its block, needle and icon **slide continuously around the compass** as the view turns, matching the live mix instead of being reprinted at a new angle. Each indicator keeps a stable identity and a spectral fingerprint from its onset; live frames are matched against that fingerprint so an unrelated sound cannot drag an older indicator. The measured bearing updates every analysis hop (10.7 ms) and the rendered bearing eases toward it along the shortest arc with a ~55 ms time constant, so motion stays continuous at the overlay's refresh rate and wraps smoothly through 0°/360°.
- **Whole-ring rotation on 7.1** — in a discrete surround mix, a change in a playing source's bearing is the camera turning, so every visible indicator (including thrower anchors) rotates with it, while anchored blocks still keep their world direction. In stereo only the matched indicator follows the (folded) pan.
- **Demo camera scan** — demo mode now simulates the camera slowly scanning left and right (±26°), so every demo indicator visibly glides around the ring without launching the game. World angles for the demo's Flash anchors and Impact cue are preserved.

Introduced in **v1.2.0** and still included:

- **Pinpoint blocks** — the directional blocks are a few degrees wide instead of broad arcs. Each cue's half-width is measured from its own frame-to-frame spread (typically 1.5–3° on 7.1, ~3–5° on stereo), and a bright **precision needle** with a white-hot core and a rim arrow marks the exact bearing on every indicator. **Appearance → Indicators** adds a **Block width** slider (0.5×–3.0×, default 1.00× pinpoint) and a **Precision needle** toggle if you prefer a softer look.
- **Sharper direction finding** — a cue's bearing is combined across every enabled band that carries it (within 25 dB of the loudest) and across its onset frames with an energy-weighted circular mean. 7.1 uses a power-weighted vector sum of the speaker geometry, so sounds between two speakers land on the true inter-speaker bearing; stereo now uses the inter-channel **amplitude** balance `(R − L)/(R + L)` instead of a squared-power ratio, which stops angled cues from overshooting. Gunshot muzzle averaging weights each band by its actual energy.

Introduced in **v1.1.0** and still included:

- **Sound-class icons** — every trigger draws a distinct glyph: footstep, gunshot, reload, bullet whiz/impact, and a dedicated icon per ability subtype (flash, blind, pull, smoke, molly, concuss, reveal, heal, barrier, slow, mobility, generic). Two styles: coloured badge + dark glyph, or glyph only with a drop shadow.
- **Ability sub-classification** — abilities are labelled into 12 subtypes, each individually toggleable and recolourable. `Smoke` and `Impact` are hidden by default.
- **Origin anchoring** — gunshots point at the **shooter's muzzle**, not at where the bullet whizzed past; ability casts anchor on the **thrower** and later effect cues (detonation, landing, blinding light) merge back into that anchor instead of spawning a second marker.
- **Pre-flash anti-flash warning** — a `FLASH INCOMING` banner, screen-edge glow and direction dial appear from the flash cue **before the effect pops**, and only when the flash would land inside your front view cone.

It is a real native application: C++20, Win32, Direct3D 11 + Dear ImGui for the control window, GDI+ layered windows (`UpdateLayeredWindow`) for the overlay and warning, and WASAPI loopback for audio. No Python, no Electron, no injection.

```
valoradar/
  CMakeLists.txt
  README.md
  src/
    main.cpp        app shell: window, D3D11, hotkeys, main loop, lifecycle
    app.h           shared application state
    ui.h / .cpp     ImGui control panel (preview, tabs, presets, dialogs)
    audio.h / .cpp  WASAPI loopback capture + lock-free sample ring
    classifier.h/.cpp  spectral features, ability profiles, sound class heuristic
    dsp.h / .cpp    FFT analyzer, direction finding, onsets, anchoring, anti-flash trigger, heat
    radar.h / .cpp  radar and icon drawing (ImGui preview + GDI+ overlay share one look)
    overlay.h / .cpp  transparent, topmost, click-through radar and anti-flash layered windows
    config.h / .cpp  JSON settings and presets in %APPDATA%\Valoradar
    json.h / .cpp   small dependency-free JSON reader/writer
    common.h        Settings, events, snapshot types
  tests/
    tests.cpp       headless regression tests (ValoradarTests.exe)
  third_party/imgui  vendored Dear ImGui 1.90.9 (core + win32 + dx11)
  build/            CMake output (Valoradar.exe, ValoradarTests.exe); not tracked
```

## Quick start

Download [**Valoradar.exe**](https://github.com/Nyeoom/valoradar/releases/latest) from the Releases page and run it, or build it yourself (see below). It is statically linked (only Windows system DLLs are imported), so the single executable is all you need.

On launch it loads `%APPDATA%\Valoradar\settings.json` (created on first exit), starts capturing the system default output device, and centers the transparent compass on the primary monitor so the arcs surround the game crosshair.

- **Header**: live/idle status, Start/Stop capture, **Demo** (synthesised tour of every class, ability and the anti-flash warning), **Overlay** toggle, Save settings.
- **Left panel**: live radar preview, indicator count, peak level, total events, source format.
- **Right panel**: `Audio`, `Detection`, `Anti-Flash`, `Appearance`, `Overlay`, `Presets`, `About` tabs.

## Hotkeys (global)

| Keys | Action |
| --- | --- |
| `Ctrl + Alt + R` | Show / hide the overlay |
| `Ctrl + Alt + C` | Toggle click-through (off = grab and drag the radar with the mouse) |
| `Ctrl + Alt + D` | Toggle demo mode |
| `Ctrl + Alt + O` | Bring the control window to the front |
| `Ctrl + Alt + F` | Fire a test anti-flash warning (front, 0°) |
| `Ctrl + S` | Save settings (when the control window is focused) |

If another application already owns a hotkey, the app reports which one failed to register in the header.

## Getting 360° sound (7.1)

The quality of direction finding depends entirely on how many channels the game outputs:

1. **Set Windows to 7.1.** Open `mmsys.cpl` → select your playback device → **Configure** → *7.1 Surround* → test and finish. (Windows Settings → System → Sound → your device → *Format* should then show 8 channels.)
2. **Turn spatial sound off.** Same device page → *Spatial sound* → **Off**. Windows Sonic / Dolby Atmos for Headphones / DTS virtualise the mix into stereo before it reaches the loopback tap, which defeats surround mapping.
3. In Valorant choose the matching audio device and any in-game setting that outputs surround (or leave it on automatic).
4. In the app, **Audio → Channel mode** can stay on **Auto**: 4+ channel devices use the full-circle speaker mapping, stereo devices use left/right.

With a true 7.1 mix, front-left, front-right, back-left, back-right, side channels and centre each map to an angle; the power-weighted vector across active bands gives a bearing that draws inside the speaker circle between those channels, not just on discrete speaker slots. The **Audio** tab shows every captured channel (FL, FR, FC, LFE, BL, BR, SL, SR) with live level meters so you can confirm the surround mix is arriving.

### Stereo limitation

If the device only delivers stereo (the common case for headsets), front and back cannot be distinguished: both collapse to the same left/right pan. In that mode the app shows angles between −90° and +90° only and labels the preview `STEREO`. `Stereo` channel mode on a surround device deliberately folds left/right speakers together to emulate this. The anti-flash front-cone test and full-circle gliding need 7.1 for the same reason: in stereo the matched indicator can only slide along the left/right arc.

## What the radar shows

Two styles, switchable in **Appearance → Style**:

- **Crosshair compass (default)** — completely transparent. No disc, no background, no centre marker. Each sound is a thin block hugging the rim of an invisible circle around the crosshair with its icon on the rim; faint optional guide rings help orientation. This is the Fortnite-like look.
- **Disc** — the classic radar: translucent filled circle, rings, sweep, centre arrow. Position it in a corner or anywhere else.

Both styles draw the same data:

- **Arcs / blocks** = detected sound transients, coloured by class (or ability subtype), sized by intensity, direction = measured angle, half-width = measured angular spread (a few degrees), fading over the configured lifetime. Newer sounds are brighter; merged repeats refresh the block. The block slides smoothly around the ring as the view turns while its sound is still audible.
- **Precision needle** — a bright radial line with a white-hot core and an outward arrowhead on the rim at the exact bearing, drawn on every indicator so a narrow block reads as a pinpoint direction. Toggle in **Appearance → Indicators**. **Block width** scales the block itself 0.5×–3.0× (default 1.00×). Block, needle, icon and class letter all move together on the eased bearing.
- **Icons** — Fortnite-style glyphs drawn on each indicator. Style **Coloured badge + dark glyph** (default) puts the glyph in a class-coloured round badge; **Glyph only (drop shadow)** draws the bare glyph with a soft shadow so the arc colour carries the class. **Icon size** scales them 0.6×–1.8×. Turn icons off in **Appearance → Icons**.
- **F/R/B/L ticks** (F = front/up, R = right, B = back/down, L = left), optional 90° rotation and left/right inversion for setups where the image feels mirrored.
- **Sweep** line for a radar feel (speed adjustable, can be turned off; in compass style it starts outside the crosshair area).
- **Directional heat**: a faint glow that lingers in directions that recently carried sound, so you keep a short-term sense of where activity was.
- **Class letters** (optional): `F` footstep, `G` gunshot, `R` reload, `A` ability, `?` unknown — useful alongside or instead of icons.

### Gliding indicators

Fortnite's sound indicators rotate around you as you move your view; Valoradar's now do the same, using only audio:

- **Stable identity and fingerprint.** Every cue gets a stable ID and a normalised six-band spectral profile from its onset. Each analysis frame (10.7 ms hop) the live band profile and measured bearing are compared with the active indicators. The newest indicator whose profile matches (cosine similarity, with a relaxed test for decaying tails) is steered to the live bearing; repeated onsets of the same cue refresh its fingerprint. An unrelated sound has a different spectrum, so it does not drag older blocks — and a fresh onset is protected for two hops while it is being classified.
- **Smooth shortest-arc glide.** The matched target is lightly smoothed per hop and the rendered bearing follows it with an exponential ease (time constant ~55 ms) along the shortest arc, advanced on every control tick. Wrapping through 0°/360° is continuous, and the renderer draws the eased bearing, so motion is smooth even between analysis frames.
- **Camera turns on 7.1.** In a discrete multichannel mix, a source's speaker bearing changes as a rigid rotation when the camera turns. When the matched cue shifts, every other visible indicator and thrower anchor rotates by the same increment. Anchored blocks therefore stay pinned to their world direction while sliding around your ring with the view; the effect cue may drive rotation but never drags the thrower anchor to the detonation point.
- **What happens when the sound stops.** Audio-only means there is no camera-orientation source independent of sound. A cue's indicator follows the live mix for as long as that cue is audible (including its tail), and in 7.1 any later playing cue's turn detection keeps rotating every visible indicator. Once a cue has completely stopped and nothing else is being tracked, its indicator holds its last bearing and fades over the indicator lifetime; it cannot know which way you turned after the sound ended.
- **Stereo.** Stereo folds the pan onto a single left/right axis, so the matched indicator can only glide along that front arc; unrelated indicators do not rotate. Full-circle gliding needs **7.1 + spatial sound off**, like direction finding itself. Overlapping loud sounds can blur the live bearing while both are audible, since there is no source separation.
- **See it without the game.** Demo mode simulates a camera scanning left and right (±26° over a 6.5 s period), so every cue slides around the ring while its world angle (Flash anchors, Impact) stays fixed.

### Sound classes

Classification is a band-ratio heuristic, not a trained model, and is a colour/icon hint — direction is computed the same way regardless. Every class can be disabled (its indicators are dropped) or recoloured in **Detection → Sound classes** and **Appearance → Colors**.

| Class | Icon | How it is recognised (cue from the shooter's perspective) |
| --- | --- | --- |
| **Footstep** | boot print | Low-frequency dominated, low spectral centroid, little air energy; soft (slow) onset keeps a low-dominant boom out of the gunshot paths |
| **Gunshot** | pistol | Loud broadband crack with strong low + high energy; sharp impulsive onset also catches low-dominant heavy-weapon booms and airy distant cracks |
| **Reload** | circular arrows | High-frequency dominated, flatter spectrum, little low end |
| **Ability** | per subtype | Mid / high-mid dominated with a match to one of the ability profiles; subtype icon shown |
| **Bullet whiz / impact** | impact burst | Pure high-frequency transient right after a gunshot with almost no low energy; **hidden by default** |
| **Unknown** | question mark | Anything that does not clearly match |

### Ability subtypes

Each ability cue is matched to the nearest of 11 spectral profiles (or `Generic` when none is close):

| Subtype | Icon | Subtype | Icon |
| --- | --- | --- | --- |
| **Flash** | starburst | **Concuss** | spiral / dizzy |
| **Blind** | eye with slash | **Reveal** | eye / scan |
| **Pull** | inward arrows | **Heal** | plus |
| **Smoke** | cloud (hidden by default) | **Barrier** | wall |
| **Molly / fire** | flame | **Slow** | snowflake |
| **Mobility** | sprint chevrons | **Generic** | spark |

Every subtype has its own checkbox in **Detection → Ability subclasses** (plus All / Hide all / Default buttons) and its own colour in **Appearance → Colors → Ability subclass colors**. Disabling a subtype drops only those cues; the `Ability` class stays on for the others.

### Origin anchoring

Real game audio is a mix of cues from different places; the direction that matters is where the *source* is, not where the sound ends up.

- **Gunshots point at the shooter.** The muzzle boom lives in the low and low-mid bands; the crack and bullet whiz are brighter and can smear toward another direction. The gunshot's angle is the energy-weighted circular mean of **muzzle bands 0..N** (default `N = 2`: Sub + Low + Mid; range 0–4). Turn *Gunshots point at the shooter* off to use the full-spectrum direction instead.
- **Bullet whiz / impact is suppressed after a gunshot.** High-frequency-only transients arriving within **Impact suppression** (default 450 ms, range 100–1000 ms) of a gunshot are labelled `Impact` instead of a new sound. Because the `Bullet whiz / impact` class is off by default they do not draw a misleading second indicator; enable the class to see them at their own angle.
- **Abilities point at the thrower.** The first cast cue of an ability anchors an indicator at the caster's direction. Later cues within the **Effect chain window** (default 900 ms, range 150–2500 ms) that match the same cast are merged into that anchor: the marker stays on the thrower and the chain is marked as having its effect merged. With **Suppress separate effect cues** on (default), effect cues (detonation, landing, blinding light) never draw at their own location. Turn it off to also draw the effect as a separate indicator; turn *Abilities point at the thrower* off to treat every cue as an independent sound. Anchors glide with the camera like any indicator, staying at the thrower's world bearing rather than jumping to the effect.

### Pre-flash anti-flash warning

Flashbangs and blinds blind you *after* their effect cue, so the warning is driven by the sound cue that precedes the pop, using only audio:

- **Front-cone test** — the warning fires only if the flash direction is inside the front cone around the centre of your view. Default **±75°** (range 15–180°). A cone of 75° covers anything within 75° of the crosshair; a flash behind or beside you is ignored by default.
- **Trigger on the cast cue** (default) — the first cast cue of a Flash/Blind chain can raise the warning by itself; turn it off to wait for the follow-up effect cue. **Include Blind cues** also warns on cues classified as `Blind`.
- **Timing** — the warning stays visible for **Lead time** (default 450 ms, range 150–1500 ms), fading in at the start and out near the end. Repeat cues within **Minimum re-trigger gap** (default 200 ms) extend the warning and restart the pulse instead of stacking.
- **What is drawn** on a separate click-through, topmost layered window (`SoundRadarAntiFlash`) on the selected monitor, even while the radar overlay itself is toggled off:
  - a rounded **banner** top-centre with the title `FLASH INCOMING`, the subtext *"Look away or turn from the flash before it pops"*, a countdown bar, and a **direction dial** whose arrow points along the flash angle (0° = up/front) with a numeric degree readout;
  - a **screen-edge glow** around the whole monitor in the warning colour, pulsing on trigger;
  - optional **Pulse** (the whole warning can be static if disabled), **Banner and direction dial** and **Screen edge glow** toggles, **Warning scale** (0.6×–1.8×) and a **Warning colour** picker.
- **Test** — the **Anti-Flash → Test warning** button and `Ctrl + Alt + F` fire a front (0°) test warning regardless of the enabled state or cone so you can tune the look. Demo mode also plays a synthetic flash cast to exercise the real trigger path.

Because the cone test relies on knowing whether a sound is in front of or behind you, it only works properly with a **7.1 speaker layout and spatial sound off** (see above). Stereo collapses front and back to the same pan, so a rear flash can test as inside the cone. The warning is a heuristic audio cue, not a screen reader: if the game emits no audible cast cue before the flash, no warning can be produced.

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
- Adaptive per-band noise floor, sensitivity, noise gate, spectral-flux onset test with deferred classification so the cue's full envelope is measured.
- **Sound classes**: enable/disable and colour each of the six classes; **Ability subclasses**: 12 individual toggles with All / Hide all / Default; **Origin anchoring**: shooter anchoring + muzzle band limit, impact suppression window, thrower anchoring, effect suppression and chain window.
- Event merging by time window and angle, configurable lifetime and maximum indicator count.
- **Pinpoint direction**: per-frame bearing from all active bands (multichannel power-weighted speaker vector sum, or stereo amplitude balance), accumulated with an energy-weighted circular mean across the onset and deferred frames; block half-width comes from the measured frame-to-frame spread.
- **Gliding indicators**: stable per-cue IDs and onset spectral profiles; the live mix steers the matching indicator's bearing while it is audible, shortest-arc exponential easing renders the motion, and on 7.1 detected camera turns rotate the whole ring. No camera or game-memory access is involved.
- Directional heat map with adjustable strength and optional 90° rotation + L/R invert.

**Anti-Flash**
- Enable toggle, Include Blind cues, Trigger on the cast cue, Only when the flash is on screen, Front cone half-angle, Lead time, Minimum re-trigger gap, Banner and direction dial / Screen edge glow / Pulse toggles, Warning scale, Warning colour, Test warning button and live state readout.

**Appearance**
- Style: transparent crosshair compass or classic disc.
- Radar diameter, number of range rings, background opacity (disc only), ring opacity, sweep on/off + speed, ticks/cardinals, class letters.
- **Indicators**: Precision needle on/off, Block width 0.5×–3.0×.
- **Icons**: Sound icons on/off, Icon style (coloured badge + dark glyph / glyph only with drop shadow), Icon size.
- Directional heat on/off + strength, 90° rotation, invert left/right.
- Colour pickers (RGBA) for ring, accent, every sound class, all 12 ability subtypes, bullet whiz/impact and the anti-flash warning colour; Reset appearance.

**Overlay**
- Layered, per-monitor-DPI-aware, topmost, never steals focus; click-through by default.
- Crosshair position (default) centers the compass on any monitor; corner presets with pixel offsets, custom coordinates, "Move to cursor" and reset position are also available. Drag the radar directly when click-through is off (position and monitor are saved).
- Refresh rate 30 / 60 / 120 FPS.

**Presets & persistence**
- Save, load and delete named presets (`%APPDATA%\Valoradar\presets\<name>.json`).
- Settings auto-save on exit and on demand; Reload settings; Reset everything; Open config folder.

**Demo mode**
- Runs a looping synthetic tour that covers every sound class, ability subtype, shooter/thrower anchoring and a flash cast that exercises the real anti-flash trigger — so you can evaluate the look and tune settings without launching the game or capturing audio. A simulated camera scans left and right (±26°) so indicators visibly glide around the compass, and the demo still verifies Flash anchor and Impact world angles.

## Settings file

`%APPDATA%\Valoradar\settings.json` stores everything. v1.4.0 adds no new keys (indicator refresh and flux-assisted classification are always on), and v1.3.0 added none either (gliding is always on). v1.2.0 added `radar.indicatorWidth` (0.5–3.0, default 1.0) and `radar.indicatorNeedle` (default true). v1.1.0 added:

| Section | Keys |
| --- | --- |
| `detection` | `classEnabled[6]`, `abilityEnabled[12]`, `gunshotShooterOnly`, `gunshotDirBandMax`, `impactSuppressMs`, `abilityThrowerAnchor`, `abilitySuppressEffects`, `abilityChainMs` |
| `antiFlash` | `enabled`, `includeBlind`, `triggerOnCast`, `requireFront`, `coneDeg`, `leadMs`, `minIntervalMs`, `banner`, `edge`, `pulse`, `scale` |
| `radar` | `icons`, `iconStyle` (0 badge / 1 glyph-only), `iconScale` |
| `colors` | `abilities[12]`, `impact`, `antiFlash` |

Older v1.0 and v1.1 configs load cleanly: missing keys take their defaults (so an existing config gets the pinpoint blocks and needle automatically), and a legacy `colors.ability` entry is migrated to the `Generic` ability colour.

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

### Regression tests

`ValoradarTests.exe` is built alongside the app (target `ValoradarTests`, sources in `tests/tests.cpp`). It is a headless console program that feeds synthetic cues through the real classifier, analyzer, anchoring logic, anti-flash trigger, demo tour and config serializer:

```powershell
.\build\ValoradarTests.exe
```

Expected output ends with `215 checks, 0 failed`.

## Files

| Path | Purpose |
| --- | --- |
| `%APPDATA%\Valoradar\settings.json` | All settings; written on exit and with Save settings |
| `%APPDATA%\Valoradar\presets\*.json` | Named presets |

## How it works

1. `AudioCapture` opens the chosen render endpoint with `AUDCLNT_STREAMFLAGS_LOOPBACK`, requests the shared mix format and pushes interleaved float samples into a lock-free single-producer/single-consumer ring buffer.
2. `Analyzer::process` drains the ring on the UI/overlay thread, keeps a sliding 2048-sample window per channel, and advances by 512 samples per hop. Each channel gets a windowed FFT; power is summed into the six bands.
3. For every band the direction is computed from speaker geometry: the power-weighted vector sum of the speaker unit vectors for multichannel layouts (from the channel mask), or the left/right inter-channel amplitude balance `(R − L)/(R + L)` for stereo. Rotate/invert are applied here.
4. An adaptive per-band baseline tracks the noise floor. When a band jumps above the baseline by a sensitivity-scaled margin, exceeds the noise gate and shows positive flux, an onset is queued and classified two hops later so its full envelope is available. Across the onset and deferred frames a per-frame direction is estimated from every enabled band within 25 dB of the loudest (multichannel: per-channel power vectors; stereo: summed L/R amplitudes), then combined into one bearing with an energy-weighted circular mean. The mean resultant length gives the angular spread that sizes the rendered block (clamped narrow: 1.5–5° multichannel, 2.8–9° stereo). The classifier (`classifier.cpp`) extracts spectral features — centroid, flatness, low/high/air energy ratios, peak level — plus the peak onset flux measured across the onset window, and routes the cue to Footstep, Gunshot, Reload, Impact, Unknown, or Ability (matched to the nearest of 11 ability profiles, else Generic). Peak flux qualifies the widened heavy-weapon and distant-crack gunshot paths while the core spectral gate remains unchanged.
5. Events are spawned or merged in `spawnOrMerge`, subject to `classEnabled` / `abilityEnabled`; each gets a monotonically increasing stable ID and a normalised band-energy profile. Merging has two tiers: a rapid same-transient window (`mergeMs`, 70 ms) and a per-class ongoing-source refresh window (footsteps 650 ms, gunfire 500 ms, reload 1.1 s, abilities 900 ms) within 45°, so a cadence, burst or sustained loop refreshes one indicator instead of stacking duplicates while separate bearings stay separate. Gunshots compute their angle from the muzzle bands and remember it so shorter impacts within the suppression window are labelled `Impact` instead of spawning a fresh gunshot. Ability cues maintain a chain: the first cast cue anchors the event, later matching cues inside the chain window refresh that anchor and mark the effect as merged (or spawn an effect event when suppression is off).
6. Every analysis frame, `trackLiveDirection` computes the live band profile and bearing. Each active indicator with a non-zero profile is scored by cosine similarity (plus an energy-containment relaxation for decaying tails) and filtered by anchoring rules; the newest matching indicator is pulled toward the live bearing with light hop-rate smoothing. Because a camera turn rotates a discrete 7.1 mix rigidly, the same increment is applied to every other visible indicator and anchor chain. On each control tick, `advanceGlides` eases every rendered bearing toward its measured bearing along the shortest arc with exponential smoothing (τ = 55 ms); the renderers draw that eased bearing, so the block, needle, icon and label slide together. Demo mode feeds the same glide with a simulated camera yaw instead of audio.
7. A flash-like cast (or effect, depending on `antiFlashTriggerOnCast`) checks the front cone around 0° and raises `AntiFlashState` with the cue angle, lead time and pulse sequence. `publishAntiFlash` expires it after its lead time.
8. Events fade over their lifetime and are drawn by the same code in two renderers: Dear ImGui's draw list for the preview, and GDI+ into 32-bpp premultiplied ARGB bitmaps pushed to layered windows with `UpdateLayeredWindow` — the radar overlay and the anti-flash banner/edge-glow window (which is shown only while a warning is active).

No game process is opened, no memory is read and no network traffic is generated — the app only listens to the Windows audio render endpoint.

## Notes and limitations

- **Loopback captures everything** played on that device: game, music, voice chat, browser. Mute music and chat for clean cues. Other people's voice chat in Valorant is *not* positional and will appear as extra sound.
- **Exclusive fullscreen covers the overlay.** Run Valorant in Borderless / Windowed Fullscreen so the topmost layered windows can draw over it.
- **Stereo cannot resolve front/back**; see above. Some games downmix their own audio to stereo even on 7.1 Windows configurations — if all channels light up identically, the game is not outputting surround. The anti-flash front-cone test needs true 360° direction to avoid warning on rear flashes.
- **Gliding needs a playing cue.** There is no camera or game-memory source, so an indicator can only follow a turn while its sound (or, on 7.1, some other matched playing sound) is audible. Once a cue has fully stopped, its indicator has no way to know which way you turned afterwards; it holds its last bearing and fades. Brief one-shot cues glide during their short audible tail only. Full-circle gliding also needs 7.1 with spatial sound off; stereo glides along the left/right arc only.
- **Classification and anchoring are heuristics** and may mislabel or mis-anchor, especially with music, voice chat or overlapping sounds. Disable classes/subtypes you do not trust, or turn classification off. The anti-flash warning is audio-only and not a screen reader — it can only fire when a flash cast cue is actually audible before the effect. Live bearing tracking is also a heuristic: loud overlapping cues can blend the measured direction, and a moving source can look like a small camera turn.
- **Enemy vs ally utility cannot be told apart from audio alone.** Both teams play the same ability cues with the same sound assets, and the mix carries no team or source tag. An indicator can identify the ability subtype and direction, but never whose utility it is; no audio-only heuristic can change that.
- **Overlay over anti-cheat games:** the overlays are ordinary external topmost windows and do not inject into or hook the game. Riot's third-party policy still applies to overlays in general — use at your own discretion; this project is not affiliated with or endorsed by Riot Games. Valorant is a trademark of Riot Games, Inc.
- Peak level is uncalibrated band power in dB, useful for comparing loudness rather than as dBFS.
- The control window is rendered with Direct3D 11 (WARP software fallback is used automatically if no hardware device is available).

## Third-party

- [Dear ImGui](https://github.com/ocornut/imgui) v1.90.9 (MIT), vendored under `third_party/imgui`.
- Segoe UI and Consolas are loaded from `C:\Windows\Fonts` when present; ImGui's built-in font is the fallback.
