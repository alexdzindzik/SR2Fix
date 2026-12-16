# SR2Fix changelog

**English** | [Português (Brasil)](CHANGELOG.pt-BR.md)

Updated with every delivery. Dates are day/month/year. Every fix acts only in memory (proxy `dinput8.dll`); nothing is written to the game executable. For technical details, ini keys and how to undo each item, see [docs/technical.md](docs/technical.md).

## 0.1.0 (16/12/2026)

First public release. Covers the work since 06/12/2026.

### Base
- Proxy `dinput8.dll` with a log, settings in `sr2fix.ini`, and an installer and uninstaller.
- Crash handler: exception code, address, module, call stack and minidump.
- The ini is reloaded while the game runs (colors, camera, controller, prompts, shadows, FPS).
- Game addresses are found by byte signature (AOB) or by variable name; none are hard-coded.
- Validated executables: Steam and GOG (same build).
- Each hook stores the original function before it goes live, so the game cannot call through an empty pointer.
- The session summaries are written to the log when the game asks to exit, no longer while Windows is unloading the DLL.

### Timing and frame pacing
- Clock fix: the game divided the counter frequency by 1,000,000 using integer division (speed bug).
- Own FPS limiter with a high-resolution timer and frame pacing.
- Removed the pause the game makes after each frame.
- Removed the two fixed 30 ms pauses per frame in the main menu (menu stuck at about 30 FPS).
- GOG executable: neutralized the delay loop after each frame (106 -> 132 FPS in the test tour).
- Normal FPS without focus (the game dropped to about 17 FPS on Alt+Tab).
- Finer waits: the game thread waiting for the renderer, and worker threads waiting for the job queue.

### Stability and loading
- Borderless window and stable Alt+Tab; native resolution in the video menu.
- Closes the file events the game leaked (about 1,700 open handles -> 237).
- `.vpp_pc` packages are opened with the Windows cache (the game asked for no cache): worst stutter from 500-880 ms to 82 ms.
- Packages are preloaded into RAM when the game opens (6 s from the second launch on).
- Diagnostics for memory, game pools and stutters (read-only).
- Crash fix, `[Stability] AnimNaNGuard=1` (on by default): when the weight of a character animation became NaN, the game read data it had not prepared and crashed at `sr2_pc.exe+0x8E5199`. That animation is now skipped for that frame and the log says so. On 16/12/2026 a third check in the same function (per-bone weight, crash at `sr2_pc.exe+0x8E3FE2` when entering a car) got the same protection.
- `[Diagnostics] SimStats` (off by default, read-only): measures the game loop and the physics step (Havok).
- `[Diagnostics] MemTrack` (off by default): memory meter per game pool, written to `sr2fix.log` and `sr2fix_memtrack.csv`.
- Skips the logo videos at startup.

### Graphics
- Larger shadow map with PCF filtering: `MapSize=Auto` uses 4096 on the GOG executable (4 GB) and 2048 on the Steam one (2 GB). Shadow distance is configurable.
- Sharp HUD fonts (`[HUD] SharpFonts`, on by default; F5 toggles): `tools/font_hd.py` rebuilds the game's own fonts at 2x and 4x, and the fix swaps the texture when the content matches. Without the files, the original font stays.
- Nicer nights (`[Night]`, all off by default): dark blue night, more bloom and lamp glow, longer night shadows, and color grading at night only.
- Soft shadow edges (`[Shadows] Soft`, on by default, 16 samples with radius 2, no measured FPS cost): our shader replaces the game's "intz" combiner; F6 compares live.
- Own full-resolution ambient occlusion (SSAO) in place of the game's.
- Draw distance: city fade, car and tree LOD, more distant fog, maximum model detail.
- Anisotropic filtering up to 16x.
- Optional SR1-style color grading; pink and purple sky at sunset and dusk.
- The maximum detail key (`MaxDetailKey`) moved from F10 to F7, because F10 also toggled color grading.
- `[PostFX] BloomStrength` (0 to 100%), `[PostFX] Blur` and `[Cutscene] Letterbox` (black bars), live in the ini and on the panel's Effects page. The default is the original game.

### Controller, camera and interface
- Controller icons in prompts and menus, switching automatically between keyboard and controller.
- Correct A and X icons (the drawings existed unnamed in the game files); Enter is kept for the keyboard.
- Controller shortcuts (Back + D-pad) for camera and colors.
- On-foot camera presets and an alternative car camera.
- 16/12/2026: the shoulder camera returns to the original while sprinting (`ShoulderSprintReturn=1`), general FOV (`Fov`, default 0), and control over the self-centering car camera (`CarRecenter`, default 0 = game). All change live.
- 16/12/2026: fixed the car FOV growing each time you entered a vehicle, and the active camera missing the car settings.
- On-screen panel (`[Overlay]`, 16/12/2026): F4 or Back + D-pad down opens it. It writes only the changed key to the ini (backup in `sr2fix.ini.bak`). Short notices appear when a shortcut toggles something. No external library. Undo: `Enabled=0`.
- `[Overlay] Language` (`Auto`, `pt-BR` or `en`): panel and notices in Portuguese or English, live. `Auto` follows Windows.
- What you toggle with F5, F6, F7 or F10 stays that way when another option changes in the panel or the ini. Before, any change brought all four back to their ini values.
- `[Camera] CarSlideCamera` (default = game): 0 removes the camera swing on the handbrake.

### Mod support
- Loose files folder (`sr2fix_files`) that replaces game files, including those inside `.vpp_pc` packages, without changing them.

### Fixes for the fix's own bugs
- The camera shook for up to 1 s when entering a car and on camera changes on foot: the correction of the active camera (16/12/2026) wrote in the middle of the game's transition. It now waits for the transition to finish.
- SSAO replaced the wrong texture and drew a white square on markers with the top-down camera.
- Prompts went back to the keyboard because of ghost input right after using the controller.
- Closing file events stopped working when the loose files folder was added (chained hooks): handles 367 -> 46,613 in 50 min. Fixed on 12/12/2026: 874 stable handles in a 10 min tour.
- The memory diagnostics crashed the game when memory ran out. Fixed.

### Phase 1 (in progress, since 11/12/2026)
- Single patch core: signatures with exactly 1 match, original bytes kept, every patch logged (before -> after), restore.
- Executable identified at startup (Steam, GOG, modified same build, unknown).
- Measured: at 60 FPS the game uses 67.5% of one core across all threads; frame time 16.67 ms with a deviation of 0.00.
- Long test on the Steam executable (2 GB) with everything at maximum: 1,905 MB used right after loading, and an out-of-memory crash at 53 min. On the GOG executable (4 GB): about 1,900 MB used, 2,186 MB free.

### Checked, no fix needed (on this PC)
- Black water in the distance: does not reproduce.
- Sun glow disappearing after saving: does not reproduce.
- Day-level shaders at night (`ShaderNight`): no visible difference and about 3% less FPS; stays off.

### Pending
- Phase 1 (stability and frame pacing), Phase 2 (physics and engine), Phase 3 (quality of life).
