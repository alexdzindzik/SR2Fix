# SR2Fix technical notes

**English** | [Português (Brasil)](tecnico.pt-BR.md)

How each fix works, what was measured and how to undo it, by topic. Measurements come from a single PC. The Portuguese version is the original development log and keeps more test detail.

In-game test scripts, analysis tools, and the `research/` and `reports/` folders are not part of the public repository. They depend on the development PC or show game content.

## Structure

```
src/proxy    dinput8.dll proxy
src/core     phased startup, config, log, crash handler, patch core
src/hooks    IAT hook
src/fixes    one fix per file
src/shaders  our own shaders (HLSL)
src/util     system information, SHA-256
config/      sr2fix.ini (Portuguese) and sr2fix.en.ini (English)
tests/       automated tests
tools/       installer and generators of optional files
```

The fix starts in two phases. In `DllMain`: config, log, crash handler and IAT hooks. On the game's first call to `Direct3DCreate9` or `DirectInput8Create`, when the game code is already loaded: signatures and in-memory patches. A patch is applied only when its signature has exactly one match; otherwise the log says so and the original behavior stays. When the game calls `ExitProcess`, the session summaries go to the log; `DLL_PROCESS_DETACH` does nothing.

## Timing and frame pacing

### Game clock (`[Timing]`)
- The function at `0xBF9BA0` reads the performance counter frequency (QPF) and stores QPF/1,000 and QPF/1,000,000 using integer division. About 60 places use the results. If QPF is not a multiple of 1 MHz, truncation makes the game run faster (3,579,545 Hz gives +19%).
- `Enabled=1` makes the game see QPF = 10 MHz with the counter converted to the same scale (`src/fixes/qpc_math.h`). It has no effect when QPF is already a multiple of 1 MHz.

### FPS limiter (`[FrameLimit]`)
- In the `IDirect3DDevice9::Present` hook, each frame waits for its deadline. The deadline advances exactly 1/fps from the previous one, so the pace does not drift. If a frame is late by more than a full period, the pace restarts from now, without a burst.
- It waits on a high-resolution Windows timer (Windows 10 1803+) until 1 ms before the deadline, then spins briefly.
- Measured in the menu: 83 to 93 FPS with a 1.3 ms deviation without it; 60.0 FPS with 0.00 ms with it. Frame time is measured when the frame is handed to D3D, not on screen.
- `StatsSeconds=N` logs average, median, p99, minimum, maximum, deviation and spikes every N seconds.

### Pauses removed (`[Performance]`)
- **`RemoveGameSleep`:** after `Present`, if the previous frame ran above 35 FPS, the game sleeps `(1/35 s - frame time) / 2`. That caps it near 75-83 FPS and pushes heavy frames below 60. The call is found by AOB and replaced by a function that does not sleep. Measured on the street without a limit: 74 -> 116 FPS. The same option removes two fixed 30 ms pauses in the main menu (`0x68C716`, `0xD20E5C`) and, on the GOG executable, an empty loop of 16,777,216 iterations after each `Present`.
- **`BackgroundFullSpeed`:** without focus the game calls `Sleep(50)` every loop. Measured: 16.7 -> 60.0 FPS in the background.
- **`FastSync`:** the game thread waits for the render thread in `Sleep(1)` steps. Our wait checks the same condition in a short spin for 0.3 ms and then in 0.5 ms steps, up to 2 ms per call. Measured: 112 -> 142 FPS without a limit.
- **`FastWorkers`:** worker threads check the empty job queue in 0.5 ms steps instead of `Sleep(1)`. Measured: about 145 -> 168 FPS without a limit, at a cost of about 25% of one core with the 60 FPS limit.
- All four change live. Set an option to 0 for the original behavior.

## Window and resolution

- **`[Window]`:** `CreateDevice` and `Reset` open a borderless window the size of the chosen monitor. The window is protected against style and position changes, and it does not minimize when it loses focus. The cursor is confined only while the game has focus.
- **`[Resolution]`:** the video menu uses a fixed table of 14 resolutions, up to 2048x1536. The table is found by its own values, and the last entry becomes the monitor's resolution. The label comes from an interface Lua script, so a low-priority thread replaces the text "2048x1536" in memory. Choose another resolution before uninstalling, because the added one is not in the original table.

## Stability and memory

### File events (`CloseFileEvents`)
The game creates an event for each asynchronous file open and never closes it: about 2,000 per loaded save. IAT hooks on `CreateFileA`, `CreateEventW` and `CloseHandle` tie the event to its file and close both together. After loading a save, 237 events stay open instead of about 1,700.

### Animation blending crash (`AnimNaNGuard`)
When an animation weight becomes NaN, the game's comparison lets it through and it reads data that was never prepared. The weight checks in that function now skip NaN, and the log reports it.

### 4 GB of memory
- Steam's protection rejects an executable whose header was changed (`Application load error 3:0000065432`), and Windows sets the 2 GB limit when the process is created. We do not work around this, so the Steam version stays at 2 GB.
- The GOG executable ships with the Large Address Aware flag on, so the game can use 4 GB with no file changed. In a tour of 22 districts it used up to 1,922 MB of 4,096.

### Diagnostics
- **`[MemDiag]`:** logs memory, the 32-bit address space, CPU per thread, and each stutter with the disk reads of that frame. `Pools=1` also finds the game's memory pools through the executable's RTTI and records their peaks, along with the game's own pool warnings.
- **`[Diagnostics] MemTrack` and `SimStats`:** memory per pool, and timing of the game loop and physics. Both are off by default.

## Loading

- **`[Preload] Enabled`:** a low-priority thread reads each `*.vpp_pc` once into the Windows file cache, in 256 KB pieces, waiting for the game to go 150 ms without reading. It runs only if free RAM exceeds twice the package size plus `MinFreeGB`. It does not use the game's own memory.
- **`CachedPackages`:** removes the no-buffering and sequential flags when the game opens a package, so the cache survives between sessions. Worst stutter when changing districts: 82 ms, down from 500-970 ms.
- **`[Startup] SkipIntro`:** makes `BinkOpen` fail only for the `logo_*.bik` files. The game handles that and moves on.
- **`[Files]`:** a file in `sr2fix_files` (subfolders count) replaces the one with the same name, whether loose or inside a package. The folder is read only when the game opens. Undo: delete the files or set `Enabled=0`.

## Graphics

### Shadows (`[Shadows]`, `[Draw] ShadowDistance`)
- The game uses a 960x960 map. The fix creates a larger one and scales the viewport and scissor. `Auto` is 4096 on the GOG executable and 2048 on the Steam one. If the card refuses, it goes back to 960.
- `PCF=1` uses linear filtering on the map, so the card compares depth in 2x2 blocks.
- `Soft=1` replaces the game's "intz" shadow combiner, recognized by a hash of its bytecode, with our shader: the same calculation, but with 8, 12 or 16 samples in a disk. If the combiner is not recognized, nothing changes and the log says so.
- `ShadowDistance` keeps the internal variable "City Shadow Dist" at the chosen value (the game uses about 125 m). Larger values spread the same map over a larger area, so shadows get slightly blurrier.

### Ambient occlusion (`[SSAO]`)
The game computes AO at 512x384. The fix recognizes the pass by its shader constants and hands over our own full-resolution texture: 16 samples plus a bilateral blur. It needs Ambient Occlusion turned on in the game options.

### Sharp HUD fonts (`[HUD]`)
The interface is made for 1280x720 and stretched. `tools/font_hd.py` reads the game's own fonts and writes 2x and 4x versions with a rebuilt edge. The fix reads each candidate texture once and swaps it only if its hash matches a generated file. The layout does not change.

### Draw distance and filtering (`[Draw]`)
- **`Tables=1`:** uses the tables written by `tools/lod_files.py`. Cars keep the detailed model 2.5 times farther, trees fade at 400 m instead of 200, fog closes at twice the distance, and sunset and dusk skies turn pink and purple. Measured cost: 0 to 10% of FPS without a limit.
- **`MaxDetail=1`:** models with several detail levels always use the most detailed one. Distant buildings do not change, because they are separate low-resolution pieces of the city.
- **`Anisotropy`:** uses anisotropic filtering where the game asks for linear.
- **`ShaderNight` and `Enabled`/`FadeScale`:** no visible difference in our tests, so both are off.

### Bloom, blur and cutscene bars (`[PostFX]`, `[Cutscene]`)
- `BloomStrength` replaces the shader that adds bloom to the scene with an equal one that multiplies it. Bloom also brightens the scene, so a lower value looks sharper and darker.
- `Blur=0` skips the full-screen blur of the pause menu and effects. It acts on the same switch as the Blur option in the video menu.
- `Letterbox=0` skips drawing the black bars. The cutscene logic does not change, and neither do `.bik` videos.

### Color and night (`[Color]`, `[Night]`)
- Color grading redraws the finished image with our shader, so the HUD is slightly affected too.
- `tools/night_files.py` writes edited night tables to `sr2fix_files\noite`: sky, bloom, lamp glow and shadow distance. `Tables=1` uses them.
- `Grade=1` applies grading only at night, following the in-game clock: it rises from 19:00 to 21:00 and fades out between 5:00 and 7:00.

## Camera (`[Camera]`)

- The game loads `camera_free.xtbl` as a list of 44-byte submodes. The fix finds the list by plausible value ranges and changes only the on-foot and vehicle driver entries.
- F9 cycles the on-foot presets: original, far, right shoulder, left shoulder. F8 toggles the alternative car camera.
- The game rewrites the car entry each time you enter a vehicle, except for the FOV. The fix accepts as original only the fields the game changed, and it corrects the active copy only after the transition between submodes has finished.
- **`CarRecenter`:** hooks the function that says how long the camera stays where the player left it.
- **`CarSlideCamera=0`:** replaces only the camera's "is the car sliding" check. Physics and the nitro camera do not change.
- **`Shake=1`:** a light shake between 90 and 170 km/h, made by moving the aim point by up to 5 cm.
- Undo: `Enabled=0`, or the original value of each option.

## Controller and interface

- **`[Prompts]`:** the game builds the key image in one function, from a table that pairs keys and controller buttons. The fix hooks it and returns the Xbox icon when the controller was used last. Menus get the same treatment by changing the bitmap name before the lookup. `tools/button_icons.py` generates the correct A and X icons from drawings that already exist in the game files.
- **`[Pad]`:** hooks `XInputGetState`. While Back is held, the game does not see Back or the D-pad. Back on its own reaches the game when released.
- **`[Overlay]`:** the panel is drawn with Windows GDI+ into textures during `Present`, with no external library. While it is open, the game does not receive the D-pad, A, B, X, Y, LB, RB or Back. Each change writes only its own key to the ini, through a temporary file, after a backup in `sr2fix.ini.bak`. Options marked "(after restart)" need a game restart. The texts live in `src/fixes/ui_lang.h`, with Portuguese as the key and English as the translation.
- The ini is checked every second and most options apply at once. The log says which ones need a restart.
