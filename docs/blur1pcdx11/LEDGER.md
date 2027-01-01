# Ledger (Blur1PCDX11)

Append-only log of sessions and agent runs, newest at the bottom. Every session ends with an entry. Keep facts in `analysis.md` and decisions in `decisions.md`; the ledger says what was done, how it was checked, and what comes next.

Entry template:

```
## YYYY-MM-DD HH:MM — <session or agent name> — <task IDs>
Did: …
Verified: … (how; command or file diffed)
Blocked: … (or none)
Next: … (exact next step for whoever picks this up)
Files touched: …
```

---

## 2026-09-26 19:00 — session Codex DX11 — T127

Did: created `blur1pcdx11` at `Blur1PCDX11/` from `blur1pc` HEAD `547ccfb1`. Added an isolated native D3D11 device module and offscreen `dx11_probe` target, plus conditional SM5 variants of two existing display shaders. The device creates a feature level 11 hardware or WARP context, compiles the repository shaders with nested includes, draws, and reads back. Added branch README and recorded the display/shader boundary in analysis.md. The Amax backend selection and game rendering remain D3D9.

Verified: the probe returned center RGBA `(125,67,63,255)` and corner `(5,10,20,255)` on hardware and WARP. D3D11 debug validation found and helped fix a vertex/pixel interpolator register mismatch. `shadergen.py` produced 693 built-in SM3 variants with zero failures; standard Release `Amax` build had zero errors; `git diff --check` passed. No game was launched during the native probe or build.

Blocked: a playable D3D11 exe needs the Display and Display2 resources/draw-state port, DXGI presentation, and a shader path for the retail `PCFX` effects. No DX11 game exe has been delivered to `Blur1PCDX11/_work/run`. Changes are uncommitted under protocol rule 6.

Next: implement a D3D11 display manager/window and resource bindings in the new branch, then replace the D3D9 backend selection only after the game's shaders and render targets are supported. Keep verifying against the native probe and compile the existing Amax target; run the game through the queued minimized harness when the backend supports it.

Files touched: Blur1PCDX11 `CMakeLists.txt`, `cmake/dx11.cmake`, display `device/d3d11/{D3D11Device.h,D3D11Device.cpp}`, two built-in display shaders, `tools/dx11_probe/main.cpp`, `README.Blur1PCDX11.md`; Blur1PC docs/{BOARD,LEDGER,analysis}.md. No commit.

## 2026-09-26 19:43 — session Codex DX11 continuation — T127

Did: continued the native `blur1pcdx11` branch. Added DXGI window swap-chain creation, present and resize; PC texture and vertex/index buffer allocation; Shader Model 5 variants of the repository's 2D textured and 3D coloured shaders; shader reflection and named constant-buffer binding for the engine's clip vector, world matrix and view-projection matrix. Added a native 3D indexed draw path. `BLUR_USE_DX11` now links the new device library when selected, but the `Amax` game cannot compile with that option because its Display and Display2 native backend types are not implemented. No Direct3D 9 API translation layer was added. No DX11 game exe was delivered.

Verified: the D3D11 probe passed on hardware and WARP with the debug layer, drawing 2D colour, 2D texture and translated 3D colour, plus DXGI present/resize; no validation messages. The default Direct3D 9 `Amax` Release build completed with zero errors after 693 SM3 built-ins compiled successfully. `git diff --check` passed. A direct `fx_5_0` compile of an existing game `.fx` file reached a D3D9 effect `shared` declaration error after include paths and profiles were adjusted, confirming that retail effect source needs an SM5 port. No game was launched. No commit.

Blocked: native Display and Display2 resource/device implementations, then the retail `PCFX` effect shader path. The game is still D3D9 in this branch; T127 remains in progress.

Next: implement the native Display/Display2 backend in `Blur1PCDX11/`, port the effect source and shader cache to SM5, select and build `Amax` under `BLUR_USE_DX11=ON`, then deliver and validate the DX11 exe under the game-run protocol.

Files touched: Blur1PCDX11 `CMakeLists.txt`, `cmake/dx11.cmake`, `README.Blur1PCDX11.md`, display `device/d3d11/*`, shader variants, `tools/dx11_probe/main.cpp`; Blur1PC docs/{BOARD,analysis,LEDGER}.md. No commit.

## 2026-09-26 21:20 — session Codex DX11 continuation — T127

Did: continued the native `blur1pcdx11` branch without a D3D9 API translation layer. Vendored Microsoft FX11 source; extracted the original Jam effect variant list; compiled all authored PC effects to FX5 with native pass blend/depth/raster states, alpha discard and sampler filter/sRGB metadata. Added a name-indexed FX11 effect library, a reusable indexed material draw with cached input layouts, native 2D/3D/cube texture uploads, compressed BC1/2/3 and sRGB sampling, and a Jam-selected SM5 compiler for every built-in shader. Added one SM5 `SV_Position` correction for `psPolygonPaint`.

Verified: `dx11_fx_all` compiled 1,254/1,254 effects and `dx11_shaders_all` compiled 693/693 built-in variants. `dx11_probe` with the D3D11 debug layer passed on hardware and WARP: preloaded all 1,254 FX11 effects, drew an authored ScreenFacingSprite material through the reusable device path, checked MeshEffect blend/depth/cull state and an alpha-discard instruction, loaded compiled built-in shader binaries, sampled BGRA/sRGB and BC1/2/3 textures, created volume/cube/multisample resources, and presented/resized a DXGI swap chain. Python tool syntax checks and `git diff --check` passed. No game was launched. No commit.

Blocked: `BLUR_USE_DX11=ON` Amax still does not compile because its Display and Display2 native backend types, resource wrappers, context methods and FX::Manager integration remain absent. No native DX11 game exe can be delivered yet.

Next: implement the Display2 D3D11 context/resource/device API and Display C_Device/manager wrappers in this branch, replace the game FX::Manager PCFX/D3D9 shader path with the compiled FX5 index, then build Amax and deliver/test its standard `_work/run/Amax.exe` through the queued minimized game protocol.

Files touched: Blur1PCDX11 CMakeLists.txt, cmake/dx11.cmake, README.Blur1PCDX11.md, display device/d3d11/*, built-in shader variants, ui psPolygonPaint, code/tools/{dx11_fxcompile,dx11_shadercompile,dx11_probe}, code/vendor/fx11; Blur1PC docs/{BOARD,analysis,LEDGER}.md. No commit.


## 2026-09-29 — session Claude DX11 — T127

Did: made the native D3D11 backend run `Amax` and hunted the black screen. Fixes: `ID3D11Multithread::SetMultithreadProtected` on the immediate context (the loading thread and the main thread both used it; the debug layer reported corruption and hardware removed the device); the vertex/pixel stage signature convention (vertex shaders emit interpolants first with `SV_Position` last, pixel shaders declare the same order and no position — applied to 24 built-in shaders under `#if defined(BLUR_DX11)`); `BindRenderTargets` no longer binds a depth view of a different size than the colour target; `C_PCD3D11GameDevice::RestoreWindow` follows the retail branch (quad onto the back buffer, copy onto any other surface) instead of always drawing the quad; the D3D11 info queue filters warnings and a vectored exception handler logs its messages before the crash handler; draws with no bound vertex shader are skipped instead of raising, and name the effect that failed. Found that the eight vehicle effects cannot be provided: the retail `.fxb`s ship ten techniques each (`MaterialPrepass`, the `NoDamage` and `LOD` variants) while the leaked `vehicle_common.h` declares five, so every vehicle pass fails with `ERROR_NOT_FOUND` and 64 draws a frame are dropped at the start screen. `System::OnEffectLoad` now dumps the retail microcode of those passes to `_work/build/fxdump/`.

Verified: `Amax` builds with no errors and runs the start screen on retail PC data; the D3D11 debug layer over a full start-screen run reports zero linkage errors, zero thread-corruption messages and no information-queue exceptions (previously 150k linkage messages, a corruption message and a removed device). `Quad::DrawFullScreenColour` into the back buffer and into the window texture reads back magenta and cyan, proving the quad, target and readback paths. A D3D9 reference run (`Blur1PC/_work/run/Amax.exe`, same automation script) shows the start screen at 20 s for comparison. Screen is still black under DX11; only the block-compressed texture-upload alignment message remains.

Blocked: the start screen renders nothing — the frame never reaches the back buffer, and the composite that should put it there has not been identified. Opening a debug race crashes in `UI::C_UiManager::LoadingTextureClone`. The vehicle effects need the shipped shader revision (not in the source tree) reconstructed from the dumped microcode.

Next: dump and disassemble `_work/build/fxdump/veh_*_MaterialPrepass*` with D3DX (`D3DXDisassembleShader`) and reconstruct the missing vehicle techniques as HLSL under `BLUR_DX11`; separately, trace which pass is supposed to present the frame on the back buffer by instrumenting `Blur1PC`'s D3D9 device for one run and comparing its target bindings with the DX11 ones.

Files touched: Blur1PCDX11 shader sources (24 files), display device `d3d11/{D3D11GameDeviceNative.cpp,PCD3D11GameDevice.cpp}`, `display/source/shader/{VertexShaderUtils.cpp,PixelShaderUtils.cpp}`, `fx/{NativeFX11.cpp,System.cpp}`, `fx/include/fx/NativeFX11.h`, `_work/run/{run_script.ps1,logcfg.xml}`, docs/blur1pcdx11/{analysis.md,LEDGER.md,BOARD.md}. No commit (user instruction).

## 2026-09-29 (later) — session Claude DX11 — T127

Did: got a debug race to run and isolated the black screen to one step. `Display2::CloneTexture2D` crashed on D3D11 (`memcpy` between two null CPU addresses) and the race's loading screen called it; it now copies on the GPU under `DEVICE_D3D11`. `C_PCD3D11GameDevice::RestoreWindow` follows the retail branch (quad onto the back buffer, copy onto any other surface). Counters added to the composition path: per race frame `RenderSplitscreenWithoutAA` binds the back buffer and `RestoreWindow` still takes the copy path, because a layer rebinds a post-process target through `BeginRenderSplitscreenWithoutAA` between the bind and the restore. The window render texture holds a complete frame (road, trees, HUD, tyre marks); the back buffer is black.

Verified: a debug race (Right Ctrl on the start screen, Enter) reaches `Racing` and runs 20 s with zero debug-layer messages, zero rejected draws except the vehicle prepass, and a clean exit; `<shot>.window.tga` mean 104 against `<shot>.tga` (back buffer) mean 0. Build has no errors.

Blocked: the back buffer prime. The D3D9 device has to be instrumented the same way and compared before changing the port, since retail takes the same branch and still shows the frame.

Next: build the `BLUR_USE_DX11=OFF` configuration from this worktree into a second build directory with the bind trace in `display/source/device/d3d9/PCD3D9Device.cpp`, run the same race script, and compare the surface sequence with the DX11 one.

Files touched: `display2/source/utils/Utils.cpp`, display device `d3d11/{D3D11GameDeviceNative.cpp,PCD3D11GameDevice.cpp}`, `ApplicationBase.cpp` (trace only), docs/blur1pcdx11/{analysis.md,LEDGER.md}. No commit (user instruction).

## 2026-09-29 (3) — session Claude DX11 — T127

Did: traced the presentation chain and found the fault's home. Retail presents in `I_PostProcess::DisplayFinal` (`E_Type_Final`): bind the back buffer, draw the last chain texture full screen, clear the manager's active flag; `C_Manager::End`'s own final quad is therefore dead when post-processing runs, which is why the earlier counters looked wrong. Disabling post-processing (`Graphics.Render.PostProcess.Enable=false` in the game's `debug_values.xml`, restored afterwards) makes the same race present: back buffer mean 44.8 against 0.0, window texture unchanged at 104. Removed the investigation-only traces afterwards (`postprocess/Manager.cpp` back to its original bytes, `ApplicationBase.cpp` phase log, the `SetColourSurface`/chain-source probes in the D3D11 device).

Verified: race runs 20 s with zero debug-layer messages and a clean exit after the cleanup; `race2.tga.window.tga` mean 104.6 (the full frame) with `race2.tga` mean 0.0 (post-process on) and 44.8 (post-process off).

Blocked: the post-process chain loses the frame between `Begin` and `DisplayFinal`. The vehicle `MaterialPrepass` hole is the white quad over the car.

Next: capture the chain texture at each `I_PostProcess::DisplayIntermediate` to find the link that goes black; the chain's shaders are the post-process pair set already fixed for stage signatures, so check sampler/texture binding and the resolve/ping-pong of the chain render texture next.

Files touched: `display2/source/utils/Utils.cpp`, display device `d3d11/{D3D11GameDeviceNative.cpp,PCD3D11GameDevice.cpp}`, docs/blur1pcdx11/{analysis.md,LEDGER.md,BOARD.md}; `postprocess/Manager.cpp` and `ApplicationBase.cpp` reverted to their previous state. No commit (user instruction).

## 2026-09-29 (4) — session Claude DX11 — T127

Did: committed the branch's uncommitted state and pushed `blur1pcdx11`, at the user's instruction. No source changes this session. T150's `CloneTexture2D` GPU copy went in on its own commit; everything else, including the T127 and T150 records in this file and on the board, went in on a T127 commit.

Verified: `git status` before staging listed 97 modified tracked files and 109 untracked files, all inside the DX11 scope (display and display2 D3D11 backends, 24 built-in shader sources, `fx/NativeFX11`, `movie/w32/bink`, `tools/dx11_*`, `code/vendor/fx11`, `docs/blur1pcdx11`). Largest new file 199 KB, no binary among them, and the only secret-shaped string is `secrets.GITHUB_TOKEN` in Microsoft's own fx11 CI workflow. The tree still carries the T127/T149 investigation traces (`ApplicationBase.cpp`, `deferred/Manager.cpp`, `GameWorld.cpp`, `Lighting/Prepass.cpp`, `ModelResource.cpp`), all behind `#if defined(BLUR_USE_DX11)`.

Blocked: unchanged — the post-process chain loses the frame, and the vehicle effects need the shipped techniques (T148 and T149 open).

Next: as in the entry above — capture the chain texture at each `I_PostProcess::DisplayIntermediate`; `deferred/Manager.cpp` `GetColourTexture` is already instrumented for it.

Files touched: docs/blur1pcdx11/LEDGER.md.

## 2026-09-29 (4) — session Claude DX11 — T127, T149

Did: found and fixed the four faults that kept the DX11 build from presenting (analysis.md, "four faults between the renderer and the screen"): built-in shaders got their textures in the wrong registers (sampler-to-texture register map from reflection in `D3D11GameDeviceNative.cpp`); `C_D3D11GameDevice::Unbind` cleared the whole pipeline (now a port of the D3D9 function); the FX11 bridge read FX texture values as `Display::C_Texture*` when they are `ID3D11Resource*`, and could not resolve texture parameter names (`NativeFX11.cpp`, `D3D11EffectLibrary`); `Display::Quad` applied D3D9's half-pixel shift (now skipped under `BLUR_USE_DX11`, as the engine does on PS3). Added a one-frame draw trace (`BLUR_DX11_TRACE_AT`, `BLUR_DX11_TRACE_PX`, per-draw debug messages with `BLUR_DX11_DEBUG=1`) and `_work/run/run_slot.ps1` (runs an automation script through `tools/game_slot.ps1`). Delivered `_work/run/Amax.exe`.

Verified: builds with no errors. Start screen (`scripts/start.txt`): back buffer mean RGB 28/47/73; showroom street, lights and all UI present, matching the D3D9 reference except the car body. Debug race (`scripts/race.txt`): reaches Racing, runs 18 s, clean exit; HUD, mirror, minimap, buildings and far road present. Before this session both back buffers were mean 0.

Blocked: none for presenting. Open rendering faults: the car body (T148), the near road rendering white in the race (`Road / MaterialLights` output; input not identified), no sRGB decode on texture reads.

Next: trace `Road / MaterialLights` at (0.70, 0.83) of a race frame with each of its textures replaced in turn by a black view (or disassemble the FX11 pass and dump its constant buffer) to find the input that whitens it; then sRGB (TYPELESS texture creation plus `_SRGB` views where `SetTextureGamma` or `effects.samplers` asks for them).

Files touched: display device `d3d11/{D3D11GameDeviceNative.cpp,D3D11GameDevice.cpp,PCD3D11GameDevice.cpp,D3D11EffectLibrary.cpp}`, `display/include/display/device/d3d11/D3D11EffectLibrary.h`, `display/source/render/Render.cpp`, `fx/source/NativeFX11.cpp`, `_work/run/{run_slot.ps1,scripts/race.txt,scripts/start.txt}`, docs/blur1pcdx11/{analysis.md,LEDGER.md,BOARD.md}. No commit (user instruction).

## 2026-09-29 — session Codex DX11 — continuation status inspection

Did: inspected the current phase board, ledger, analysis, presentation fixes and Git state after the provider handover. The previous session's commit-and-push request is complete at `517ebfec`; the wider T127 port remains in progress. No rendering work was started during this status inspection.

Verified: initial worktree was clean; HEAD and origin tracking reference were `517ebfec0820aff3fc364975fdbd9df069576a4c`, and `git ls-remote origin refs/heads/blur1pcdx11` confirmed the live remote has that commit. The delivered `_work/run/Amax.exe` and standard Release build exe have identical SHA256 `354DDFEB66F58FF4F5F8014D16663C0419CBCFCFDBAA97DF27B59E10E1A81E27`. Current source and phase docs contain the four presentation fixes. No build or game run performed. As confirmed by the user, blur1pcdx11 is the top branch and requires no upward merge.

Blocked: none for the completed commit-and-push request. The board still records missing vehicle techniques (T148), white near road and missing sRGB reads.

Next: await the user's next instruction; the recorded rendering investigation begins with the `Road / MaterialLights` inputs, followed by sRGB views and vehicle shader reconstruction.

Files touched: docs/blur1pcdx11/LEDGER.md (this inspection entry only; uncommitted).

## 2026-09-29 18:54 — session Codex DX11 — T127

Did: resumed the port with a fresh visual assessment at the user's direction. Captured matched debug-menu races from the delivered DX11 exe and the D3D9 phase: DX11's scene is substantially worse than the previous summary suggested. Corrected ignored technique Define annotations by compiling and selecting separate FX11 effects; shared-group changes now update native effect parameters by name; legacy constant-buffer writes leave active FX11 buffers bound; raw render-context texture setters now use the device's reflected register map. That last change visibly restored the sky's clouds. Fixed the native probe's stale input-signature call, made Amax depend on its FX compilation, and updated the obsolete branch README and phase analysis. Removed all new investigation-only parameter dumps and road texture suppression after testing. Delivered Amax.exe/Amax.pdb and the new native effect binaries and metadata to this phase's standard run directory. No commit or push.

Verified: all 1,254 source effect variants compiled with zero failures, producing 5,196 indexed entries; 693 built-in shaders compiled; standard Release Amax build had zero errors by errsum.py. Hardware and WARP probes with the debug layer each preload the complete effect set, verify the road lighting technique's dynamic-light resource, draw the material, test other resources/shaders, present/resize and exit zero. Queued minimized race runs show the sky improvement, but still show washed-out ground, broken buildings, duplicated mirror strips and missing car body. Suppressing the road's planar reflection for one diagnostic run did not remove the white foreground; the window frame is already broken before final post-processing. The final cleanup build's first verification run ended before its scripted capture (no crash.txt; cause unknown), so its stale screenshot was not counted as evidence. A fresh retry (`visual_delivery.txt`) wrote a new still at 28.29 s, completed its scripted quit and exited zero in 30 s; visually inspected `visual_delivery.png`, confirming the sky improvement and remaining scene faults. No debug-layer error, binding-failure or view-failure lines appeared in that final log. Exe and PDB hashes match their standard Release outputs; git diff --check passed.

Blocked: none for this continuation's compiler/binding corrections and visual assessment. T127 is still incomplete: major scene sampling/lighting faults, sRGB reads and vehicle body techniques (T148) remain. Clean probes and logs do not establish visual parity.

Next: use the fresh D3D9/ DX11 visual baseline, isolate Road / MaterialLights albedo and diffuse inputs in the window render texture, and validate actual texture contents and GPU resource/sampler/constant-buffer bindings at the draw. Implement the existing sRGB sampler contract, then tackle the missing shipped vehicle techniques. The reflection-only isolation has already been tried and did not solve the washout.

Files touched: README.Blur1PCDX11.md, cmake/dx11.cmake, display device/d3d11/{D3D11EffectLibrary.h/.cpp,D3D11GameDevice.h,D3D11GameDeviceNative.cpp,D3D11Device.cpp}, display/source/context/Context_D3D11.cpp, fx/source/{NativeFX11.cpp,FxContext.cpp}, tools/dx11_fxcompile/{compile_fx.py,compile_manifest.py}, tools/dx11_probe/main.cpp, docs/blur1pcdx11/{BOARD.md,analysis.md,LEDGER.md}; ignored build/run scripts, effects and visual artifacts. All tracked changes remain uncommitted.

## 2026-09-29 18:35 - Codex context-efficiency - T176
Did: applied the user-authorized context-efficiency patch to this phase worktree and the other active phase worktrees (blur1pc, blur1multi, blurx, blur1pcdx11). Reduced always-loaded AGENTS.md from about 22 KB to 6,054 bytes; preserved every original substantive section in docs/agent-reference/{layout,build,architecture,workflow}.md and added context.md. Added tools/agent_context.py for bounded task/ownership/ledger reads, saved-log excerpts, and recorded Codex token metrics. Global Codex limits: tool_output_token_limit=4000, model_auto_compact_token_limit=140000.
Verified: all phase instruction links resolve; all original sections preserved; helper copies identical; all four context commands expose the requested task, ledger, and ownership within 8,000 characters. Exercised log neighbors/tail, missing-task rejection, malformed usage-event handling, token metrics, and small/default output caps. TOML parsed and installed Codex rendered a fresh prompt successfully. Only this patch's paths were edited; concurrent code work was not changed by this task. No game build/run required for documentation and read-only helper changes.
Blocked: none for applying the patch. Worktree changes remain uncommitted under the project's commit-on-request rule; no branch merges or pushes performed. The untouched master/source snapshot was not modified.
Next: reload instructions/configuration in new sessions, then compare recorded per-request tokens and same-session cumulative usage deltas for comparable completed tasks. Full logs remain on disk for any truncated excerpt. Commit these paths only when requested, preserving the existing branch ancestry and other work.
Files touched: AGENTS.md; docs/agent-reference/; tools/agent_context.py; docs/blur1pcdx11/{BOARD,LEDGER}.md. Global config: C:/Users/uKER/.codex/config.toml. Backups: C:/Users/uKER/.codex/tmp/context-efficiency-20260929-182911.

## 2026-09-29 19:10 — session Codex DX11 — T127

Did: switched the primary visual iteration testbed to startup Showroom at the user's request. Added ignored single-shot DX11/D3D9 automation scripts, captured both delivered phase executables, and updated the task and analysis. No renderer changes, rebuild, commit or push in this continuation.

Verified: queued minimized DX11 runs exited zero in eight seconds; the D3D9 reference exited zero in thirteen seconds. Inspected both stills: DX11 has wheels but no car body and broken dark background surfaces; D3D9 has a full car and properly textured scene. Saved DX11 log confirms dropped `veh_paint / MaterialPrepass` draws without a vertex shader. Capture uses one scripted still per run, not PNG bursts.

Blocked: none for changing the testbed. The port remains incomplete; missing shipped vehicle techniques and scene rendering faults remain open.

Next: use `showroom_dx11.txt` for fast visual checks; recover the missing vehicle passes from the existing retail microcode dumps, and investigate background texture/sampler/constant bindings in this smaller scene. Use races only for later coverage.

Files touched: docs/blur1pcdx11/{BOARD.md,analysis.md,LEDGER.md}; ignored `_work/run/scripts/showroom_{dx11,dx9}.txt`, captures and DX11 log. Existing renderer changes remain uncommitted.

## 2026-09-29 20:03 — session Codex DX11 — T148, T127

Did: recovered all ten vehicle material techniques for 102 exact loaded retail permutations as native HLSL. Found and fixed selection by nonunique internal FXB names; the bridge now uses the loaded filename, and opt-in dumps preserve distinct variants. Discarded the first unkeyed generated sources and rebuilt them from correctly keyed captures. Fixed the DX11 shared-immediate cache contract and typed sampler metadata capture. Added fail-closed recovery tooling, six unit checks, GPU-bound buffer/view diagnostics, complete recovered-pass checks and an alloy MRT normal/depth probe. Effect compilation now has freshness-checked reuse of unchanged authored shaders. Delivered the standard exe/PDB plus effect binaries/index/metadata. No commit or push.

Verified: final standard Release build has zero errors; hardware and WARP debug probes preload 4,913 indexed entries and verify all 1,020 recovered techniques. Both alloy prepasses return the expected packed normal and -0.2 depth. Recovery tests pass 6/6. Successive minimized queued Showroom captures demonstrate the progression from no body, through black silhouette, to full body and shaded wheels. The final run with tracing disabled (`showroom_delivery.txt`) exits zero in nine seconds and writes a fresh still, visually inspected. Delivered exe/PDB hashes match their Release outputs. No missing-effect, parameter/texture-binding or input-layout failure appears in that final log. Some other draws still report no vertex shader with no associated FX error; the scene remains too dark and incorrectly textured. git diff --check passes.

Blocked: none for the recovered-pass task; T148 is done for the 102 captured permutations. Full vehicle/scene parity, uncaptured material variants, native alpha testing and texture sRGB remain T127, which is active again. Do not treat the probe or restored body as proof the port is finished.

Next: inspect a broken Showroom building draw's actual GPU inputs, shader/declaration formats, constants and texture samples; compare its serialized vertex contract with the compiled shader and implement the existing sRGB contract. Keep Showroom as the fast testbed; use races only for broader validation later. Exact recovery evidence is `_work/build/fxdump_variants`, not the historical overwrite-prone `fxdump`.

Files touched: fx/{Effect.h,NativeFX11.h,Manager.cpp,System.cpp,NativeFX11.cpp,FxContext.cpp}; display/device/d3d11/D3D11GameDeviceNative.cpp; vehicle/include/vehicle/shaders/retail_dx11/{102 .fx files and sampler sidecars}; tools/dx11_fxcompile/{compile_fx.py,compile_manifest.py,recover_vehicle.py,test_recover_vehicle.py}; tools/dx11_probe/main.cpp; cmake/dx11.cmake; README.Blur1PCDX11.md; docs/blur1pcdx11/{BOARD.md,analysis.md,LEDGER.md}; ignored build/dump/run artifacts. Renderer work remains uncommitted.

## 2026-09-29 23:54 — session Codex visual diagnosis — T127

Did: delivered a visual repair batch grounded in the pristine PC mechanisms and actual GPU traces. Fixed omitted sampler addressing defaults, alignment/upload of streamed mip tails, native device default sentinels, five families of shader input interfaces, mutable per-draw alpha testing across authored/recovered/built-in shaders, and D3D9 colour-factor translation into valid D3D11 alpha blend factors. Traced the large white race rectangle to a rejected drop-shadow multiply state and corrected the translation. Restored visible road/building textures, foliage cutouts and the mirror; removed the white rectangle. Retained opt-in diagnostics and improved debug-message deduplication. Updated the board, analysis and README. Found in / Belongs to Blur1PCDX11. No commit or push; no lower-phase changes.

Verified: standard Release build reports zero errors; 693 built-ins and 1,254 base effect outputs compile with 4,913 indexed entries. Hardware and WARP probes each pass 45 GPU alpha comparisons, five GPU RGBA blend-factor checks, 42 compiled shader-interface pairs, actual sampler-default checks, all 1,020 recovered vehicle techniques, alloy MRT readback and existing presentation checks. Python compiler modules compile. Final minimized, queued race and Showroom runs exit zero in 27 and 13 seconds respectively; both logs have no D3D11 severity 0/1/2 messages. Visually inspected one still from each: `_work/build/race_shadow_fixed.png` and `showroom_shadow_fixed.png`. Delivered `_work/run/Amax.exe` and `Amax.pdb` hashes match standard Release outputs; effects are delivered in `_work/run/fx11`. Whitespace checks pass. Streaming-copy correctness was checked against pristine source and game scenes, not a standalone streaming GPU test.

Blocked: none for this repair batch. T127 remains in progress: vehicle/scene lighting and sRGB sampling lack parity, some unidentified draws have no vertex shader, and uncaptured retail variants remain outside recovered coverage. Clean debug logs do not establish full visual parity.

Next: implement the original per-sampler sRGB contract with compatible texture/view formats, verify actual GPU sample values, then compare the same Showroom against the saved D3D9 reference. Separately identify the remaining no-VS draw callers and recover any missing variants from correctly keyed retail captures.

Files touched: display/source/{context/Context_D3D11.cpp,device/d3d11/{D3D11GameDeviceNative.cpp,D3D11States.cpp,PCD3D11GameDevice.cpp},texture/d3d11/D3D11TextureLoad.cpp}; display/include/display/device/d3d11/D3D11States.h; fx/source/{NativeFX11.cpp,System.cpp}; render/deferred/UI/drop-shadow pixel shader interfaces; tools/dx11_shadercompile/{alpha_test.py,compile_builtins.py}; tools/dx11_fxcompile/{compile_fx.py,compile_manifest.py}; tools/dx11_probe/main.cpp; cmake/dx11.cmake; README.Blur1PCDX11.md; docs/blur1pcdx11/{BOARD.md,analysis.md,LEDGER.md}; ignored diagnostic/build/run artifacts. Existing unrelated work preserved.

## 2026-09-30 01:30 — session Codex visual diagnosis — T127

Did: committed the requested visual repair batch as `24d23d41` (`Fix DX11 texture streaming, alpha testing and shadow blending`), then continued the native-renderer work. Implemented compatible typeless colour resources with linear/sRGB views and live FX sampler-state/force-gamma overrides; restored omitted PC occlusion/particle shader initialization on DX11; corrected one/two-sided stencil state, winding and PC CCW mask/reference semantics. Delivered these follow-up changes plus bounded actual-state and selected-material diagnostics. Refreshed the D3D9 Showroom reference and reclassified its background blur as expected. Follow-up changes remain uncommitted. No push or lower-phase source changes. Found in / Belongs to Blur1PCDX11.

Verified: standard Release builds report zero errors, including final `_work/build/visual_alloy_trace_build.txt`. Hardware and WARP probes each pass 24 actual gamma transitions plus HDR preservation, 24 stencil-byte checks, 45 alpha comparisons, five blend checks, 147 shader-interface pairs, all 1,020 recovered vehicle techniques, alloy MRT readback and presentation checks. Final rendering-fix Showroom and race runs (`showroom_stencil_final` and `race_stencil_final`) exit zero with debug enabled and no missing shaders, binding failures, rejected draws or severity 0/1/2 messages; both stills were inspected. Two subsequent diagnostic-only Showroom runs also exit zero. Current delivered and standard Release exe hashes both equal `88E3249147736871D0B0D7AF2308EB9DD69FF2EAA86E0D24A07D775169A1175D`; PDB hashes both equal `EC73CAD7EC7A120ED062661990CD81927BA90867499084C38BD2B87041449A96`. git diff --check passes. Probe triangle cases do not cover line/point stencil behavior; streaming correctness remains source/game verified rather than independently GPU tested.

Blocked: no build/delivery blocker. T127 remains open: vehicle/reflection shading differs from the PC reference; legacy luminance channel expansion is unimplemented; uncaptured retail variants remain outside recovered coverage. One loading attempt crashed through a null damage-volume LockBox3D pointer; five later race runs succeeded, but no crash fix or causal explanation is established. The actual alloy draws have valid depth targets and expected reverse-depth/cull state; their matrices and sampled resources are populated. This does not establish visual parity or prove duplicated geometry.

Next: isolate the main wheel material output before later draws, then compare cube samples and lighting constants with D3D9 using `_work/build/showroom_alloy_inputs.log` and the refreshed `_work/build/dx9_compare/showroom_current_dx9.png`. For the intermittent volume crash, instrument null-resource, duplicate-lock and staging-allocation failure paths in native LockResource before another reproduction; do not mask it with a vehicle-side null check. Separately GPU-verify the legacy L8/A8L8 RGBA sample contract before choosing the native expansion path. Task ownership remains this session; the board and phase analysis record this checkpoint.

Files touched after the commit: display device/d3d11 format/state/effect-library/game-device code and headers; display texture/d3d11 loader and occlusion initialization; display2 native device/context code; dynamic particle initialization; fx native binding/context/header; dx11_probe; README.Blur1PCDX11.md; docs/blur1pcdx11/{BOARD.md,analysis.md,LEDGER.md}; ignored build/probe/run/capture artifacts. Existing work preserved; no broad staging.

## 2026-09-30 - Codex Business Bay - T186 propagation claim
Owner: session Codex Business Bay. Inherited base commit 66a7afac by merge. Expected phase files: board, analysis and ledger only; no phase-specific engine changes. Standard regeneration/build underway; next verify zero errors and deliver the own standard EXE/PDB after any running delivered process exits.

## 2026-09-30 - Codex Business Bay - T186 propagation complete
Did: inherited 66a7afac via merge 6bd5e080; no phase-specific engine edit. Verified: standard tools/build.sh, errsum0, own standard EXE/PDB delivered and hashes match build sources (_work/t186/delivery.txt). No separate phase runtime claim. Blockers: none. Exact next step: none for this propagation task. No push.

## 2026-09-30 02:47 — session Codex visual diagnosis — T127

Did: implemented the PC L8/A8L8/L16 sampling contract after measuring the D3D9 HAL GPU, including pre-filter sRGB decoding, original PC format metadata, streamed uploads, clones and PC-layout staging locks. Added independent D3D9 sampling and native GPU probes. Added bounded native lock-failure diagnostics and selected-draw captures; fixed screenshot readback of typeless colour targets. Isolated wheel bands in the main alloy material output before later body/composition draws. Actual D3D9 car capture is valid; the exact retail alloy pixel shader, material/light constants, SH node, view-projection matrix and sampler address/filter/gamma settings match the native trace. Small wheel-world differences between runs remain animation-dependent and are not a diagnosed fault. Found in / Belongs to Blur1PCDX11. Follow-up work uncommitted; no push or lower-phase source changes. Preserved concurrent T186 propagation.

Verified: standard Release build `_work/build/visual_filtered_final_build.txt` has zero errors. Hardware and WARP probes each pass 58 luminance samples, 48 byte-exact PC-layout readbacks, 24 gamma transitions, 24 stencil checks, 45 alpha comparisons, five blend checks, 147 shader-interface pairs, all 1,020 recovered vehicle techniques, MRT and presentation checks. Independent D3D9 reference passes 12 checks. Minimized queued Showroom and DebugRb race runs with the luminance fix exit zero, with no missing VS, lock/map/view failure or severity 0/1/2 messages; stills inspected. Two selected wheel-draw captures also exit zero. Final delivered standard exe hash is `0E39306D0CAFF49B64469F1615F1F997F2C8E053D1753381B5F484E4C8545C43`; PDB is `F1FCC4C78BC9CC0D02D934AF2AA155AF7F364561FBE1C979163AA179B441B356`, both match Release outputs. Whitespace checks pass. Readback probes test production conversion/upload, not the game's complete staging lock lifecycle.

Blocked: no build/delivery blocker. Vehicle/reflection visual parity remains open; luminance expansion uses more native memory while serializer sizes retain their PC meaning. The intermittent damage-volume lock crash has not recurred or been causally explained. Uncaptured retail variants remain outside recovered coverage.

Next: inspect the queued D3D9 replay state at alloy draw 2207381 (`_work/build/dx9_compare/alloy_state.json`) and compare actual bound texture contents and vertex declaration/data against DX11. Matching constants/samplers eliminate those particular settings as evidence for the wheel discrepancy; do not tune shader arithmetic from screenshots. Separately verify the suspected Display2 live sampler LOD-bias translation against pristine source before changing it. Task remains owned and active.

Files touched: native display formats/device/streaming, display2 resource/context and new D3D11TextureFormats.h, Screenshot.cpp, selected-draw diagnostics, dx11_probe luminance/reference tests, cmake/dx11.cmake, README and phase board/analysis/ledger; ignored build/probe/reference/capture files. Prior session changes preserved.

## 2026-09-30 03:08 — session Codex visual diagnosis — T127

Did: corrected FX11 pass state ownership. D3D9 replay proves the alloy bands are expected; selected native draws locate the actual wheel corruption in the later puddle pass. Removed guessed complete FX11 blend/depth/stencil/raster objects so the imported PC FXB and render stages retain their live state. Added GPU state-preservation checks across ordinary and repeated/immediate effect applies. Found in / Belongs to Blur1PCDX11. No lower-phase source changes or push; follow-up work remains uncommitted.

Verified: standard Release errsum0 (`visual_fx_state_build.txt`). Hardware and WARP regressions pass along with prior probes. Queued minimized Showroom and DebugRb race exit zero, clean debug/missing-shader logs, both stills inspected. Native puddle draw now matches D3D9 GREATER/no-depth-write/stencil-replace state; wheel pixel remains unchanged and the reflection overlay is gone. Delivered standard exe `23C8A1BA1224B0E8DD72D7166C3A292CDCD46F5EBC94D512E5026A624F02A577`, PDB `D606F19B18E50D96217DA23A06A15CDE67479BC3C67F901EC545E589AD894AFF` and regenerated FX5 effects. Exe/PDB match Release outputs.

Blocked: none for build/delivery. Broader visual parity, the unreproduced damage-volume loading crash and uncaptured variants remain open.

Next: recover and verify the live sampler filter/address/border/LOD contract from pristine PC source. FX11 currently binds live gamma but retains compiled sampler defaults for the other properties. Distinguish Display2's encoded LOD bias from the old Display device API; preserve the actual PC anisotropy behavior. Add GPU sampling checks before claiming a fix. Task remains active.

Files touched: dx11_fxcompile/compile_fx.py, fx/FxContext.cpp, dx11_probe/main.cpp, README and phase docs; ignored reference captures/build/runtime logs. Other sessions' pending changes preserved.

## 2026-09-30 03:52 — session Codex visual diagnosis — T127

Did: committed FX pass state preservation as `96daf4ae`, as requested. Implemented live sampler address/filter/border/LOD binding and PC /16 bias encoding, with NONE disabling mip selection. Preserved PC maximum-anisotropy behavior recovered from pristine source. Found in / Belongs to Blur1PCDX11. No lower source changes or push.

Verified: standard Release errsum0 (`visual_live_sampler_build.txt`); independent D3D9 HAL passes 23 sampling checks; hardware and WARP pass eleven new live-binding samples and all existing regressions. Queued minimized Showroom/race exits zero, clean debug logs, stills inspected. Delivered standard exe SHA256 `F52D0D0EE81ACFA3A470EF30D2B467A7362593E3119BF4723450FDCE6794398F` and PDB `486F919881CD5D8323A5E6036CF93A1634E3C7FA33D18F69C834D9443870EB60`, both matching Release outputs, plus regenerated effects. Fresh D3D9 race reference and both native/D3D9 draw traces saved. Packed-font GPU output before repair proves NaN positions and zero alpha from valid SHORT2/UBYTE4 inputs (`packed_font_before.log`, expected probe failure exit10).

Blocked: no build/delivery blocker. Broader lighting parity, missing large race-position numeral, intermittent damage-volume crash and uncaptured variants remain open.

Next: finish the standard build of the faithful packed-font numeric conversion, rerun hardware/WARP output checks, deliver and verify the large numeral in a minimized DebugRb race. Then compare headlight/body lighting at actual D3D9/native draws. Task active; font fix not yet delivered at this checkpoint.

Files touched: native FX bindings/effect library, native sampler state/device, dx11_probe sampling/font checks, UI polygon-font shader, README and phase docs; ignored builds/runtime/reference traces.

## 2026-09-30 03:56 — session Codex visual diagnosis — T127

Did: repaired packed polygon-font inputs using native int2/uint4 followed by the numeric conversion performed by D3D9. Pristine UI declarations/storage establish the contract. GPU capture before repair proves NaN positions and zero alpha; after repair both hardware and WARP return all expected values. Found in / Belongs to Blur1PCDX11. No lower source changes or push.

Verified: standard Release errsum0 (`visual_packed_font_build.txt`), full hardware/WARP probes pass. Queued minimized DebugRb race exits zero with clean debug/missing-shader logs. Inspected `race_packed_font_final.png` confirms the large white position numeral is restored. Standard exe/PDB delivered, hashes match Release outputs: exe `7FF617DA6DF045A2D100B5E5DFB52C6166B8CF7B53EC8FFF1D9D9150C66A8580`, PDB `6BC17EC01B8E482280D6EF8145F43FB9862F389BF9954922CAFBC6BFE7682F7D`.

Blocked: none for this repair. Broader lighting parity, remaining packed UI paths, intermittent damage-volume crash and uncaptured variants remain open.

Next: inspect packed stroke/trail declarations and shaders for the same conversion fault; compare actual native/D3D9 road and vehicle lighting draws from retained race traces. Task active.

Files touched: UI vsPolygonFont.vsh, dx11_probe main.cpp/new polygon_font_checks.h, phase analysis/ledger; ignored build/probe/runtime capture files.


## 2026-09-30 04:18 — session Codex visual diagnosis — T127

Did: committed packed font fix as `afce7ba0`. Continued headlight isolation using actual native and D3D9 draw bindings; found corrupt native road depth and NaNs, with valid negative retail vehicle depth. Added opt-in bound built-in shader tracing and temporary scene-prepass diagnostic probe. No lighting arithmetic or depth-source engine change yet.

Verified: diagnostic standard Release errsum0, standard exe/PDB delivered, queued minimized headlight run and D3D9 replay exit zero. Compiled Default prepass signatures agree; headlight constants/states agree. Depth numerical plot and reference framebuffer inspected.

Blocked: none. Broader parity remains active.

Next: inspect all actual prepass writers for interface/arithmetic differences, isolate the draw creating the negative road wedge/NaNs, then repair the faithful native mechanism and verify GPU/runtime output. Packed stroke/trail paths remain open.

Files touched: native device diagnostics, dx11_probe main/new prepass_checks.h, phase board/analysis/ledger; ignored probe/build/capture artifacts.

## 2026-09-30 04:42 — session Codex visual diagnosis — T127

Did: recovered the retail road prepass depth interpolant from actual D3D9 draw 7047254 and repaired the native NO_WORLDNORMAL path. Added 128 GPU depth checks across 64 road permutations. Found in / Belongs to Blur1PCDX11; no lower-phase source changed.

Verified: standard Release and probe builds have zero errors; full hardware/WARP probes pass. Standard exe/PDB and regenerated effects delivered to _work/run with matching hashes. Minimized queued race exits zero, no severe D3D11 diagnostics. Per-draw depth and inspected headlight/final race captures confirm removal of the corrupt road wedge and restoration of headlight wash. Logs/captures: _work/build/road_depth_final and road_depth_{hardware,warp}.log.

Blocked: none. T127 remains in progress; remaining NaN depth pixels, packed UI and broader parity are unverified.

Next: commit this verified repair, isolate the first writer of a remaining NaN depth pixel, then verify packed stroke/trail inputs against the PC source.

Checkpoint: road prepass repair committed as f8344dfd; continuing remaining NaN depth and packed UI diagnosis.

## 2026-09-30 05:07 — session Codex visual diagnosis — T127

Did: preserved the shipped billboard zero-depth result in native shaders after recovering the loaded D3D9 instructions and verifying zero-multiply arithmetic on the GPU. Found in / Belongs to Blur1PCDX11. Road depth repair is committed as f8344dfd.

Verified: sequential standard/probe rebuilds succeed; hardware and WARP pass eight billboard depth checks plus previous checks. D3D9 reference passes25. Rebuilt standard exe/effects delivered; final queued minimized race exits0 with clean diagnostics and no nonfinite depth pixels. Logs and inspected captures: _work/build/foliage_depth and billboard_depth_final. The initial concurrent generator failure is superseded by the sequential rebuild.

Blocked: none. Full parity remains T127. The new stroke GPU capture reproduces NaN positions/UVs before conversion; UI repair verification follows.

Next: commit the billboard repair; finish hardware/WARP verification and deliver the packed stroke/trail/gradient/multiply conversions, then compare the resulting race UI with PC.

## 2026-09-30 05:15 — session Codex visual diagnosis — T127

Did: restored numeric SHORT2 input conversion for stroke/trail/gradient/multiply while preserving each pristine PC shader's coordinate and UV math. Billboard zero-depth repair committed as4a847184. Found in / Belongs to Blur1PCDX11.

Verified: captured actual stroke failure before repair (NaN/incorrect UV), then 88 output components pass hardware/WARP across all four paths. Full probes, standard Release and probe build pass; standard exe/PDB and regenerated shaders/effects delivered, hashes match. Queued minimized race exits0 with clean debug/missing-shader logs. Inspected final race and PC reference; empty purple power-up boxes match PC, while contact shadow needs a targeted check.

Blocked: none. Broader visual parity remains in progress; screenshot comparison alone does not establish a shadow fault mechanism.

Next: commit packed UI repair, trace native screen-blob shadow draw2809 resources/constants/output and recover its corresponding loaded D3D9 shader/state. Preserve accepted rendering decisions.

## 2026-09-30 05:35 — session Codex visual diagnosis — T127

Did: committed packed UI repair16f389a2; recovered actual PC screen-shadow draw7068883 and isolated native inputs. Fixed pixel parameter/array uploads to use the complete reflected span, faithfully following pristine D3D9. Found in / Belongs to Blur1PCDX11.

Verified: before/after actual GPU matrix binding, matching shadow/stencil texture contents, restored contact shadow in inspected final capture. Standard Release exits0/errsum0; standard exe/PDB/effects delivered, hashes match; queued minimized race exits0 and severe/missing-shader diagnostics are clean. Logs/captures: blob_shadow_before, blob_shadow_trace and blob_shadow_final.

Blocked: none. Full vehicle/reflection and rendering parity remains T127.

Next: commit the reflected-span repair, then compare the corrected race against PC for the next reproducible visual discrepancy. Keep diagnostic captures separate from delivered output.


## 2026-09-30 06:20 — session Codex visual diagnosis — T127

Did: committed reflected pixel-span repair1df3e064. Compared race paint constants, packed inputs and texture contents against actual PC draw7057314. Repaired the retail damage-volume name alias in native reflection/metadata and restored PC's existing vertex-default volume substitution. Found in / Belongs to Blur1PCDX11.

Verified: all98 recovered volume-using effects pass alias/reflection checks; three actual paint VS volume-alpha samples pass hardware/WARP. Standard Release exits0/errsum0; probe builds/full runs pass. Standard exe/PDB/effects delivered, hashes match; minimized queued race exits0 with clean severe/missing-VS diagnostics and actual GPU volume binding now R32G32B32A32_FLOAT / Texture3D. Evidence: paint_lighting_trace and vehicle_volume_final. Paint texture exact; cube/dent/scratch mip0 comparisons within one byte/channel; lighting constants match closely.

Blocked: none. Restored binding/default does not resolve or establish full vehicle paint parity.

Next: commit the volume binding/default repair, then compare environment cube-map mip levels and actual material outputs. Keep broader T127 active.

## 2026-09-30 06:50 — session Codex visual diagnosis — T127

Did: committed retail vehicle volume alias/default repair1839e1ca. Compared all vehicle reflection/damage mips and both actual packed paint vertex paths. Added opt-in real GPU vertex-output capture; continuing final rear-body brightness isolation. Found in / Belongs to Blur1PCDX11.

Verified: texture mip comparisons within BC1 byte rounding, exact PC/native vertex-buffer contents, shipped-instruction CPU/GPU comparisons for normals/UV/world/SH, finite SO values and matching zero control points. Standard diagnostic Release builds exit0/errsum0 and are delivered. Queued minimized native runs and headless PC reference replays exit0. Material-stage selected stills are visually close; full paint/frame parity is unverified.

Blocked: none.

Next: complete queued `post_paint_trace` native/PC input capture, compare scene and bloom textures before final colour composition, then recover and repair the first differing mechanism. T127 remains active.

Files touched: native game-device opt-in diagnostics, phase analysis/board/ledger; scratch evidence under _work/build.


## 2026-09-30 07:20 — session Codex visual diagnosis — T127

Did: completed final-composition input comparison; narrowed the bright rear panel to exact body draw1277 / PC7057320. Isolated a reproducible pixel constant-buffer getter observer effect. No production getter workaround added. Found in / Belongs to Blur1PCDX11.

Verified: four standard diagnostic builds exit0/errsum0 and delivered; queued captures and PC replay exit0. Exact diagnostic-enabled panel RGB matches within one byte. Texture/cube inputs match within BC1 rounding. Slot0 PS getter changes render output; texture/VS reads and PS slot13 getter do not. WARP baseline remains bright.

Blocked: none; earlier diagnostic-enabled material similarity cannot establish normal-launch parity.

Next: consume hardware no-debug baseline, isolate Default-scene versus vehicle getter timing, then compare actual bindings before/after the responsible transition and recover the binding fault. T127 remains active.

Files touched: native game-device opt-in selector/filter diagnostics, phase analysis/board/ledger, scratch evidence.


## 2026-09-30 08:14 — session Codex visual diagnosis — T127

Did: corrected the previous pixel-getter causality claim after isolation disproved it. Removed temporary input-layout cache auditing after zero collisions. Added opt-in post-draw shader/vertex capture and index-count filtering. Found in / Belongs to Blur1PCDX11.

Verified: latest standard Release exit0/errsum0 and delivered. All queued isolation/capture runs exit0. Ordinary current hardware launch has dark body; no production repair explains the change. Actual packed vertices match PC; finite GPU outputs and shipped SH arithmetic agree within 1.124e-8.

Blocked: none; stable normal-launch paint parity remains unverified.

Next: trace final colour matrix source/settings and binding, then recover the first verified differing mechanism. Keep paint brightness instability open. T127 remains active.

Files touched: native game-device opt-in diagnostics, phase analysis/board/ledger; scratch evidence under _work/build.


## 2026-09-30 08:27 — session Codex visual diagnosis — T127

Did: committed the verified native occlusion/particle initialization repair: enable the existing pristine PC setup for DEVICE_PCD3D11 and extend shader linkage checks to the affected stages. Found in / Belongs to Blur1PCDX11.

Verified: hardware and WARP pass all 147 built-in shader interface pairs. Standard Release visual_colour_matrix_build exit0/errsum0, delivered executable/PDB/effects. Queued minimized race colour_matrix_trace exits0 without missing vertex shaders or rejected draws. The colour matrix reflects register2/count4 and current CPU/GPU values agree; the earlier identity result remains unexplained.

Blocked: none; intermittent volume-lock crash and stable paint brightness parity remain open.

Next: consume the latest ordinary baseline, compare the current frame with the PC reference, and recover the first stable differing mechanism. T127 remains active.

Files touched: OcclusionQuery.cpp, particle Manager.cpp, dx11_probe/main.cpp selected linkage additions, phase analysis/board/ledger.


## 2026-09-30 08:38 — session Codex visual diagnosis — T127

Did: committed the verified PC stencil contract: retain CW/CCW banks and the two-sided enable flag, map bank orientation using the rasterizer, apply one-sided state to both faces and retain PC CCW reference/mask no-ops. Found in / Belongs to Blur1PCDX11.

Verified: pristine D3D9Device.inl comparison; hardware/WARP stencil_probe logs each pass 24 GPU stencil-byte cases. Standard Release visual_lut_capture_build exit0/errsum0 and delivered. Queued colour_lut_trace exits0. Current GPU LUT matches the PC's entire 131072-byte upload; current CPU/GPU colour matrix is identity again, so its variability precedes GPU upload and remains unresolved.

Blocked: none; colour/paint stability and intermittent volume-lock crash remain open.

Next: inspect live colour-correction setting in the queued native capture; recover the settings mechanism before proposing a colour fix. T127 remains active.

Files touched: native D3D11States helper and selected game-device stencil paths, dx11_probe selected GPU stencil check, phase analysis/board/ledger.

## 2026-09-30 08:55 — session Codex visual diagnosis — T127

Did: commit the verified PC luminance, per-sampler gamma and live sampler contract, with shared/immediate FX updates and prevention of legacy constants overwriting FX11 buffers. Preserve serialized/locked PC bytes while using expanded native luminance storage. Correct the probe's explicit fstream dependency, committed Get interface calls and effect-count threshold. Found in / Belongs to Blur1PCDX11.

Verified: indexed-source MSVC compilation passes 14 translation units; indexed probe links and queued hardware/WARP runs exit0, including 58 luminance samples, 48 exact round trips, 24 gamma transitions and eleven live samplers each. D3D9 reference passes23. Current standard Release visual_colour_setting_build exit0/errsum0 and delivered; queued race exits0. Both GPU lookup volume readbacks match all131072 PC upload bytes. CPU/GPU colour rows agree; live colour correction enabled; nonidentity correction directions agree with PC at different strengths.

Blocked: none. Matching the active timed post effect remains unverified; paint stability and intermittent volume-lock crash remain open.

Next: compare paint luminance/exposure inputs at the bright and dark draws before final composition; recover the first differing upstream mechanism. T127 remains active.

Files touched: native display/device/context/texture format and sampler paths, Display2 luminance resource/lock transport, FX shared/immediate binding, owned probe sources/headers and CMake reference target, phase docs.

## 2026-09-30 09:31 — session Codex visual diagnosis — T127

Did: isolated the entire bright/dark paint difference to live RearLightColour, using identical-input GPU replay and opt-in CPU upload evidence. Supersedes earlier paint/getter instability claims; no production workaround or shader tuning. Found in / Belongs to Blur1PCDX11 for native diagnostics; upstream reverse-light launch state remains unclassified.

Verified: private actual-mesh/material replay reproduces both RGBA outputs by changing only row7; hardware/WARP agree within one RGB byte. CPU shared upload and GPU agree at zero and .1 in two fresh combined scene captures. Queued runs exit0. Standard Release visual_rear_light_cpu_all_build exit0/errsum0; standard executable/PDB/effects delivered.

Blocked: none. Active timed post effect and neutral-launch reverse-light state are not matched; intermittent volume-lock crash remains open.

Next: compare protected final-composition textures and reflection/road output against PC at matching rear-light state. T127 remains active.

Files touched: NativeFX11.cpp opt-in CPU diagnostic; phase analysis/board/ledger. Private replay and capture harness stay under ignored _work/.


## 2026-10-02 23:08 — session Codex visual diagnosis — T127

Did: verify same-input final composition against D3D9 and capture road material/reflection inputs after matched-resolution PC/native runs. No production tuning. Found in / Belongs to Blur1PCDX11.

Verified: standard Release parity_oct02_build exit0/errsum0 and delivered exe/PDB/effects. Queued PC60, native60 and native unlocked races exit0. Actual final-composition hardware replay differs in five channels by one byte; WARP maximum one byte. Road static material textures within one decoder byte; live road sampler/constant contract agrees with PC.

Blocked: none. Native/PC lightmap residency differs; old road trace resolution and elapsed state differ. Intermittent damage-volume loading crash remains open.

Next: compare road lightmap at matching resident dimensions, then road vertex inputs and reflection producer. T127 remains in progress.

Files touched: phase analysis, board and ledger. Private replay/capture tools remain under ignored _work/.


## 2026-10-02 23:52 — session Codex visual diagnosis — T127

Did: restore retail saturation in the road prepass normal blend and remove the extra RoadTwoSpecN normal-axis swap for DX11. Found in / Belongs to Blur1PCDX11. The foreground noisy paving now renders smoothly.

Verified: actual retail SM3 bytecode versus captured native mesh/texture/constants. Road hardware comparison is byte-exact over 211,463 covered pixels; RoadTwoSpecN controlled-camera comparison is byte-exact over 291,035 pixels. WARP residuals remain explicitly bounded in analysis. Standard road_normal_clamp_build and road_twospec_axis_build exit0/errsum0; 1254 effects/693 built-ins regenerated. Queued native60/unlocked and updated native60 races exit0. Standard exe/PDB/effects delivered; executable hash agrees with build Release. Protected final road lighting inputs in road_paving_lights_oct02.

Blocked: none. Full reflection/lighting and uncaptured retail variant parity remain unverified; intermittent damage-volume loading crash remains open.

Next: compare foreground Road_LN_ND_NG / MaterialLights draw 7059193 against actual retail bytecode using the protected identical inputs. T127 remains in progress.

Files touched: RoadTwoSpecN.fx, Special/RoadSurface.h, phase analysis/board/ledger. Private GPU replay/capture artifacts remain under ignored _work/.


## 2026-10-03 00:16 — session Codex visual diagnosis — T127

Did: verify foreground road final lighting and the road reflection producer against actual retail shader bytecode; protect the next general scenery reflection draw. No production adjustment. Found in / Belongs to Blur1PCDX11.

Verified: road final-lighting hardware replay byte-exact over212,024 covered pixels; road reflection hardware replay byte-exact over56,827 covered pixels. WARP final-lighting max5/reflection max1. Both queued probes exit0. Native road reflection and general scenery reflection capture races exit0. Existing standard Release road repairs remain delivered; this checkpoint adds evidence only.

Blocked: none. Other material/reflection permutations and damage-volume crash remain open.

Next: consume queued default_lod_replay hardware/WARP results and compare the captured general reflection material against retail draw7048564. T127 remains in progress.

Files touched: phase analysis, board and ledger. Private tools and replay artifacts remain under ignored _work/.


## 2026-10-03 00:25 — session Codex visual diagnosis — T127

Did: verify the selected general scenery material through reflection, normal/depth prepass and final lighting using actual retail shaders and identical protected inputs. No production tuning. Found in / Belongs to Blur1PCDX11.

Verified: reflection hardware exact on captured and controlled cameras; prepass hardware normal colour and R32F depth exact; final lighting differs by one byte in one channel. WARP bounds and one reflection coverage residual recorded in analysis. All queued captures/private replays exit0. Existing standard road fixes remain delivered.

Blocked: none. Broader variants and intermittent damage-volume crash remain open.

Next: consume live driving_parity_oct03 batch (PC60/native60/native unlocked), inspect compressed videos and final stills for moving rendering differences, and classify the next reproduced fault. T127 remains in progress.

Files touched: phase analysis, board and ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 00:41 — session Codex visual diagnosis — T127

Did: repair DX11 splash PS and ordinary-particle signature registers, preserving the retail stage selection and shader math. Extend the signature regression to166 actual stage pairs. Add the FX pass name to existing bounded debug-layer diagnostics. Found in / Belongs to Blur1PCDX11.

Verified: standard moving_shader_links_build and moving_binding_diagnostic_build errsum0;693 native built-ins regenerated/embedded; standard exe/PDB/effects delivered. Signature check passes166 pairs. Queued corrected moving native60/unlocked races exit0; both prior linkage errors are gone. PC driving reference reaches133mph/60Hz. Native moving performance remains about6fps; cube/2D binding error persists and is identified as ScrollFade_LN_NL / Material. Native video requests are unsupported; these checks use one final still.

Blocked: none. Performance, ScrollFade binding, broader visual variants and intermittent damage-volume crash remain open.

Next: consume scrollfade_moving_oct03 selected-draw capture and recover the cube sampler's actual resource/default mechanism against retail before changing binding. T127 remains in progress.

Files touched: SplashCamera psSplashCamera.psh, dynamic Particle.h, native PCD3D11GameDevice diagnostics, owned dx11_probe linkage check, phase analysis/board/ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 00:54 — session Codex visual diagnosis — T127

Did: recover PC cube-sampler reads with bound2D textures and repair the native FX dimension mismatch. Add direct PC/native GPU regressions, preserving valid cubes. Found in / Belongs to Blur1PCDX11.

Verified: PC67 GPU checks; native54 checks on hardware and WARP without debug errors; standard scrollfade_cube_binding_build errsum0 and exe/PDB/effects delivered. Queued moving native60/unlocked both exit0/60s/wait0; prior linkage and cube-dimension errors gone. Moving performance remains poor. Owned-process sampling identifies repeated diagnostic getenv calls as a substantial CPU cost.

Blocked: none. Broader visual variants, slowdown and intermittent damage-volume crash remain open.

Next: cache process diagnostic options, build/deliver, repeat moving60/unlocked, and profile remaining hot paths. T127 remains in progress.

Files touched: native D3D11Effect texture binding, owned cube_binding_checks and D3D9 sampling reference, owned probe include/check hunks, phase analysis/board/ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 01:20 — session Codex visual diagnosis — T127

Did: cache hot launch-time native diagnostic options and retain this session's bounded GPU evidence helpers. Found in / Belongs to Blur1PCDX11.

Verified: standard diagnostic_cache_build errsum0 and delivered; indexed2/2 translation units compile. Queued moving60/unlocked exit0; further debug-enabled60 exits0 without validation errors. Environment scanning drops from the leading sampled costs. Car reaches132mph. Dynamic vertex staging maps now dominate the unlocked profile (665/1275 caller stacks).

Blocked: none. Native dynamic locks ignore the pristine caller's discard/no-overwrite flags; visual parity and damage-volume crash remain open.

Next: finish the native dynamic-lock repair and queued GPU retention regression, then consume moving60/unlocked verification and profile remaining cost. T127 remains in progress.

Files touched: owned NativeFX11 cache hunks, owned D3D11GameDeviceNative diagnostics (separate alpha-test edits excluded), phase analysis/board/ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 01:39 — session Codex visual diagnosis — T127

Did: forward retail discard/no-overwrite promises to native dynamic vertex/index maps, removing staging readbacks. Add the standard GPU regression. Repair the reported private delivery/console wrapper. Found in / Belongs to Blur1PCDX11.

Verified: standard builds errsum0; indexed2/2 translation units compile;64 queued GPU draws pass on hardware and WARP without debug errors. Standard EXE/PDB/effects delivery verified. Moving60/unlocked and corrected-wrapper debug60/unlocked all exit0, no previous validation/lock failures. Locked-file failure prevents launch; helper output is private. Final still reaches131mph. Remaining texture-view creation cost profiled.

Blocked: none. Broader visual parity and intermittent damage-volume crash remain open.

Next: build/test the current-view reuse candidate, compare fresh/reused hardware/WARP sampling across resource/gamma/null/reload transitions, then verify moving60/unlocked and profile. T127 remains in progress.

Files touched: owned D3D11Context lock hunks, owned cmake diagnostic target, dynamic_buffer_checks/reference, phase analysis/board/ledger. Private harness remains under ignored _work/.


## 2026-10-03 01:53 — session Codex visual diagnosis — T127

Did: reuse the FX variable's retained native texture view when resource/device/active descriptor match. Preserve gamma and resource changes, null binding and reload. Found in / Belongs to Blur1PCDX11.

Verified: standard build and diagnostic target errsum0/exit0; indexed4/4 source units compile;84 fresh/reused GPU comparisons pass on hardware and WARP without debug errors. Standard EXE/PDB delivery verified. Moving debug60/unlocked exit0/46s/wait0, no previous validation/lock/view failures. Final still reaches134mph. Unlocked engine reports roughly25–32fps; parity remains incomplete.

Blocked: none. Broader variants and intermittent damage-volume crash remain open.

Next: cache repeated reflected variable lookups with effect-reload invalidation; verify uniform/resource/reload behavior on hardware/WARP, then moving60/unlocked and remaining CPU costs. T127 remains in progress.

Files touched: owned D3D11Effect/Formats headers and implementations, owned NativeFX11 binding hunk and cmake diagnostic target, texture_view_reference, phase analysis/board/ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 02:09 — session Codex visual diagnosis — T127

Did: index stable native FX reflection at load; preserve alias and absent-name behavior, clear on reload, keep render-time reads immutable. Found in / Belongs to Blur1PCDX11. The user's reported private copy/visible-console fault was repaired earlier in this continuation.

Verified: standard build/diagnostic target errsum0/exit0; indexed2/2 units compile; hardware/WARP84 paired view comparisons plus12 changed-uniform GPU draws pass, including renamed/missing variables on reload and vehicle alias. EXE/PDB delivered and hashes match. Moving debug60/unlocked exit0/46s/47s/wait0, no validation/lock/view failures; coherent131mph still. GetVariableByName disappears from the owned main-thread sample. Rendering remains25.1–29.0fps in the profiled moving fixture.

Blocked: none. Performance parity, broader variants and intermittent damage-volume crash remain open.

Next: instrument remaining SRV creation reasons in a bounded opt-in fixture, distinguishing live resource/gamma changes from cube/2D defaults; use recovered binding behavior to remove proven redundant work. Then hardware/WARP and moving60/unlocked verification. T127 remains in progress.

Files touched: owned D3D11Effect header/implementation, texture_view_reference, phase analysis/board/ledger. Private artifacts remain under ignored _work/.


## 2026-10-03 03:09 — session Codex visual diagnosis — T127

Did: finish bounded SRV cause statistics and actual-input crash composition replay; focus on clarified intermittent geometry beyond the right barrier. Native reproduction saved; no guessed visual fix.

Verified: clean standard build errsum0 and delivery hashes match; selected PC/native crash replay max1 byte on hardware/WARP, including unlocked capture. PC compressed reference exit0. Three scrape traces exit0; sampled pixels miss the fault. Opt-in colour trigger builds errsum0; refining its first crash-fringe false positive to target horizontal strips.

Blocked: none. Affecting draw/root cause unconfirmed; parity remains incomplete.

Next: catch an affected strip, identify its GPU producer and compare pristine PC mechanism; repair and verify60/unlocked, remove temporary diagnostics, deliver and commit own changes.

Files touched: own temporary native Present diagnostic and phase analysis/board/ledger; private captures/replays/logs under ignored _work/.


## 2026-10-03 — session Codex visual diagnosis — T127 barrier scrape repair

Did: identify stale GPU particle vertices behind the saturated barrier strips; recover retail's true pass-flush default and restore it under the actual native DX11 build guard. Remove temporary diagnostics and the failed shared-range publication experiment. Found in / Belongs to Blur1PCDX11; PC own-executable paired reference remains clean.

Verified: explicit native false/true isolation reproduces/clears malformed geometry; retail constructor/render/flush functions recovered read-only. Corrected standard Release errsum0; compiled native object confirms true and the flush call. Standard EXE/PDB delivered with matching hashes. Four final queued early/late scrape runs, 60-cap/unlocked, exit0/199s/wait0; four inspected stills clean with no debug configuration override or DX11 diagnostic environment. Actual render rate below60; performance gain from this glitch is not established.

Blocked: none for this repair. The initial wrong build macro excluded the attempted default change; its runs were not validation of the final fix. Broader T127 parity, uncaptured variants and intermittent damage-volume crash remain open.

Next: assess existing material SRV creation statistics and recover safe ownership/invalidation before further performance changes; verify any resulting change on hardware/WARP and moving60/unlocked.

Files touched: own dynamic/source/View.cpp gate/default and phase analysis/board/ledger. Private captures, retail recovery and discarded experiment artifacts remain under ignored _work/ only. Commit own repair/docs only, as previously authorized; no push.


## 2026-10-03 — session Codex visual diagnosis — T127 texture ownership and reported recurrence

Did: retain equivalent linear/sRGB native views for the real engine texture lifetime, including serialized assets and streaming replacements. Investigate the user's renewed right-railing glitch; add and then fully remove temporary locked-buffer and compressed-video diagnostics. Preserve the recovered retail pass-flush default; no speculative visual fix added.

Verified: hardware/WARP each pass228 paired GPU comparisons,12 uniform checks,12 destruction markers. Standard asset build and clean diagnostic-removal build errsum0. Moving cap60/unlocked pair exit0/103s; completed locked-buffer diagnostic pair exit0/113s, no still-locked draw comparison triggered. Two compressed videos,720 frames each, ffmpeg/game exit0/143s. Inspected strongest colour candidates do not identify the original malformed strips. Clean standard EXE/PDB delivered through queue and hashes verified. Runtime rates remain variable; no controlled overall speedup established.

Blocked: the returning visual fault is not yet isolated. The earlier clean stills are insufficient to claim it fully repaired. Diagnostic attempts also encountered a loading resource wait timeout and a vehicle-reset AI null crash; the first full-size recorder attempt failed, then was bounded and verified. All diagnostic source changes removed. Broader parity remains open.

Next: obtain an affected frame behind the right railing, capture its producer and compare actual GPU vertex/state data with the PC mechanism. Commit only the verified view ownership change and these owned docs, as already authorized; no push.

Files touched: D3D11Formats.h/cpp, PCD3D11Device.cpp, D3D11TextureLoad.cpp, dx11_probe/texture_view_reference.cpp, two-line native helper dependency in cmake/dx11.cmake, owned phase docs. Temporary diagnostics removed from DynamicVertexBuffer.cpp and PCD3D11GameDevice.cpp; scratch evidence under ignored _work/.


## 2026-10-03 — session Codex visual diagnosis — T127 railing-focused follow-up

Verified: clean delivered executable, queued scrape_recurrence_barrier_oct03 exit0/51s/wait0; existing trace samples(.95,.49) at40s, no saturated producer at that pixel; final still lacks the earlier malformed strips. Texture ownership committed e03536b0. No source changes or diagnostic instrumentation added. Board remains in progress.

Next: await confirmation whether the displayed unlocked-video pink band is the returning fault, then trace its producer with an affected frame. Recurrence remains open; a clean selected pixel is not a complete repair. Evidence under ignored _work/build/scrape_recurrence_barrier_oct03.


## 2026-10-03 — session Codex visual diagnosis — T127 racing lookup and PC scrape reference

Did: measure actual racing CPU samples, hash reflected parameter names at load using FX11-owned string lifetime and exact equality; preserve reload, aliases and missing-name semantics. Capture a fresh lower-PC wall-scrape compressed reference without lower-phase edits. Correct older7-frame reference coverage.

Verified: isolated lookup medians approximately4x faster with identical hit counts; racing FindVariable sample counts reduced at60-cap/unlocked. Standard Release exit0/errsum0;693 builtin shaders compile. Queued hardware/WARP broad probe and owner-view GPU checks pass. Moving cap60/unlocked exit0/101s; standard EXE/PDB delivered with matching hashes. Lower-PC reference exit0/49s,600frames spanning9.98seconds; inspected still has normal right-wall sparks. No whole-game FPS claim.

Blocked: none for verified optimization. Returning right-railing geometry remains unisolated; clean stills/reference do not prove it fixed. Broad parity remains incomplete.

Next: isolate the GPU producer in a confirmed affected right-railing frame; independently audit remaining EffectKey normalization cost. Commit own verified optimization and notes as authorized, no push.

Files touched: D3D11Effect.h/cpp and own phase board/analysis/ledger additions. Private profiles, lookup comparison, GPU logs and PC compressed reference under ignored _work/build/racing_profile*_oct03 and racing_reference_pc_oct03; no retained engine diagnostics.


## 2026-10-03 — session Codex visual diagnosis — T127 early-race railing sample

Verified: lookup repair committed7121dd08; queued unlocked early-race scrape trace32s, pixel(.95,.49), one still, exit0/41s/wait0. No original saturated strip in this selected sample. No source changes or diagnostic instrumentation added. T127 board remains in progress with recurrence unresolved.

Next: obtain confirmed affected-frame evidence and isolate the GPU producer behind the right railing; selected clean samples are insufficient to claim a repair. Private evidence under ignored _work/build/scrape_recurrence_early_railing_oct03.


## 2026-10-03 — session Codex visual diagnosis — T127 extended right-railing checks

Did: reject and remove the EffectKey normalization experiment after complete API benchmarks show no benefit. Confirm the reported fault is behind the right railing only. Capture longer compressed Promenade scrapes with a temporary native recorder, then remove that recorder exactly. Explicitly select verified retail routes and compare Amboy against the lower PC executable.

Verified: normalization reference bytes identical but controlled complete benchmarks regress; pre-edit source bytes restored. Promenade60/unlocked recordings each1800frames, game/ffmpeg/queue exit0,160s/wait0; bounded colour candidates and early scrape frames do not reproduce the original strip. Amboy_1 PC60/native60/native unlocked exit0,81s/wait128 with AI routes27; coherent inspected stills. Final clean standard Release exit0/errsum0; normal EXE/PDB delivery hashes match. Final clean moving60/unlocked Promenade pair exit0,82s/wait0; early stills lack the strip.

Blocked: recurring right-railing producer remains unisolated; clean captures do not establish a fix. Initial debug route0 selections lack AI data and crash on vehicle reset; corrected fixtures explicitly use route1. No AI or installed-data change and no retained diagnostic/fix attempt.

Next: obtain a confirmed affected right-railing frame and compare its actual GPU producer with the PC mechanism; continue valid-route vehicle/reflection coverage independently. Keep parity goal/T127 in progress. Commit own verification notes as authorized; no push.

Files touched: own phase board/analysis/ledger additions only after exact source cleanup. Ignored evidence: effect_key_oct03, railing_followup_oct03, railing_video_valid_oct03, amboy_valid_reference_oct03, railing_clean_delivery_oct03.


## 2026-10-03 — session Codex visual diagnosis — T127 packed skin indices and included-effect dependencies

Found in / Belongs to Blur1PCDX11. User correction retained: the returning coloured geometry is behind the right railing, never above the mirror. That recurrence is still open. Independently isolated a native-only Haruna skinned fragment to Default_Skin draw1003. Retail SM3 replay and actual captured UBYTE4 input establish integer/float shader input mismatch; corrected native bone-index declarations in both Common/Parameters.h copies and MeshEffect.fx, preserving DX9 input and recovered palette arithmetic. No diagnostic engine hook remains.

Verified: broken baseline183 coverage differences; corrected retail Default_Skin hardware byte-exact and WARP2 coverage-edge differences/shared colour error<=1. Separate MeshEffect vertex geometry reference hardware byte-exact/WARP2 edges/shared error0. Both probes pass after complete regeneration. Corrected Haruna60/unlocked fragment ROI0 dark pixels versus pre-fix75/73 and PC0. Initial four normal races exit0/325s, final moving Promenade60/unlocked queue exit0/80s/wait0, selected railing stills clean without proving the intermittent report repaired.

Also fixed included .fx timestamp invalidation in native compile_manifest.py after a variant audit found60 stale MeshEffect wrappers. Real-FXC regression: editing only included Shared.fx changes binary hash, unchanged third run reuses output hash/mtime; independently staged HEAD-based script passes too. Complete standard build exit0/errsum0;1254 native FX11 variants and693 native builtins compiled, zero failures; all760 generated skinned declarations uint4. Verified normal EXE/PDB delivery and all776 generated skin-named FXO data files. EXE SHA2567ed96945f2e7368ffff71ed35ccf2ffa45b1986e4ee7dacf08030ca7889eec2f; PDB cc033d2bab1011f5397bf8b6b0dd99799c3841b9321c07595bbfcf7afcc582db. Evidence under _work/build/{skin_index_replay_oct03,mesh_skin_replay_oct03,fx_include_dependency_oct03,skin_index_complete_delivery_oct03}.

Blockers: none for these verified repairs. Original right-railing recurrence lacks a confirmed affected frame in current captures; no attribution to skinning is asserted. Next: capture an affected railing frame and identify its GPU producer, then compare recovered PC/retail mechanism. T127 and parity goal remain in progress. Commit only these source/documentation hunks as authorized; no push.


## 2026-10-03 — session Codex visual diagnosis — T127 original scrape conditions rechecked

Verified repairs committed8f01a6a4. User reports no visible artifact in current runs. Original30-second scrape, original debug settings, valid UK_Brighton_1: queued60-cap/unlocked normal executable races both exit0, queue108seconds/wait0/no timeout; inspected full-size right-railing stills clean and saved logs contain no native validation/linkage/lock failures. Evidence: _work/build/railing_original_conditions_oct03. No engine changes or instrumentation added.

Next: continue remaining native/DX9 variant parity; capture exact GPU producer if the intermittent right-railing strip recurs. T127/parity goal remain in progress; current clean observations do not establish that the separate skin repair caused the original strip. Standard delivered executable/shader data remain the verified8f01a6a4 repair. Commit this bounded follow-up as authorized; no push.

## 2026-10-03 — session Codex visual diagnosis — T127 city coverage and alpha audit

Six Observatory/Gracia PC60/native60/unlocked normal races exit0, queued206s/wait0, valid AI data, selected stills compared. User observes no artifact; intermittent right-railing report remains unproven. Separate shrub lead: captured Billboard actual after-draw alpha enable0 matches PC schedule, no visual causality asserted.

Private D3D9/native hardware/WARP matrix proves65280/524288 fractional-alpha coverage differences on UNORM. Actual quantized-byte comparison matches D3D9 exactly; GPU float sampling byte-exact and native hardware UNORM output alpha bytes match PC. Float-target comparison instead exactly matches float32(reference)*float32(1/255), all524288 samples; direct division misses504. Last probe exit0/1s/wait0; last selected shrub capture exit0/33s/wait0. Evidence _work/build/{parity_route_inventory_oct03,parity_city_reference_oct03,observatory_shrub_trace_oct03,observatory_shrub_inputs_oct03,alpha_fractional_reference_oct03}.

No production edits or guessed alpha quantizer; no new engine diagnostics. Standard delivery remains8f01a6a4. Blocker for alpha repair: format-dependent conversion not fully recovered; other parity work remains possible. Next: extend references across float16/other UNORM targets, recover exact comparison, implement and validate60/unlocked; independently replay shrub producer before modifying foliage. T127/full parity goal remain active. Commit only own notes/board as authorized; no push.

## 2026-10-03 — session Claude DX11 continuation — T127 alpha-test format contract

Did: repaired double-encoded UTF-8 in the phase docs and committed the pending tree as `ccb9a5f3` at the user's request (T148 recovered vehicle techniques, per-draw `BindAlphaTest` placement, Sept 29-30 notes). Recovered the D3D9 alpha-test comparison for every measured target format (analysis.md) and implemented it natively: `alpha_test.py` `BlurPCAlphaConvert`/`BlurPCAlphaFormat`, `AlphaTestFormat` in `BindRenderTargets`, reference `r * (1/255)`.

Verified: D3D9 matrix fit 0/524,288 mismatches on nine formats; native hardware and WARP replay 0 mismatches on all nine; control without conversion fails as expected. Standard build errsum 0, all 4,913 indexed effects regenerated; EXE/PDB/effects delivered and hash-verified. Queued Observatory native60/unlocked exit 0, no unmeasured target format. Evidence: `_work/build/{alpha_format_matrix_oct03,alpha_native_matrix_oct03,alpha_format_race_oct03}`.

Blocked: none. Other-vendor D3D9 alpha behaviour remains unmeasured.

Next: the Observatory billboard shrubs draw a darker full-quad rectangle on native (PC is clean). Compare the Billboard draw sequence and its non-alpha-tested writes against the D3D9 replay.

Files touched: tools/dx11_shadercompile/alpha_test.py, display device d3d11/D3D11GameDeviceNative.cpp, docs/blur1pcdx11/{analysis,LEDGER,BOARD}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 shipped prepass clip

Did: committed the alpha-test format contract as `fc50e064`. Let the opt-in `BLUR_DX11_DUMP_FX` dump accept `*`, dumped all 3,336 retail shaders from an Observatory race, and found that every shipped non-opaque `PrepassPS` kills `alpha*lodfade < 0.5`, which the leaked source lacks. Added that clip to `Common/Pixel.h` under `BLUR_DX11`.

Verified: retail/native discard comparison matches for all 115 indexed prepass passes; standard build errsum 0, 1254/1254 effects; EXE/PDB/effects delivered with hash checks; queued Observatory native60/unlocked exit 0 with no billboard shrub rectangles. Evidence `_work/build/{retail_fx_dump_oct03,alpha_format_race_oct03}`.

Blocked: none.

Next: audit the retail pass dump against source compiled for ps_3_0/vs_3_0 to find further shipped shader revisions.

Files touched: code/amax/game/Shaders/Common/Pixel.h, fx/source/System.cpp, docs/blur1pcdx11/{analysis,LEDGER,BOARD}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 shader revision audit

Did: committed the prepass alpha clip as `b5d31dcd`. Built `tools/dx11_shader_audit/`, which compiles source passes with the retail-era D3DCompiler_42 and compares them with the retail dump. Recovered under `BLUR_DX11`: the depth-sample `abs`, the water `*NoDepth` techniques, the flare radius saturate, white SyntheticBillboard vertex colour, MeshEffect skinned bind-normal fresnel, and the road `_NW` zero normal with D3D9 `nrm(0)` semantics.

Verified: native audit 1,197/1,288 identical, with the remainder explained interface differences. D3D9/D3D11 zero-normal probes match on hardware. Standard build errsum 0, 1254/1254 effects; EXE/PDB/effects delivered. Brighton detail 1 (PC/native60/unlocked) and Observatory native60/unlocked exit 0. Evidence `_work/build/{shader_audit_oct03,shader_audit_dx11_oct03,road_nw_zero_normal_oct03,shader_revisions_oct03}`.

Blocked: the Blur1PC D3D9 capture at graphical detail 1 is black (Blur1PC fault, not fixed here).

Next: dump retail shaders on other tracks (water, night, perks) and rerun the audit; trace the 8 "VS object has no native shader" draws (caller 0x01499128).

Files touched: Shaders/{Road.fx,Road.h,RoadTwoSpec.fx,Water.fx,WaterCubeMap.fx,WaterFlow.fx,SyntheticBillboard.fx,Effects/LightFlare.fx,Perks/MeshEffect.fx}, shader/misc/Resolve.h, tools/dx11_shader_audit/, docs/blur1pcdx11/{analysis,LEDGER,BOARD}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 native built-in renderers

Did: committed the shader revision audit as `72c52590`/`8b30804f`. Traced the 8 per-run "VS object has no native shader" draws to `C_BasicRender::BindColoured3D` through a module-relative caller in the diagnostic. Enabled embedded built-in shaders for BasicRender, FontRender and TextureRender under `DEVICE_PCD3D11`.

Verified: standard build errsum 0; queued Observatory native60 exit 0 with every renderer shader created and no missing-shader/open-file errors. Evidence `_work/build/vs_rva_oct03`.

Next: final regression at native60/unlocked; extend the retail shader dump/audit to other tracks.

Files touched: display/source/render/{BasicRender,FontRender,TextureRender}.cpp, device/d3d11/D3D11GameDeviceNative.cpp (diagnostic), docs/blur1pcdx11/{analysis,LEDGER}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 render-texture init and route regression

Did: fixed the native `C_RenderTexture2D` constructor, which left its slot index uninitialized; enabling BasicRender exposed this as a boot-movie crash on Downtown. Confirmed the retail effect dump is complete (all effects preload).

Verified: standard build errsum 0; 14 queued races (11 routes native60, 3 unlocked) exit 0 with clean logs and coherent stills. Evidence `_work/build/{retail_fx_dump_routes_oct03,route_regression_oct03}`.

Next: per-pass GPU parity for audited shaders is now limited to the explained interface differences; continue with remaining visual/state parity (Blur1PC detail-1 black frame belongs to Blur1PC).

Files touched: display2/source/context/D3D11Context.cpp, docs/blur1pcdx11/{analysis,LEDGER}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 resolution, MSAA and device reset

Did: user reported a low internal resolution. Native `C_DeviceParams::Setup` overwrote the configured 1920x1080 and MSAA with 1280x720 and no MSAA; it is now a PC no-op, as in D3D9. Implemented native `CreateDeviceVolatile`/`DestroyDeviceVolatile` (swap chain resize and fullscreen state, back buffer and window targets). Fixed the MSAA resolve, which used a typeless format.

Verified: standard build errsum 0; 1920x1080 MSAA 3/0 targets correct; MSAA edges resolved; runtime switch to 1600x900 works; MSAA 3 unlocked exits 0. Fullscreen not automated (unverified). Evidence `_work/build/lowres_title_oct03`.

Next: crowd-flag built-in VS/PS linkage errors; user check of fullscreen start.

Files touched: device/d3d11/{D3D11GameDevice.cpp,PCD3D11GameDevice.cpp}, docs/blur1pcdx11/{analysis,LEDGER}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 MSAA sample count

Did: native surfaces created 1 sample for any multisample option other than 2x/4x, and the user's option 3 is 8x. They now use the option's sample count. The target diagnostic logs sample counts.

Verified: standard build errsum 0; 8x targets created; matched no-AA/8x race captures show anti-aliased edges and equal brightness; 8x/4x debug-layer runs exit 0. The previous ledger claim that MSAA 3 edges were smoothed was wrong (1 sample).

Files touched: display2/source/device/PCD3D11Device.cpp, device/d3d11/D3D11GameDeviceNative.cpp (diagnostic), docs/blur1pcdx11/{analysis,LEDGER}.md.

## 2026-10-03 — session Claude DX11 continuation — T127 user confirmation

User confirmed the delivered build (`b27ce4f6`) works in their own fullscreen 1920x1080 8x MSAA setup: full resolution and anti-aliasing applied. This covers the fullscreen start that automated runs could not exercise.

## 2026-10-03 — session Claude DX11 — T127 shunt refraction rings black (investigation, stopped mid-task)

User report: shunt refraction rings render solid black (fullscreen 3840x2160, 8x MSAA, detail 4).
Measured in windowed 2564x1421 8x private runs (temporary env-gated traces and a player shunt gift, all reverted): rings/arches are `MeshEffectRefract / Material` (558 and 226 indices; arches use negative g_vColour); colour buffer slot = window resolve texture, resolved in RenderWindowMask before the refract pass, non-null on all 200 draws, mean ~95/255; constants sane; shader byte-identical to retail per the oct03 audit; before/after RT captures show the arches refracting correctly. Some stills still showed a dark red-veined arch, not yet attributed to a draw.
Not reproduced windowed. Remaining lead: fullscreen swap-chain reset recreates window targets (ResizeWindows); check whether the FX11 effect's cached g_tColourBuffer view (C_D3D11Effect::CreateTextureView reuses `previous`) can stay bound to a destroyed window texture. Checked: Display::D3D11::CreateTextureView reuses a view only when the view's own (referenced) resource is the bound one, so a recreated window texture cannot inherit a stale view; lead closed. The volatile reset (ResizeWindows) also runs in windowed runs. User later reported the black rings no longer occur; closed without an engine change. If it recurs, the open loose end is the dark red-veined arch seen in two stills before the refract pass.
No engine change; standard delivery unchanged.

## 2026-10-03 — session Claude DX11 perf — T187 DX11 frame rate (stopped mid-task, usage limit)

Bench: _work/t187/bench (1920x1080 windowed, vsync 0, BLUR2PC_FRAMELIMIT=0, debug-menu race start, 30 s stationary; queued via game_slot). Sampler with full stacks: _work/t187/prof.
Baseline: Blur1PC D3D9 400-525 fps; DX11 (b27ce4f6) 45-78 fps. Profile: FX binding (string-keyed lookups + a full FX11 pass Apply per immediate parameter set) ~55%; staging locks with an immediate GPU wait (HDR luminance readback ring, car light cube maps, crowd flag VB) ~16%.
Change 1 (uncommitted): NativeFX11 resolves each parameter name once per technique (interned name pointers) and defers the pass Apply to the device's next bind/draw (Display::D3D11::FlushNativeFX, called before every device shader/view/sampler/constant bind and draw; FX passes carry no render states). DX11 105-149 fps. Car body brightness in the start still now matches D3D9 (mean 101.2 vs 101.5; old DX11 119); cause not isolated.
Change 2 (uncommitted): persistent staging mirror per locked subresource of resources the GPU cannot render into (D3D9 MANAGED/SYSTEMMEM behaviour); GPU write sites call Display2::D3D11ResourceWritten to refresh mirrors. DX11 110-159 fps (one dip to 78); profiled run 122-173.
Both build errsum 0; delivered _work/run/Amax.exe a6a61655 (both changes). Not committed; no hardware/WARP probe or moving60/unlocked regression run yet.
Next: apply scratch patch batch2.py (lazy blend/depth/raster at draw with state-object caches, sampler cache, constant setters stop flushing FX early, cached context/state pointers, default vertex inputs bound once) and rebuild/bench. Then: RTV/DSV and non-owner SRV view caching (owner registry), FX11 redundant-bind filtering. Remaining profile: FX11 ApplyShaderBlock ~13%, legacy state churn ~15%.

## 2026-10-04 — session Claude DX11 perf — T187 continued (in progress)

Root cause of the user's ~50 fps: CPU cost in the native FX/lock paths (changes 1-2 above). After those, every DX11 run sat at exactly 144 fps (display refresh) at both 1280x720 and 1920x1080. Cause: PC D3D9 C_D3D9Device::SetPresentInterval is compiled out (#ifndef PLATFORM_PC) and PCD3D9Device presents with m_DeviceParams.m_PresentInterval (settings vsync); the native device stored the per-frame Graphics.Render.PresentInterval debug value (default 1) and always presented with sync interval 1. Native SetPresentInterval is now a no-op and Present uses the device parameter. Swap chain moved to FLIP_DISCARD (2 buffers, ALLOW_TEARING when supported, tearing flag only while not exclusive fullscreen; blt-model fallback if creation fails).
Further uncommitted changes: lazy blend/depth/raster objects applied at draw with descriptor caches, sampler state cache, constant setters no longer flush FX early, cached context/state pointers, default vertex inputs bound once; owned-texture SRV fast path; RTV/DSV cached per owned resource (surfaces now registered owners); FX11 SetRawValue skips identical writes and SetSampler skips an unchanged user sampler; dynamic buffers locked without DISCARD/NOOVERWRITE keep their contents on the CPU and upload with WRITE_DISCARD (particles); D3D9-style nested buffer locks (a particle "already locked" null lock crashed one run before this); per-parameter sampler memo and per-variable owned-view memo in NativeFX11; device alpha-test CB (b13) rebound only after an FX apply; 20 s FX apply trace gated by BLUR_DX11_TRACE_APPLY.
Same-batch 1920x1080 unlocked bench (debug race start, _work/t187/bench): DX9 639-667 fps, DX11 326-371 fps (was 45-78). Stills match DX9 as closely as before (mean abs diff ~12). All builds errsum 0; current build delivered to _work/run. Not committed; no hardware/WARP probe or moving60/unlocked regression run yet.
Remaining DX11-only cost (ms/frame vs DX9 profile): FX BeginPass +0.43, draws +0.42 (FX11 ApplyShaderBlock full-CB UpdateSubresource and rebinding), SetMaterial/SetPrimitiveStream +0.4.

Update (stopped, usage limit): further changes, all benchmarked and delivered except the last: legacy texture/sampler/pixel-shader binds skipped when the pass has a native FX pass (FxContext m_bNativePass, NativeFX11HasPass); FX11 ApplyShaderBlock skips identical VS/PS shader/CB/sampler/SRV binds (D3DX11InvalidateBoundState called at every device bind of those stages and at OMSetRenderTargets); topology cached; VSGetShader guard only for legacy draws; per-draw Now() trace reordered; alpha-test state dirty only on change. Same-batch bench: DX9 602-660 fps, DX11 362-412 fps (~62%); still diff vs DX9 mean 9.7. Delivered build = the draw-path-fixes build.
Last change (compiles, errsum 0, NOT benchmarked or delivered): direct memo pointers in S_Param and a per-thread direct-mapped owned-view cache in CreateTextureView. Next: bench it; check the cache's generation check against loader-thread owner releases; then partial constant-buffer updates in FX11 and SetVertexDeclaration/input-layout caching. Then regression runs (dx11_probe hardware/WARP, moving60/unlocked) before commit.

## 2026-10-07 — session Codex continuation — T187 graphics regression repair

Did: resumed from current workspace and bounded historical transcript. User reported that performance changes broke fullscreen graphics; prioritized that repair. Reproduced initial fullscreen flip-chain creation at desktop 3840x2160 while engine/depth stayed at configured 1920x1080, with Present 887a0001 errors and automation timeout. Restored committed blt presentation for initial exclusive fullscreen; retained flip for initial windowed creation and kept the chosen model across resets. Also fixed the pending direct-mapped texture-view cache race by holding the owner mutex during generation validation and AddRef. Preserved other work and prior delivered EXE/PDB under _work/t187/visual_regression/prior_delivery. No commit.

Verified: standard tools/build.sh Release errsum 0; EXE/PDB delivered after previous process exit and hashes match standard outputs (EXE 03855B9926DC278F8A2EA7C8833BAA5E1B090C771DA6D8E0B5442EC774809D0D; PDB A1215ACF2367F72614D699264BAF30407D26AED2D382996A0A5FD6C8061BD989). Queued minimized private-settings Observatory moving races at 1920x1080, MSAA option3/8x, detail4: fullscreen60 exit0/36s, fullscreen unlocked and windowed unlocked exit0/70s combined. Complete menu/race captures inspected; no four-part image or severe banding visible, no Present errors or severity0/1/2 validation diagnostics. Unlocked race reports around96-113 render fps with simulation around60Hz; these 8x-AA moving runs are not comparable to prior no-AA stationary benchmarks. dx11_texture_view_reference rebuilt with errsum0; hardware/WARP each pass all six texture kinds, alternating retained/fresh GPU views, uniform changes and resource destruction (exit0/1s combined). git diff --check exit0. Evidence: _work/t187/visual_regression/.

Blocked: none for this repair. The original performance-parity task remains incomplete; these checks do not establish full graphics parity or benchmark the newest shortcuts against D3D9. Full dx11_probe suite was not run in this continuation.

Next: user can test the repaired standard delivery with unchanged player settings. For further T187 optimization, first benchmark identical fullscreen/windowed resolution and MSAA on D3D9 and DX11, retain this fullscreen regression fixture, then profile remaining cost and run full hardware/WARP probes before considering completion. Do not describe parity as achieved.

Files touched in this continuation: phase BOARD/LEDGER/analysis.md; display/device/d3d11/PCD3D11GameDevice.cpp; display/device/d3d11/D3D11Formats.cpp; ignored _work/t187/visual_regression. Other inherited uncommitted changes were preserved.

## 2026-10-07 — session Codex continuation — T187 countdown letterboxing repair

Did: reproduced the user's countdown mask fault, compared the lower-phase D3D9 rendering and actual D3D9 upload, and traced the native mask. Found in / Belongs to Blur1PCDX11. The16x16 DXT5 mask's256 packed bytes were written into a128-byte-pitch staging map instead of the PC64-byte-pitch layout, leaving its lower half transparent. Added packed compressed-texture lock storage and row copies in the native Display2 context. Preserved all inherited optimization work. Updated BOARD/analysis; no commit.

Verified: standard tools/build.sh Release exit0/errsum0. Delivered Amax.exe and Amax.pdb from standard Release to `_work/run/` after confirming no delivered process was active; both hashes match build outputs. Queued minimized countdown runs60Hz and unlocked exit0, inspected vertical and horizontal openings now correct. Selected-draw GPU capture exactly matches all256 bytes of the D3D9 mask; prior capture had88 differing bytes. Evidence `_work/t187/countdown/`, including baseline/reference/fixed captures, original D3D9 trace, build.log, fixed_trace/mask_compare.txt and prior_delivery backup. git diff --check passes.

Limits/blockers: no blocker for this targeted repair. Two pre-existing shader-linkage errors (id343) occur before the countdown in both baseline and repaired runs; selected-frame trace also retains input/output alias unbinding warnings. These are not evidence against the mask-byte repair, but broader correctness is not established. Full hardware/WARP suite and DXT1/DXT3-specific tests not rerun.

Next: user can test countdown with the standard delivery. Continue T187 performance work only with matched settings and full regression checks, retaining this countdown fixture because DebugRb normally skips it. Performance parity remains incomplete. Changes this request: native display2/context/D3D11Context.cpp packed DXT lock handling, phase BOARD/LEDGER/analysis.md, ignored `_work/t187/countdown/` evidence.

## 2026-10-07 � session Codex continuation � user-requested full workspace commit

Scope: the user explicitly requested committing everything, including the inherited T187 optimizations, fullscreen and texture-view lifetime repairs, countdown packed-DXT lock repair, phase documentation, and the existing HDR assessment. The HDR document remains an assessment, not approval to implement HDR. This is a checkpoint; T187 performance parity remains incomplete.

Verification: retained the completed standard Release build (errsum0), delivered EXE/PDB hash verification, 60Hz/unlocked visual checks, texture-view hardware/WARP checks and byte-exact countdown mask comparison recorded above. No engine edits after that build. git diff --check passes. Existing shader-linkage diagnostics and full-suite coverage limits remain as recorded. No push requested.

Next: benchmark matched D3D9/DX11 settings and run full hardware/WARP regression coverage before further optimization or claiming parity.


## 2026-10-07 — session Codex T187 assessment — remaining optimization candidates

Did: reviewed the current native renderer and T187 profiling history in response to the reported remaining 30% FPS gap. Recorded source-backed candidates in phase analysis: FX parameter traversal/full dirty-buffer uploads, redundant input-layout/stream binding, legacy feedback queries/copies and mode-dependent presentation. No engine edits or commit.

Verification: source inspection only; historical profile numbers explicitly separated from current evidence. No build/runtime checks needed for documentation. Current delivered performance has not been measured in this session.

Blockers: none for the assessment; current CPU/GPU/Present attribution remains unknown. Next: capture matched D3D9/DX11 current-delivery frame times and CPU/GPU/Present costs in the user's scenario before implementing the highest-cost candidate. T187 parity remains incomplete.


## 2026-10-07 - session Codex T187 optimization - upload/sampler pass delivered

Did: profiled current D3D9/DX11 render threads; implemented full WRITE_DISCARD uploads for ordinary FX11 constant buffers and epoch-invalidated per-slot legacy sampler memoization. Removed temporary GPU/Present instrumentation. Corrected GPU fixtures' ClearState/FX-cache invalidation and added exact readback of 128 queued alternating original/clone draws with partial uniform updates. Owning decisions and evidence: analysis.md/decisions.md; scratch _work/t187/oct07_perf/. No lower-phase edits, commit or push.

Verification: standard Release errsum0 and verified EXE/PDB delivery, matching hashes recorded in analysis. Fullscreen 1080p/8x-AA original/final stationary pairs average365.03/374.05 FPS (~2.5%, with run variation); D3D9 about488. Early windowed gains were larger but overlapping later controls prevent a stable large-gain claim. Final moving races pass at60 FPS and unlocked, stills inspected. Hardware/WARP texture/partial-uniform/clone/queued-constant and dynamic VB/IB checks pass; probe/reference builds errsum0; git diff --check passes. Existing crowd shader id343 errors remain. Broad probe fails the same billboard case with original and optimized uploads after correcting fixture resets; later suite coverage remains pending.

Blockers/limits: PresentMon ETW access denied; timestamp spans do not prove GPU busy time; one-car DebugRb is not the full Career grid. This optimization pass is complete and delivered; T187 parity is not complete. Exact next step: matched final/original exclusive-fullscreen8x-AA Career-grid profiling, attributing FX traversal/submission and GPU busy time; separately diagnose baseline billboard prepass failure to unblock broad shader coverage. Task ownership released for continuation.


## 2026-10-07 - session Codex T187 commit - user-requested optimization checkpoint

User requested committing the delivered upload/sampler optimization pass, GPU fixture corrections, queued original/clone constant readback, and owning-phase performance/decision records. Retained completed standard Release errsum0, verified EXE/PDB delivery, 60 FPS/unlocked driving and hardware/WARP checks. No engine edits since that verification; git diff --check passes. Fullscreen benchmark average improves about2.5%; parity remains open. Existing crowd linkage errors and baseline billboard full-suite failure remain documented. No push requested.

Next: matched final/original fullscreen8x-AA Career-grid profiling, separating FX submission/traversal and GPU busy time; diagnose the baseline billboard prepass failure before claiming broad shader coverage. Ownership released for continuation.


## 2026-10-07 - session Codex T187 assessment - remaining roughly30% FPS gap

Did: assessed current committed renderer against DX9 and ranked remaining causes in analysis.md. Found in / Belongs to Blur1PCDX11. Identified alpha-state b13 rebinding invalidating all PS constant-buffer slots, repeated FX binding/dependency traversal, native VB/IB setters missing DX9 equality checks, remaining legacy constant uploads, and unmeasured GPU alpha/resolve/composition costs. No engine, shader, settings, build or delivery changes; no commit or push.

Verified: two queued minimized fullscreen1080p/8x-AA, vsync-off, unlocked races on delivered DX11/DX9 executables exit0. Approximately ten-second main-thread profiles after initial diagnostics contain606/611 samples: BeginPass11.55/3.76%, Present0.50/25.20%; overlapping sample shares, not expected speedups. Native confirms hardware/debug0. Recomputed existing throughput excluding30s readbacks; gap persists. Source comparison and Microsoft API contracts checked. Scratch scripts/logs/profiles and metric summaries: _work/t187/oct07_assessment/. git diff --check passes.

Limits: one-car DebugRb is not full Career grid; sampling perturbs execution and ends at game exit before requested20s. No new throughput claim or GPU-busy attribution; ETW access unavailable. Existing broad billboard probe/crowd linkage limits remain. This requested assessment is complete; T187 performance parity remains open.

Next: quantify changed/redundant PS CB bindings around the b13 handoff and FX binding traversal, plus VB/IB/layout calls; validate targeted changes with alternating matched Career-grid runs and diagnostics disabled. Isolate GPU contribution with resolution/AA scaling and per-pass timings. Task ownership released.

Files touched: docs/blur1pcdx11/{analysis,BOARD,LEDGER}.md only.

## 2026-10-07 - session Codex T187 bindings - implementation delivered

Did: implemented pre-resolved FX function/shared sampler bindings, PS b13-only FX invalidation, and redundant native VB/IB/input-layout elision with reset/diagnostic invalidation. Extended queued GPU constants coverage. Recorded implementation, decisions and complete benchmark evidence in the owning phase. Released ownership; T187 parity remains open. No commit or push.
Verified: standard Release and probe builds (zero errors); hardware/WARP texture/queued-constants and dynamic-buffer probes (all exit 0); ten alternating fullscreen stationary runs plus 60 FPS/unlocked driving (all exit 0), reviewed stills, and hash-matched standard EXE/PDB delivery. Existing two id343 crowd-linkage errors persist in both driving checks. Median FPS 375.81 -> 387.52, but a retained unexplained 243.30 FPS new-build outlier makes the all-run mean worse; overall FPS gain remains inconclusive. Evidence: _work/t187/oct07_bindings/ and phase analysis.
Blocked: no implementation/delivery blocker; full Career-grid attribution and the intermittent slow launch remain unverified. Existing broader billboard/linkage limitations remain.
Next: reproduce a slow launch with CPU/driver and GPU telemetry; count attempted/changed FX and geometry bindings; run per-change A/B on the user's full Career grid with recurring diagnostics disabled before claiming a reliable gain or DX9 parity.
Files touched: NativeFX11.cpp; D3D11GameDevice.h/.cpp/Native.cpp; render/postprocess/Interface.cpp diagnostic boundary; vendor/fx11/EffectRuntime.cpp; dx11_probe/texture_view_reference.cpp; phase BOARD/LEDGER/analysis/decisions; ignored _work/t187/oct07_bindings and standard build/run outputs.

## 2026-10-07 - session Codex T187 commit - binding/input checkpoint

User requested committing the delivered binding/input optimization pass and owning-phase assessment, decisions and validation records. No engine edits since verification. Rechecked standard Release errsum0, hardware/WARP probe exit0 records, completed fullscreen comparisons and 60 FPS/unlocked driving, and matching standard build/delivered EXE/PDB SHA256 hashes. Staged diff whitespace check required before commit. No push requested.

The measured FPS gain remains inconclusive because the unexplained slow launch is retained; DX9 parity, full Career-grid attribution and existing crowd/billboard limitations remain open. Ownership released. Next: reproduce the slow launch with CPU/driver and GPU telemetry, then count bindings and run per-change A/B on the user's full Career grid.

## 2026-10-07 — session Codex HDR — T238

Did: created Orca branch/worktree `uKER/blur1pcdx11-hdr` from `blur1pcdx11` e46ee524. Implemented native display-aware FP16/scRGB HDR, preserved extended scene values through final grading and FP16 windows/composition, added arbitrary peak/paper-white calibration with persistence and SDR fallback, restored all presenter state including shader class instances, and added float screenshot evidence and a production GPU reference probe. Corrected the old HDR assessment and recorded owning-phase facts/decision. No commit or push. Original parent/lower-phase sources unchanged.

Verified: standard Release `tools/build.sh` errsum0; shader/header and native blob regeneration completed (retail693/693, no shader failures). Standard-tree `dx11_hdr_reference` hardware/WARP exit0, eight peak calibrations80..10000 plus fractional live calibration/disable/resize/state checks; synthetic dynamic linkage verified on WARP only. Four queued minimized debug-menu Observatory runs (HDR60 windowed, HDR unlocked fullscreen, SDR-off unlocked fullscreen, HDR unlocked1600x900/noAA reset) exit0. Final standard EXE/PDB delivered to this child's `_work/run` with native FX assets and SHA256 matches; final delivered-build60-cap repeat exit0, peak470 nits and10104 pixels above240-nit paper white. PFM floats finite with minimum0. Reviewed stills, final verification preview `_work/t238/hdr60/race.png`; actual float evidence `_work/t238/hdr60/race.tga.pfm`. `git diff --check` passes. Evidence/logs in `_work/t238` and analysis.md. The queued final repeat completed before an attempted cancellation; no process was stopped.

Blocked: no HDR implementation/build/delivery blocker. Existing two id343 crowd linkage errors remain in HDR and SDR, broader billboard/marker artifacts remain outside this task. Hardware access violation in the optional synthetic class-linkage probe fixture is unresolved; WARP coverage is explicit. Other-panel visual appearance, monitor migration/live Windows HDR toggles, sustained luminance and performance impact are unverified.

Next: launch this child worktree's play.bat with Windows HDR enabled and review the physical panel. If metadata disagrees with measured display output, set Graphics.Render.HDR.Display.PeakNits and PaperWhiteNits through existing debug variables or documented launch overrides. Optional next validation: migrate the game between HDR/SDR displays and toggle Windows HDR during a race. Commit only if requested.

Files touched: native PC DX11 device/header and base native constant-binding hook; new D3D11HDROutput/D3D11HDRShaders headers; psToneMapCustom; Screenshot header/source; dx11_probe/hdr_output_reference; cmake/dx11.cmake (source list regenerated, unchanged); phase BOARD/LEDGER/analysis/decisions/hdr.md; ignored _work build/run/t238 assets and logs.

## 2026-10-07 — session Codex HDR — T238 emissive/sky follow-up

Did: reopened after the user's correct-launcher report of no visible HDR. Promoted reduced particle/lens-flare and postprocess downsample/bloom targets to FP16 for the floating output container. Removed racification's RGB upper clamp only with active HDR, preserved native FX b-registers through preprocessing/compilation, and bound HDR b12 after FX buffer flush. Added executable-local hdr_output.log for ordinary launches. Extended the GPU probe to actual sky/grade/presenter shaders and the actual racification FX5 pass, including binding reflection and rejection of shader fixture debug errors. No guessed source intensity boost. Lamppost square artifacts deferred as requested. Switched approval scenes to Tokyo Shutoko and LA Downtown as requested.

Verified: latest standard Release build errsum0, shader/header/blob regeneration; generated24 racification variants retain b12. Production GPU references hardware/WARP exit0 at peaks80..10000 and fractional calibration; actual sky radiance0/1/4/16 produces0/200/646.875/990 nits at white200/peak1000; actual FX5 RGB4/2/1 stays extended in HDR and clamps1/1/1 in SDR. Older delivered FX5 fails b12 regression. Initial fixture resource-slot/signature mismatches corrected before accepting results. Tokyo60, Tokyo unlocked fullscreen, Tokyo SDR off, Tokyo resize to1600x900/noAA, Downtown unlocked HDR and start-screen showroom all exit0, no queued DX11 validation messages. HDR data finite/nonnegative. Tokyo lamp441.46, lit windows310.20, neon425.50 and pickup447.49 photometric nits against white240; body median45.27. Source-specific measurements/caveats in analysis.md; full metrics `_work/t238/followup_results.json`.

Delivered: standard Amax.exe/PDB and native FX assets to this child's `_work/run`, matching EXE/PDB hashes in `delivery_lights_final.log`. Same child play.bat. Current verification preview `_work/t238/tokyo60/race.png` and float race.tga.pfm; brighter-sky scene `_work/t238/downtown_hdr/race.png`. Previews are clipped SDR and do not prove physical HDR appearance. `git diff --check` passes. No commit/push; original worktree clean.

Outstanding: physical HDR visual review after the user's report remains required; task is implemented/delivered awaiting that input. Sky range is preserved but sampled retail clouds remain below paper white; no claim every asset/lighting state produces HDR highlights. Synthetic dynamic class-linkage fixture remains WARP-only as previously documented. Cross-display/live Windows-HDR-toggle behavior, sustained panel brightness and performance impact remain unverified.

Exact next step: relaunch `C:/Users/uKER/orca/workspaces/Blur2PC/blur1pcdx11-hdr/play.bat` with Windows HDR enabled and review Tokyo Shutoko windows/neon/pickups/car lights and LA Downtown sky on the panel. If expected sources still look flat, collect this build's hdr_output.log plus the exact route/light and trace that source through scene/grade output; do not infer success from container maxima. Commit only on request.


## 2026-10-08 — session Codex HDR — T238 lamp-square fix

Did: investigated the user's startup lamp-head blocks and gameplay report. Whole-target FP16 scanning corrected an initial blob-shadow hypothesis to Default/MaterialLights exposure gamma. Matched actual retail FXB rsq/rcp semantics in native shader/common/Hdr.h using sqrt(abs(value)); preserved extended positive radiance, MSAA and existing exposure timing. Regenerated built-ins/native FX assets. Removed all temporary device/FX tracing and diagnostic shader replacements before final delivery.

Verified: parent startup and true HDR-off startup clean; HDR+8x reproduces. Actual pass textures/constants finite, staged shader diagnostic isolates exposure. Standard final build errsum0,693/693 built-ins. Queued HDR+8x startup60/unlocked finite scans:389/388 draws, no scene/DOF/bloom invalid RGB; separately recorded small luminance-reduction nonfinite values remain unverified. Tokyo Shutoko unlocked moving scan:944 checked draws, all RGB finite. Final production startup/unlocked Tokyo and SDR-off60 startup each exit0, no queued DX11 validation messages, reviewed stills clean. Final presented HDR PFM finite/nonnegative. Details and numeric limits in analysis.md and `_work/t238/square_fix_results.json`.

Delivered: standard EXE/PDB and generated native effects to this child's `_work/run`. Matching executable hash F9BCC4896FE62F4EA7CC91DC3DFF8F4A73F40635E57C1FDDD76D0DA622DFA244; matching PDB hashes in `_work/t238/delivery_square_fix_final.log`. Verification screenshots: `_work/t238/squares_final_startup/startup.png`, `_work/t238/squares_final_tokyo/race.png`. Same child play.bat. No commit/push or parent changes.

Outstanding: broader physical HDR review and the user's as-yet undescribed second issue. Startup luminance intermediate nonfinite values are recorded unknowns; do not infer they caused these lamp squares or introduce guessed clamps.

Exact next step: user relaunches `C:/Users/uKER/orca/workspaces/Blur2PC/blur1pcdx11-hdr/play.bat` to review the fixed lamp heads, then describes the second issue. If blocks recur, capture the exact scene/settings and locate the first invalid actual pass with the preserved diagnostic backups under this child's _work/t238; do not compare draw ordinals between separate runs. Commit only if requested.


## 2026-10-08 — session Codex HDR — T238 user-approved commit

Did: user confirms the second manifestation is gone and requests commit. Reviewed and staged only the HDR implementation, probes, regenerated CMake source list and owning phase docs on uKER/blur1pcdx11-hdr. Marked T238 complete for the delivered implementation and confirmed artifact repair.

Verified: previous final standard build errsum0 and delivered EXE/PDB remain current; no source changes since the successful startup60/unlocked, Tokyo moving and SDR fallback checks. User confirms artifacts no longer occur. Staged whitespace check passes; temporary tracing is absent. Verification stills: _work/t238/squares_final_startup/startup.png and _work/t238/squares_final_tokyo/race.png. Existing numeric/hardware limits and startup luminance intermediate unknowns remain recorded in analysis.md.

Outstanding: none for this requested commit. Cross-display and sustained-panel behavior remain documented verification limits. No parent/lower-phase edits, merge or push.

Exact next step: report the resulting HDR-child commit; continue only when the user requests further changes.


## 2026-10-08 - session Codex HDR range audit - T238 remaining over-white limits

Did: reviewed the HDR child at 2fbde954 at the user's request. Traced active scene/effects/reflection/postprocess/presentation storage and relevant shader clamps. Found three reachable raw-RGB A8 intermediates: point/spot-light prepass accumulation, both planar-reflection blur targets, and bloom feedback history. Also documented vehicle SH saturation, the conditional interior-glass reflection ceiling and the RGBM vehicle-light cubemap's maximum of eight. Recorded exact source paths, consumers, scope and exclusions in analysis.md. Found in / Belongs to DX11 HDR child. Phase docs only; no implementation, generated assets, runtime settings or delivery changed.

Verified: source allocation-to-consumer tracing and native UNORM mapping; recovered retail vehicle dp4_sat operations and compiler preference; active DOF/motion-blur inheritance of FP16. git diff --check passes. No new build or runtime test was needed for this audit. Actual above-limit input frequency and visual severity remain unmeasured; no new verification screenshot exists, and prior HDR screenshots are not evidence for these pass-specific findings. Startup luminance nonfinite-value unknown remains separate.

Outstanding: requested audit complete; identified range limits remain unfixed. No commit, push or parent/lower-phase changes. No blocker to reporting the source findings.

Exact next step: report the three storage ceilings and separate material limits. If implementation is requested, capture ranges for the three actual passes, preserve HDR range through their creation/reset paths, and verify at 60 Hz and unlocked rendering with SDR comparison; evaluate retail vehicle material bounds separately before changing their semantics.


## 2026-10-08 - session Codex HDR range fixes - T238 complete

- Owner: session Codex HDR range fixes. Found in / Belongs to DX11 HDR child. User requested fixing all six source-audited limits; no lower-phase fault correction or commit/push requested.
- Changed dynamic-light accumulation, planar reflection blur and bloom history to FP16 for the float native container. Extended vehicle light RGBM using RGBA16F and actual worker row pitch; original decoder retained. Shared vehicle SH/interior-glass helpers remove upper bounds only with active HDR; all 102 recovered vehicle FX sources receive the targeted SH extension at generation. Native HDR state binds VS/PS b12 and presentation restores both independently.
- Verification: standard Release and HDR probe builds exit0/errsum0; 693 built-ins regenerate without failures; hardware/WARP production-shader range references pass, old vehicle negative control fails as intended. Tokyo moving gameplay and HDR startup at60/unlocked, HDR-off startup60 and resolution/MSAA recreation all exit0 with no DX11 validation messages; final HDR readbacks finite/nonnegative. Source/SDR-helper checks retain retail bounds. Details and limits in analysis.md.
- Delivered Amax.exe/PDB and 4985 generated FXOs to _work/run; SHA256 matches in _work/t238/range_fixes/delivery.log. Preview: _work/t238/range_fixes/hdr_tokyo60/race.png. No commit/push.
- Blockers: none for these fixes/delivery. Physical HDR visual approval, WININT runtime reachability and the earlier luminance-reduction unknown are unverified. Exact next step: optional user physical-display review of the delivered build; no required implementation action remains.


## 2026-10-08 - session Codex HDR commit - T238 range repairs and base sync

Did: user authorizes committing the range repairs and incorporating Blur1PC changes since branching. Reviewed only this session's HDR engine/shader/compiler/probe changes and phase records for staging. Current Blur1PC tip 4ec6226e and DX11 tip e46ee524 are already ancestors of the HDR child; there are no incoming committed changes. No new merge or lower-phase changes are needed.

Verified: ancestry check exit0, HEAD..blur1pc and HEAD..blur1pcdx11 empty. Existing standard Release errsum0, hardware/WARP range checks, 60Hz/unlocked HDR startup/Tokyo gameplay, SDR fallback and reset results remain current; no functional source change since verification/delivery. EXE/PDB and generated FXOs delivered and hash-verified. Screenshot: _work/t238/range_fixes/hdr_tokyo60/race.png. Recorded WININT/physical HDR/luminance intermediate limitations remain unchanged.

Outstanding: none for the requested commit/base synchronization. No push requested.

Exact next step: report the resulting range-fix commit and that all current committed Blur1PC fixes are already incorporated.

## 2026-10-18 — session Claude x64 — T244, T245

Did: created worktree/branch `uKER/blur1pcdx11-x64` from `uKER/blur1pcdx11-hdr` 3223bbc7 and converted the DX11/HDR game to x64: arch-aware CMake (x64 D3DX/OpenAL selection, `/we4311 /we4302`), DemonWare and curl built from source (`cmake/demonware.cmake`, `tools/demonware_cmake/`), x64 OpenSSL 0.9.8i, `Core::PointerToSlot32`, and ~250 pointer-width fixes across core, system, scheduler, FX, renderingdata, UI, audio, particles, Gravity, portal and game code (three read-only audits for silent 32-bit accesses). Fixed the x64 UI sprite clear (DCBZ128 vs 136-byte sprites). Per user, removed all D3D9 and Xbox 360 code (720 files reduced, 238 deleted, jamfiles/CMake updated, d3d9/d3dx9 unlinked). Found T245 (Blur1PCDX11 constant-register guard) and applied it uncommitted in Blur1PCDX11 plus an identical stopgap here. Docs: `docs/blur1pcdx11/x64.md`, analysis, decisions (proposed build.sh architecture option).
Verified: x64 Release build errsum 0 (`_work/t244/build11.out`); exe PE32+ importing d3d11/dxgi/d3dcompiler only; queued minimized runs exit 0: startup/menus match the x86 HDR reference (`_work/t244/startup2/ac.png`), Observatory debug race at 60 Hz and unlocked with the D3D11 debug layer and zero validation messages before and after the removals (`_work/t244/race_*`; grid `_work/t244/race_clean_grid.png`). OpenSSL unit tests and TLS handshakes pass. Exe/PDB/fx11/OpenAL x64 delivered to `_work/run`.
Blocked: T245 needs a user-authorized commit in Blur1PCDX11 and merges through the HDR child; standard `tools/build.sh` cannot select x64 (proposed decision). Nothing committed.
Next: user review; on approval commit T244 on this branch, commit T245 in Blur1PCDX11 and merge it up (HDR, then x64) so the stopgap line resolves to the lower-phase fix; decide the build.sh architecture option in Blur1PC.
Files touched: cmake/{blur_common,dx11,demonware,targets}.cmake, CMakeLists.txt, tools/demonware_cmake/*, engine/game sources and jamfiles (see git status), docs/blur1pcdx11/{x64,analysis,decisions,LEDGER,BOARD}.md; Blur1PCDX11: D3D11GameDeviceNative.cpp, docs/blur1pcdx11/BOARD.md.

Commit (2026-10-18, user authorized): T245 committed on blur1pcdx11 as 0cb00815 (code only; the T245 board row in Blur1PCDX11 stays uncommitted beside another session's T233 edit), merged into uKER/blur1pcdx11-hdr as 4a467ae2 (that worktree's uncommitted T239 docs untouched), T244 committed on uKER/blur1pcdx11-x64 and the HDR branch merged into it. No push.

## 2026-10-18 — session Claude x64 — T244 follow-up

Did: moved the worktree to C:/AIProjects/Blur2PC/Blur1PCDX11HDRx64 (the HDR child to C:/AIProjects/Blur2PC/Blur1PCDX11HDR) on user request. Fixed the x64 model-loading crash the user hit in a copied install (RenderingData resource-allocator areas 32/96/192 on x64; BlockAllocator rejects sizes above its largest area). Per user, the player exe on this branch is the Master configuration (no developer menus/HUD/debug_values.xml); automated tests use the Speed build from _work/run_dev. Merged the Blur1PC retail-icon commit (T246) through the HDR child; kept this branch's Master flags beside it in overrides.cmake. Corrected x64.md: audio is DirectSound and no OpenAL DLL is needed; fx11/ is the only runtime file beside the exe.
Verified: Speed build errsum 0; 100 s main-menu idle and Observatory races at 60 Hz/unlocked exit 0 with zero DX11 validation messages; Master build errsum 0, its run exits 0, shows retail's start screen without developer text and leaves debug_values.xml untouched.
Blocked: none.
Next: none required; the icon rebuild of run (Master) and run_dev (Speed) follows this commit.
Files touched: cmake/{dx11,overrides}.cmake, BlockAllocator.cpp, renderingdata target/archive.cpp, docs/blur1pcdx11/{x64,LEDGER}.md.

## 2026-10-18 - session Claude x64 - T247 occlusion-query wait

Did: found the cause of the x64 showroom headlight/lamp flare flicker the user reported (flares gone for one frame, frames 295-297 of their capture). DynamicEffect::Light::C_Manager reads each light's occlusion query two passes after issuing it and treats an unavailable result as visibility 0. Counted reads per second with temporary instrumentation (reverted) at an unlocked rate: Blur1PC D3D9 0 not-ready, Blur1PCDX11 x86 0, HDR x86 0-23/s, x64 35-95% of reads. D3D11 C_OcclusionQuery::Visible used GetData with DONOTFLUSH and no wait; it now flushes and waits once End has been called since Begin, matching what D3D9 delivered. Also committed the T245 board row left uncommitted with 0cb00815.
Verified: x64 Speed and Master builds errsum0; unlocked start-screen transition and unlocked Observatory race exit0 with 0 DX11 validation messages; user confirmed the headlight flicker is gone on the x64 Master build. Frame-rate cost of the wait not measured. Why x64 runs the GPU a frame deeper than HDR x86 at the same fps is unknown.
Blocked: none.
Next: none for T247. The coloured orbs the user also reported are a separate HDR issue.
Files touched: display occlusion/d3d11/D3D11OcclusionQuery.{h,cpp}; docs/blur1pcdx11/{BOARD,analysis,LEDGER}.md.

## 2026-10-18 - session Claude x64 - T248 reflection flare orbs

Did: traced the orbs with real-speed asynchronous FP16 readback (temporary, removed) to scenery LightFlare sprites in the planar reflection, spread into discs by the T238 FP16 reflection blur. Restored retail A8R8G8B8 for the blurred reflection in `GameWorld/View/Reflection.cpp` (identical working-copy edit in x64). Withdrew the earlier 8-bit bloom and racification attempts; the original HDR racification effects are back in both run folders. Not committed.
Verified: x64 diagnostic runs at real speed: baseline 13-15 spikes per transition; blurred reflection at 8-bit with original racification 0, 0, 0. HDR and x64 rebuilt and delivered (see the board row).
Blocked: none. User confirmed the orbs are gone and authorized the commit.
Next: none for T248. Night-race reflection range (content above 1.0 other than flares) was not measured.
Files touched: GameWorld/View/Reflection.cpp; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md.

## 2026-10-18 19:45 — session Claude x64 — T249
Did: traced the car shadow that vanished about 0.1-0.5 s after the first Enter on the start screen in the x64 Master build (user report; HDR x86 unaffected). Bisected with real-speed runs and amplified-shadow stills (temporary, removed): x64 Speed kept the shadow, x64 Master lost it, so the fault is configuration dependent, not x64. Blob shadow inputs, casters, parameters and the screen-pass state matched between builds; GPU readbacks showed the blob texture passes drawing with blending off in Master because `SetBlendMode(AlphaPreMultiply)` found that mode cached after the UI changed blending through Display2. The D3D11 `BeginScene`/`EndScene` lacked retail's `Reset()`; restored it (`D3D11GameDevice.cpp`). Applied the identical working-copy edit in HDR and x64 for delivery.
Verified: Blur1PCDX11 Release, HDR Release, x64 Release and x64 Master errsum 0. x64 Master diagnostic run with the fix: every blob pass draws with ONE/INV_SRC_ALPHA and the blob texture stays at 11.2 after Enter (was 1.6). HDR old/new start-screen and menu stills match. x64 Speed Observatory races unlocked and at 60 Hz exit 0 with the debug layer on and 0 DX11 validation messages. Delivered EXE/PDB to Blur1PCDX11, HDR and x64 `_work/run` (x64 Master) and x64 `run_dev` (Speed); hashes match the build outputs. User confirmed the shadow on the x64 Master build.
Blocked: none.
Next: none for T249. Committed on Blur1PCDX11 at the user's request and merged through HDR and x64.
Files touched: Blur1PCDX11 display `source/device/d3d11/D3D11GameDevice.cpp`; docs/blur1pcdx11/{BOARD,analysis,LEDGER}.md.

## 2026-10-18 - session Claude x64 - T251 crowd flag NaN flashes

Did: traced the flashes near the start/finish arch (user report, HDR/x64) with an AI-driven Observatory lap (debug car page, car 1 controller AI) and a real-speed FP16 scene readback (temporary, removed): NaN texels on the crowd's waving flags. Pass drops and an effect-skip switch (temporary) isolated the built-in `psCrowdFlag.psh`; retail's bytecode for it uses `rsq`+`rcp` (abs input). Fixed with `sqrt(abs())` under `BLUR_DX11`. Applied the identical working-copy edit in HDR and x64 for delivery. A racification clamp was tested first and made no difference (reverted).
Verified: x64 Speed lap: NaN frames 268 before, 0 after. Before/after still: x64 `_work/t251/flag_before_after.png` (flag with black fringe and red haze before, clean after). Builds and delivery: see board row.
Blocked: none.
Next: none for T251. User confirmed the flashes are gone; committed on Blur1PCDX11 at the user's request and merged through HDR and x64.
Files touched: Blur1PCDX11 `gamesys/crowd_system/Shaders/psCrowdFlag.psh`; docs/blur1pcdx11/{BOARD,analysis,LEDGER}.md.

## 2026-10-20 — session Codex tool relocation — T252

Did: moved all 9 project-added tool directories in this worktree from code/tools to root tools, including existing edits, untracked files and local caches. Original leaked tool directories stayed in place. Updated build/CMake dependencies, Python imports/project-root depths, relative HDR probe includes where applicable, commands, metadata provenance and documentation references. Shared AGENTS/workflow policy and accepted D18 now reserve code/tools for the original source tools. Historical documentation paths were updated mechanically; no gameplay or rendering changes. No staging, commits or pushes.
Verified: Documented x64 variant of tools/build.sh regenerated CMake/headers/shaders and eight DemonWare libraries. Full Amax build blocked by C2082 in code/mercury/library/common/system/source/network/SMTPClient.cpp:28: local hostname redeclares the Connect parameter. This file was already modified at startup and was not edited by T252. Relocated dx11_probe builds with errsum 0. Existing delivered Master EXE/PDB preserved; x64 delivery pending this unrelated source fix. Tool payload hash/existence checks, Python 3 syntax checks and case-insensitive old-path scan are recorded in Blur1PCDX11HDRx64/_work/t252/verification.json; original master worktree remains clean.
Blocked: Full x64 build/delivery only: pre-existing SMTPClient.cpp hostname C2082, outside T252.
Next: Owner of the existing SMTP edit resolves its duplicate hostname; rerun the documented x64 Release build and deliver Amax.exe/PDB. No relocation work remains.
Files touched: tools/ additions relocated from code/tools; build/CMake/script/source-comment/document path references; AGENTS.md, docs/agent-reference, docs/decisions.md and phase BOARD/analysis/LEDGER. Verification logs under this phase's ignored _work/t252; consolidated inventory/backups/build/test/delivery evidence in Blur1PCDX11HDRx64/_work/t252.

## 2026-10-21 - session Codex tool relocation - T252 commit

User authorized committing T252. Commit the tracked tool relocations, reference updates and placement policy; retain the earlier verification results above. Propagate the shared change with merges through the phase branches. No push requested.

T252 propagation (2026-10-21): merged blur1pc into this branch with git merge; retained this phase's tool set and regenerated the jam-derived CMake source list. Prior T252 build/test verification is recorded above. No push.

T252 propagation (2026-10-21): merged blur1pcdx11 into this branch with git merge; retained this phase's tool set and regenerated the jam-derived CMake source list. Prior T252 build/test verification is recorded above. No push.

T252 propagation (2026-10-21): merged uKER/blur1pcdx11-hdr into this branch with git merge; retained this phase's tool set and regenerated the jam-derived CMake source list. Prior T252 build/test verification is recorded above. No push.


## 2026-10-21 - session Claude x64 - T253 internal infrastructure references

Did: surveyed the whole tree for named internal infrastructure (UNC shares, hosts, mapped tools drive, internal URLs and e-mail domains, source-control bindings, mapped-drive build scripts) with a Python scan, then applied one rule set: delete bindings and server-only CI/publish scripts; replace the Z: share with the `BIZARRE_ROOT`/`SRC_ROOT` variables the original scripts already used and `jam` from the path; blank or localise every server, mailbox and credential default in code and configs; drop wiki links and personal addresses. Engine code changed: `ToolsApplication.cpp` honours the dump path it is given (was hard-coded to `\\bizsymbol`), `EMailSubscriber` has no default sender, `SMTPClient` greets with this machine's name, and the DX11 opt-in diagnostics write under `dx11_trace\` in the working folder (`TraceDir`/`TracePath`, `FxDumpDir`) where they named one developer's `Blur1PCDX11\_work`. Full list and the items left for a decision: docs/blur1pcdx11/x64.md, "Internal infrastructure references removed (T253)". The scan and edit scripts are in this session's scratchpad only.
Verified: `cmake/targets.cmake` regenerates identically from the edited jamfiles. x64 Release errsum 0 and x64 Master errsum 0 (`_work/t253` reuses `_work/t252/build.log`; the first Release pass failed on the SMTP edit's `hostname` C2082 that the T252 session also hit, fixed by renaming the local, then rebuilt clean). Speed smoke run (`_work/t253/smoke.txt`, queued, minimised) boots to the loaded start screen and exits 0 in 17 s: `_work/t253/start.png`. Delivered: Master exe/pdb to `_work/run`, Speed to `_work/run_dev`; hashes match the build outputs. fx11 untouched (no shader change). No run of the stripped standalone tools (nothing builds them here).
Blocked: none.
Next: user decides on the infrastructure-only tool directories (xFarm, bizarresaver, BuildFarmSystem, BuildFarm2, executer, the_monkey, DataLogging, alienbrain_wrapper, bizbrain), the Xlast folder, and whether the DX11 diagnostic-path change goes to Blur1PCDX11/HDR. Nothing committed; `package.bat` at the root is the user's untracked file.
Files touched: 164 deleted (117 .vspscc/.vssscc, 23 .wsf plus their helper .js/.sln/.vcproj, 12 UpdateData.bat, publish/SVN/build batch files, aftkut/tmp.txt, xFarm www/index.htm); ~580 edited under code/ (sln/vcproj/csproj, jamfiles, .bat, tool sources and configs, xFarm www, five engine headers, ToolsApplication.cpp, E-MailSubscriber.cpp, SMTPClient.cpp, D3D11GameDeviceNative.cpp, PCD3D11GameDevice.cpp, fx System.cpp, postprocess Interface.cpp); docs/blur1pcdx11/{x64,BOARD,LEDGER}.md.

## 2026-10-22 - session Claude x64 - T253 second round (tools and literals)

Did: per user, deleted the nine infrastructure-only tool directories (xFarm with farm_library and www, bizarresaver, BuildFarmSystem, BuildFarm2, executer, the_monkey, DataLogging, alienbrain_wrapper, bizbrain; 594 files) and removed every remaining `Z:` literal: test and sample inputs keep their path without the drive, tool logs land beside the tool, the lux texture preprocessor's network fallback and the engine's Alienbrain path converters (StringUtil.cpp/BtlStringUtil.cpp, compiled) take the workspace drive from `BIZARRE_ROOT` and pass paths through when it is unset, `ShimDefinitions.h` drops the unused `ALIEN_BRAIN_DRIVE`. Details in x64.md (T253 section, second round).
Verified: no `Z:`/host/e-mail-domain hit left under code/ by the T253 scan regexes. targets.cmake regenerates identically. x64 Release errsum 0 and x64 Master errsum 0 (`_work/t253/build.log`). Speed smoke run (`_work/t253/smoke.txt`, queued, minimised) boots to the loaded start screen, exit 0 in 17 s: `_work/t253/start.png`. Delivered Master exe/pdb to `_work/run`, Speed to `_work/run_dev`; hashes match. The deleted tools and the edited standalone tools are not built by anything here.
Blocked: none.
Next: user decides whether lux_app/lux_client/vis_cmd/clusterserv_lib (whose jamfiles and clusterserv's sources still name xFarm's farm_library) follow the farm out, and the Xlast folder. Nothing committed.
Files touched: code/tools/{xFarm,bizarresaver,BuildFarmSystem,BuildFarm2,DataLogging,alienbrain_wrapper,bizbrain}, code/tools/c_sharp/applications/{executer,the_monkey} deleted; aftk/attk/aftkut/aftkrender test sources, nexus_cmd.cpp, cmd_line_tool Application.cpp, particle_converter Application.cpp, lux TexPreprocess.cpp, actor_studio editor_visualisaton.xml, system misc StringUtil.cpp/BtlStringUtil.cpp, tools_shared ShimDefinitions.h; docs/blur1pcdx11/{x64,BOARD,LEDGER}.md.

Commit (2026-10-22, user authorized): T253 committed on uKER/blur1pcdx11-x64 as 7df8a585 (1293 files: 758 deleted, the rest edited; only this task's hunk of PCD3D11GameDevice.cpp staged, the other session's uncommitted recorder change in that file left in the working tree; package.bat untracked). Top branch, no merges. No push.

## 2026-10-22 - session Claude ultrawide - T254 DX11 device aspect
Did: merged blur1pc (T254: the PC device aspect is a float that follows the back buffer, retail C_DeviceBase +0x8; see docs/analysis.md Device aspect). The native D3D11 device is this phase's own code, so C_PCD3D11GameDevice::CreateDevice and CreateDeviceVolatile now call SetAspectRatio(back buffer width / height), as C_PCD3D9Device does.
Verified: Blur1PCDX11 Release errsum 0 (_work/t254_build.txt). The behaviour was verified on Blur1PC at 2560x720 (Blur1PC _work/t254/uw/race.png); the user confirmed retail parity.
Blocked: none.
Next: none; merged into uKER/blur1pcdx11-hdr and uKER/blur1pcdx11-x64.
Files touched: code/mercury/library/graphics/display/source/device/d3d11/PCD3D11GameDevice.cpp; docs/blur1pcdx11/{BOARD,LEDGER}.md.

## 2026-10-23 - session Claude ultrawide - T255 DX11 full screen display mode
Did: full screen at 3840x1080 on a 16:9 3840x2160 output was stretched to 16:9. DXGI resolves the mode to its STRETCHED variant and keeps the desktop mode; D3D9 sets 3840x1080 with the driver's aspect-preserving scaling (probes and numbers in analysis.md T255). The D3D11 device now sets the full screen mode with ChangeDisplaySettingsEx(CDS_FULLSCREEN) and presents through a windowed swap chain covering the monitor; focus loss restores the desktop mode and minimises, reactivation re-applies.
Verified: x64 Release errsum 0 and Master (MinSizeRel) errsum 0. Queued minimised Speed run with BLUR2PC_FULLSCREEN=1 at 3840x1080 exit 0: display 3840x1080 with scaling 4 (aspect-ratio centred, same as D3D9) during the run, 3840x2160 restored after; start-screen frame undistorted (`_work/uw_probe/start_view.jpg`). Delivered Master Amax.exe/pdb to _work/run; hashes match.
Blocked: none.
Next: user checks full screen 3840x1080 on the TV, including alt-tab (not exercised by automation). Not committed.
Files touched: code/mercury/library/graphics/display/source/device/d3d11/PCD3D11GameDevice.cpp; docs/blur1pcdx11/{analysis,BOARD,LEDGER}.md.


## 2026-10-23 - session Codex AMAX continuation - T259 / base T260 blocker
Did: continued the prior session's 713-authentication failure. Compared retail authentication and native versus official sockets; implemented the user-authorized x86 companion with the official DLL unmodified and asynchronous named-pipe transport. Removed the unsuccessful native tunnel, retained retail title/STUN settings, added the x86 build dependency and package/README setup. Hardened socket replacement ordering and 32-character credential line handling. No commit or push.
Verified: official transport returns DW 700, native transport 713. Production worker reconnects twice, cancels cleanly and reports a missing DLL. Standard x64 Release builds errsum 0; EXE/PDB and companion delivered to _work/run with matching hashes (_work/amax_bridge/delivery.json). Full game reports Connected to Demonware services and 3/0/true; inspected screenshot _work/amax_bridge/connection_view.png. Corrected normal-menu automation reaches title storage, then the corrupted-profile popup; connection stays online until the test ends at 107 seconds. No profile reset accepted, no online race claimed. Helper exits with the game. Logs under _work/amax_bridge.
Blocked: inherited PC storage reader returns downloadedSize=0 on successful downloads. Owning base T260 is fixed against retail 0x00d6e470, regression-tested and built/delivered in Blur1PC. Awaiting the user's instruction to commit only T260 and merge through every higher phase, as required by AGENTS.md. T259 remains uncommitted; current x64 delivery connects but is not yet playable online.
Next: on T260 commit/propagation approval, stage only its base source hunk and task notes, merge upward while preserving all other session edits, regenerate/build/deliver each affected phase; resume normal-menu verification in BlurRebuilt, remove README's temporary blocked notice when verified. T261 tracks eventual removal of the account-file stopgap.
Files touched: Network/Router/AmaxClientBridge.*, Network/AMAX/*, NetRouter_pc.*, Network/jamfile.jam; bdPlatformStreamSocket.*; GameProfileManager.cpp; cmake/overrides.cmake; tools/amax_client_bridge/build_host.cmd; README.md, package.bat, .github/workflows/release.yml; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md. Generated cmake/targets.cmake unchanged.


## 2026-10-23 - session Codex AMAX continuation - T259 pending-transaction follow-up
Did: preserved and traced the user's BlurRebuilt assertion log. Confirmed connection succeeds; the zero-byte profile fault leads to reset/upload, service loss closes AsyncSave, and a second login overlaps the still-pending transaction. Compared retail Lua and C++ guards; opened/fixed owning base T262 rather than suppressing the assertion in x64. No additional x64 source changes, no commit or push.
Verified: base T262 bundled-handler regression changes 2 failures to 0 across five cases, standard Release errsum 0, EXE/PDB delivered; evidence under Blur1PC/_work/t262. User screenshot/log archived at _work/amax_bridge/user_pending_assert. This is not full online verification and the disconnect cause remains unknown.
Blocked: T259 now waits on both T260 and T262; user instruction is needed for base commits and upward merges under workflow.md rule 6. Current BlurRebuilt delivery still has the faults.
Next: after commit instruction, stage only T260/T262 hunks, propagate through higher phases, rebuild/deliver, then verify the normal online flow without resetting the remote profile.
Files touched: docs/blur1pcdx11/{BOARD,analysis,LEDGER}.md; base T262 files recorded in the owning phase.


## 2026-10-23 - session Codex AMAX continuation - T259 scope corrected and online menu verified
Did: honored the user's explicit BlurRebuilt-only boundary. Withdrew the mistakenly placed T260/T262 base source/task-note changes, rebuilt and restored Blur1PC's EXE/PDB, and moved their diagnostic folders into this worktree. Other sessions' pending base edits were preserved. Applied both recovered profile fixes only in BlurRebuilt under T259, removed the obsolete README profile-loading blocker, and recorded the accepted scope exception. No commit, merge or push.
Verified: base source diffs for both files empty; restored standard base Release errsum 0 and matching delivery hashes (scope_correction/base_restored_delivery.json). BlurRebuilt standard x64 Release errsum 0, final Amax link, EXE/PDB delivered with matching hashes (scope_correction/rebuilt_delivery.json). Queued/minimized normal-menu run exits 0 after 53 seconds: Connected to Demonware services, TMS Complete, Profile Complete, connection 3/0/true, online selection active and popup=false. No reset prompt accepted or upload initiated by this test. Inspected approval screenshot _work/amax_bridge/scope_correction/online_menu_verified.png, showing the account's online menu. The x64 executable's five service-loss event regression cases pass with zero failures. All evidence is under _work/amax_bridge/scope_correction. Initial harness retry corrected its screenshot/quit timestamps; that first run ended before login completed and was not a game failure.
Limits: multiplayer racing and the original upload-related disconnect cause remain unverified; connection/menu success is not a claim of an online race. This supersedes earlier entries blocking T259 on base commits.
Next: user verification from the desktop Blur Rebuilt shortcut, then exercise multiplayer lobby/racing as needed; retain all AMAX changes in BlurRebuilt. T261 remains the separate account-file replacement task.
Files touched: existing T259 files plus PerUserServerStorageReader_pc.cpp and MpGUIBank.lua in BlurRebuilt; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md and README.md. No task changes remain in Blur1PC source or task notes.


## 2026-10-23 - session Codex popup-coverage - T263 source prepared, delivery pending
Did: traced the popup filter against pristine source, recovered retail Lua and runtime geometry. Added a PC-only viewport-size assignment in BlurRebuilt TheCustomPopup.lua PopupPostInit. Honored the user's corrected BlurRebuilt-only scope; withdrew the initial base board claim and made no base source/build changes. No commit or push.
Verified: existing BlurRebuilt reproduces the 32:9 gap; diagnostic runtime resizing matches exact viewport dimensions at 3840x1080 and 1440x1080, exits 0, and covers the display. The diagnostic's delayed resize was intentional and noticed by the user; the implementation runs in PostInit before rendering. The candidate load-hook attempt did not install the source change and is not counted as verification.
Blocked: final build/delivery awaits the user's pending build-content choice because current delivery includes another session's uncommitted AMAX work while AGENTS.md says to exclude other sessions' edits.
Next: on that choice, use the documented x64 variant of tools/build.sh, verify errsum 0, deliver canonical EXE/PDB without removing authorized existing functionality, then capture the opening transition and verify exact coverage at 4:3, 16:9 and 32:9. No final approval screenshot exists yet; diagnostic evidence under _work/t263.
Files touched: code/amax/library/Ui/game/lua_scripts/popups/TheCustomPopup.lua; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md.


## 2026-10-23 - session Codex popup-coverage - T263 delivered and verified
Did: built the prepared popup initialization fix into BlurRebuilt and delivered standard Release Amax.exe/PDB to _work/run, the desktop shortcut target. Preserved the existing AMAX functionality. This supersedes the preceding pending build-content question; no lower-phase source/build changes, commit or push.
Verified: documented x64 tools/build.sh variant, regenerated Lua bundle, final Amax link, errsum 0, unchanged generated targets.cmake, matching source/delivery EXE and PDB hashes in _work/t263/delivery.json. At the user's suggestion, used real Esc input at the first title screen. Three queued/minimized delivered-executable runs exit 0 and pass exact viewport bounds at 3840x1080, 1920x1080 and 1440x1080; no runtime resize injection. Inspected all three stills and the 32:9 opening video frames: full coverage from first visible fade, no delayed expansion. Approval: _work/t263/verify32/approval.png; transition: verify32/opening-contact.png and opening.mp4; other ratios: verify16/approval.png and verify4/approval.png.
Blocked: none.
Next: user can retest the desktop BlurRebuilt icon; implementation and delivery complete, changes remain uncommitted.
Files touched: code/amax/library/Ui/game/lua_scripts/popups/TheCustomPopup.lua; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md.


## 2026-10-23 - session Codex popup-coverage - T263 approved commit
Did: user approved the delivered result and requested commit. Committed only the viewport-sized popup initialization and T263 phase documentation on BlurRebuilt. No propagation or push, per the explicit phase boundary.
Verified: source unchanged since the successful Release build/delivery and real title-screen Esc runs at 4:3, 16:9 and 32:9. Reviewed staged scope and diff whitespace; approval screenshot _work/t263/verify32/approval.png and opening-transition evidence _work/t263/verify32/opening-contact.png.
Blocked: none.
Next: none for T263; delivered fix accepted by the user.
Files touched: code/amax/library/Ui/game/lua_scripts/popups/TheCustomPopup.lua; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md.


## 2026-10-23 - session Codex menu-coverage - T264 delivered and verified
Did: traced the independent event/car vignettes against pristine source, recovered retail Lua and runtime geometry. Added PC-only exact viewport sizing in SpEventSelect.lua and Garage.lua PostInit, before first rendering. Kept all changes in BlurRebuilt. Built and delivered the standard Release EXE/PDB to the desktop shortcut's _work/run target. No commit or push.
Verified: errsum 0, regenerated Lua bundle, unchanged targets.cmake, matching Release/delivery hashes (_work/t264/delivery.json). A copied local save reproduced both 32:9 cutoffs before delivery. Three queued/minimized final runs exit 0 with six active-vignette exact-bounds passes at 4:3, 16:9 and 32:9. Inspected all six stills plus both 32:9 opening videos/contact sheets: full viewport coverage from first appearance. Verification screenshots: _work/t264/verify32/event-approval.png and garage-approval.png; other ratios under verify16 and verify4. Initial harness retries are superseded by these successful runs. No live save edits or frame-timed behavior changes.
Blocked: none.
Next: user review from the desktop BlurRebuilt shortcut; implementation and delivery complete, changes remain uncommitted.
Files touched: code/amax/library/Ui/game/lua_scripts/screens/SinglePlayer/SpEventSelect.lua; code/amax/library/Ui/game/lua_scripts/screens/Shared/Garage.lua; docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md.


## 2026-10-23 - session Codex menu-coverage - T264 approved commit and propagation audit
Did: user approved the delivered screenshots and requested commit and propagation. Audited the current history: the exact event/garage changes already reside in f1f2ba55, merged under T265 into all five active phase/feature branches. Committing only the remaining T264 board, mechanism, verification and approval notes in BlurRebuilt; no duplicate source change or merge. No push.
Verified: all five branches contain f1f2ba55 and identical event/garage viewport-sizing PostInit blocks (_work/t264/propagation-audit.json). BlurRebuilt source matches the earlier zero-error Release and six runtime bounds passes at 4:3/16:9/32:9; screenshot approval is _work/t264/verify32/event-approval.png and garage-approval.png. No source changed, so no repeat build/run is needed. Reviewed staged scope and whitespace.
Blocked: none for source commit/propagation. Separate T265 records the pre-existing BlurX KanzenTracks.cpp syntax error and pending BlurX/Dubai executable delivery; no success claimed there.
Next: none for T264; user-approved source is committed and propagated. T265 owns remaining upper-phase binary delivery.
Files touched: docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md only.


## 2026-10-23 - session Codex pause-coverage - T266 BlurRebuilt delivery
Did: user requested BlurRebuilt too. Confirmed the approved source f8fc65f1 was already merged; rebuilt with the documented x64 tools/build.sh variant and delivered Release Amax.exe/PDB to the canonical launcher target, preserving existing AMAX functionality. Committed only this phase's T266 handover; no duplicate source patch or push.
Verified: errsum 0; generated Lua bundle includes the inherited pause fix, generated targets.cmake unchanged from pre-build. Matching canonical EXE/PDB hashes in _work/t266/delivery.json. Queued/minimized actual-race debug-menu/Esc run at 3840x1080 passes exact viewport, center, scale and alpha assertions and exits 0 without timeout. Inspected pause still and compressed opening transition, both full-width. Approval screenshot _work/t266/verify32/approval.jpg; opening-contact.jpg and opening.mp4 beside it. Native effects source unchanged; no broad effect-file hash verification claimed.
Blocked: none for BlurRebuilt delivery.
Next: none for T266 here; desktop BlurRebuilt launcher now contains the fix.


## 2026-10-23 - session Codex AMAX continuation - T261 delivered and verified
Did: implemented runtime discovery of the extracted official AMAX client under amax_client_files; Online is omitted when absent. Restored the built-in account SCUI and retail UITextBox/native account bindings, fixed shared character capture across local-player keyboards, and saved entered details in the existing local profile before authentication. Removed the credential-file reader and both obsolete run/run_dev text files. Restored successful login closure and preserved the dialog on connection failure. All changes stay in BlurRebuilt per explicit user scope; no commit, merge or push.
Verified: standard x64 Release build errsum 0; regenerated source lists and Lua bundle; canonical EXE/PDB hashes match delivery.json. Missing-client run exits 0 with LAN/split-screen present and Online absent. Actual WM_CHAR input verifies username, masked password, backspace and Tab at unlocked rendering. Final canonical restart run, with credential files absent, verifies saved values, cancel/reopen, actual AMAX login, TMS/profile download and closed login context at Online; exit 0. Inspected absent-verified.png, login-entered.png and online-verified.png under _work/t261. Earlier diagnostic failures are superseded by the passing final run. No user career save changes; tests use a private copy. git diff --check passes.
Blocked: none for T261. Online racing and non-ASCII input locales remain unverified; neither is claimed here.
Next: user review from desktop Blur Rebuilt. Implementation/delivery complete; changes remain uncommitted. Verification screenshot: _work/t261/online-verified.png; account-dialog screenshot: _work/t261/login-entered.png.
Files touched: Network/Router/AmaxClientBridge.*, GameProfileManager.cpp, lua_NetServices.cpp, UI account/menu/network/save Lua and jamfile, native UITextBox/registration/jamfile, ApplicationPC.cpp, KeyboardPC.*, DeviceManagerPC.cpp, generated cmake/targets.cmake, README and phase board/analysis/decisions/ledger. T259 companion and profile/disconnect changes remain preserved.

## 2026-10-24 - session Codex race-intro coverage - T268 delivered
Did: followed user-authorized base ownership, merged c63bfbf5 via 178ae1a9, regenerated source lists, rebuilt standard x64 Release and delivered Amax.exe/PDB to _work/run. Source propagated to every active upper branch; no push.
Verified: errsum 0 and matching canonical hashes in _work/t268/delivery.json. Queued/minimized natural career run at 32:9 exits 0, passes intro coverage and all three aperture checks, then reaches HUD. Inspected _work/t268/career-verified32/approval.jpg and intro.mp4. Base independently verifies 4:3, 16:9 and 32:9. Early career harness context/loading-screen waits were corrected before the passing run. No simulation timing changes.
Blocked: none for BlurRebuilt delivery; no BlurX/Dubai binary-delivery claim (T265).
Next: user review from the normal BlurRebuilt launcher. Verification screenshot: _work/t268/career-verified32/approval.jpg.
Files touched in this phase: docs/blur1pcdx11/{BOARD,analysis,LEDGER}.md; source inherited from base.

## 2026-10-24 - session Codex race-intro coverage - T268 initial plaque delivered
Did: inherited base correction e9e556f0, rebuilt standard x64 Release, delivered canonical Amax.exe/PDB, and verified the initial loading-to-vista zoom. Source propagated through all active upper branches; no push.
Verified: errsum 0; matching canonical delivery hashes; loading-verified32 run exits 0 with both loading bounds checks and all cinematic/countdown checks passing. Inspected _work/t268/loading-verified32/approval.jpg and intro.mp4: full-width plaque, preserved preview cutout and zoom.
Blocked: none for BlurRebuilt delivery.
Next: user review from the normal launcher. Approval screenshot: _work/t268/loading-verified32/approval.jpg.

## 2026-10-24 - session Codex race-intro coverage - T268 fade and brief preview flash delivered
Did: inherited base 25893540, rebuilt standard x64 Release, delivered canonical Amax.exe/PDB. Both garage exit fade and following PrepLoading cover now span the viewport. Source propagated to every active upper branch; no push.
Verified: errsum 0; matching canonical delivery hashes; queued/minimized dimmer-verified32 natural career run exits 0 in 51 seconds. Both new bounds checks, intro and all three countdown checks pass, then HUD is reached. Inspected compressed recording and approval.jpg: no central 16:9 boundary in either consecutive transition.
Blocked: none for BlurRebuilt delivery.
Next: user review from normal launcher. Verification screenshot: _work/t268/dimmer-verified32/approval.jpg.

## 2026-10-24 - session Codex race-intro coverage - T268 Esc exit loading delivered
Did: inherited base acbbd875, rebuilt standard x64 Release and delivered canonical EXE/PDB. Corrected test ordering to wait for the actual popup context before Enter.
Verified: errsum0, matching delivery hashes; exit-verified32 exits0 in115 seconds. Automated exit confirmation and EXIT_LOADING_COVERAGE_PASS width1706.667 at3840x1080 pass; SpMain reached. Inspected approval.jpg and recorded transition. No timing or simulation changes.
Blocked: none.
Next: normal-launcher user review. Verification screenshot: _work/t268/exit-verified32/approval.jpg.

## 2026-10-24 - session Codex race-intro coverage - T268 follow-up held for review
Did: inspected user's NVIDIA exit recording and reopened T268 for the two adjacent fades, then included the requested race-finish sequence. Implementation and verification are in Blur1PC only; no current-phase source edit, rebuild, commit or propagation for this follow-up.
Verified: base exit and successful finish at32:9, failed finish at16:9; see base ledger and _work/t268 transition captures. Previous current-phase loading still did not verify the adjacent transitions and is superseded for task-completion purposes.
Blocked: explicit user direction forbids commit/propagation until they call it done.
Next: base review and further corrections if needed; only after acceptance inherit and deliver the current phase. Normal BlurRebuilt launcher still has the earlier build.


## 2026-10-25 - session Codex audio-report - T269 investigation
Did: inspected supplied M4A and settings screenshot; incorporated user confirmation that reporter uses latest-code v1.5. Claimed external investigation, analyzed ring repetition, inspected inherited T255 implementation and built scratch native DirectSound timing/virtual-loopback probes. No engine changes, game launches, build, delivery, commit or propagation.
Verified: 359/369 seconds peak at 26.667 ms, the High five-block ring period. Corrected 128-sample standalone loopback tests reproduce it with delayed 16 ms polling (correlation .780), while five/5 ms and retail32/16 ms controls are near .002. Initial 256-sample exploratory probe was corrected and is explicitly excluded from engine conclusions. Inspected _work/t269/repetition-evidence.png; inherited engine matches base SHA256. Exact commands/scripts/results and limitations recorded in analysis T269.
Blocked: no remaining blocker to investigation; reporter's actual device/timing and owning-phase executable reproduction remain unknown. No fix claimed; accepted D32 remains unchanged.
Next: controlled affected-system A/B of v1.5/current code using High/stereo with retail 32-block override; instrument poll/frame waits and timer request if needed. Any inherited-engine fix belongs to Blur1PC after reproduction. Compatibility option/underrun recovery remains proposed.
Files touched: docs/blur1pcdx11/{BOARD,analysis,decisions,LEDGER}.md and ignored _work/t269. Verification image: _work/t269/repetition-evidence.png.


## 2026-10-25 - session Codex audio-writer - T269/T270 base follow-up
Did: moved controlled writer timing investigation to Blur1PC T270; no current-phase engine edits/build/delivery.
Verified: base five-block delayed polling ~17% realtime; retail32 delayed control ~100%; standalone no-timer-request high-resolution5ms wait ~99.8% versus Sleep5 ~4.7%. Source diagnostics removed and canonical executable restored; see base ledger for full limits and runs.
Blocked: reporter natural timing trigger unknown; no fix claimed.
Next: in-game high-resolution wait prototype in base, preserving ring/default and verifying output continuity and latency.


## 2026-10-25 - session Codex audio-report - T269 base correction ready for propagation
Base T270 reproduced the shared-writer timing fault on retail PC data and implemented a high-resolution polling wait preserving accepted D32 ring sizes. Standard base build errsum0 and base canonical EXE/PDB delivered. Actual-game isolated capture shows sustained ring-period repetition strongly reduced; the reporter's exact OS/device trigger remains unconfirmed. See owning base docs/analysis.md T270 for metrics, limits and verification. No current-phase engine edits or new executable delivery: AGENTS.md requires base commit plus merges, and commit authorization has been requested. T269 waits on that propagation, then current standard build/delivery and reporter retest. Existing phase edits preserved; no commit/push.


## 2026-10-25 - session Codex audio-report - T269 propagation complete
Did: inherited base T270 source02eb10f7 through merge955b550d after user explicit commit/propagate authorization; all upper phase merges/builds/canonical deliveries completed. No current-phase audio source patch and no push.
Verified: documented standard x64 build and final localized Release rebuild errsum0. Canonical EXE/PDB hash-match standard outputs, recorded _work/t270/delivery.json. Final Observatory DebugRb race exits0 in39s, about144fps render/60Hz updates; approval still inspected _work/t270/verify/approval.jpg. Two Brighton patched failures match a privately rebuilt pre-audio baseline breakpoint in particle cache; evidence and attribution limits in phase analysis. Patched sources restored and final patched executable delivered after baseline experiment.
Blocked: no T269 implementation, commit or delivery blocker; reporter-specific retest remains. Separate Brighton particle failure is pre-existing and unresolved.
Next: reporter retest. If pursuing Brighton particle failure, identify its owning phase by standalone reproduction before editing. T269 complete; no further audio change pending.

## 2026-11-02 - session Codex release-packaging - T271 - AMAX release packaging
Did: audited v1.5 and the current remote workflow; prepared the complete already-implemented T259/T261 AMAX integration, x86 host/build dependency, generated source list and release ZIP copy for the user-authorized commit/push. Merged rebuilt/master's four README-only commits into BlurRebuilt without rewriting history. Kept all AMAX changes in this phase. No release/tag created.
Verified: documented standard x64 tools/build.sh variant regenerated source lists/headers/Lua and linked Release; errsum 0. Master MinSizeRel Amax target also passes errsum 0, including its x86 companion dependency. Executed the workflow's Package body with isolated scratch paths; required ZIP entries are present and archived companion hash matches Master. Standard EXE/PDB delivered to _work/run and hash-checked with AmaxClientHost.exe. Logs/results: _work/t271/{release-build-driver.log,standard-build.log,master-build.log,package-check.json,delivery.json}. Prior actual AMAX login/profile/menu verification screenshot _work/t261/online-verified.png inspected again; no new network/game run was needed for packaging. git diff --check and staged diff checks pass.
Blocked: none for release packaging. Online racing/non-ASCII locales remain unverified as recorded in T259/T261.
Publication: pushed 344925828d8bb6b6e214a0f9cca9aad344d0257f to rebuilt/master and confirmed the remote ref, release copy command, CMake host dependency, host sources and build script through the GitHub API. The default Git credential lacked workflow scope; the already-authenticated GitHub CLI credential had it, and the retry succeeded without changing stored credentials.
Next: the user can create v1.6 from published master. No lower-phase merge, tag or GitHub release is part of T271.

## 2026-11-07 - session Claude AMAX TMS - T272 title storage in the Master release
Did: reproduced the user's "Unable to download content" with the installed v1.6 exe (popup 187, TitleFailed). Recovered retail publisher reader Start/Continue, getPublisherFile and TitleStorageLoad; fixed PublisherServerStorageReader_pc.cpp (buffer wiring, getPublisherFile, byte count) and NetServices.cpp (no PC size swap). Temporary diagnostics added and removed. Release delivered to _work/run.
Verified: Release and MinSizeRel errsum 0; Release with title storage enabled loads BlurTU1_bin.ts/BlurTU1_loc.ts and reaches MpOnline; fixed Master reaches MpOnline with no failure popup. Window still shows only the 3D layer, so the logs are the evidence: _work/t272/{amax.log,automation.log,run_master_fix.log}.
Blocked: none. Fixed Master copied over the install's BlurRebuilt.exe (original kept at _work/t272/BlurRebuilt_v16_original.exe); user confirmed Online works; committed on request.
Next: none for T272; an online race remains unverified.

## 2026-11-19 - session Claude crash-triage - Career Brighton race-exit crash
Did: symbolized the user's WER dump of the installed BlurRebuilt.exe through the layout-identical local Master PDB. The crash is heap corruption freed in ~C_ParticleManager at race teardown, caused by the x64 trail-record stride (8 for a 16-byte C_Particle_E). The user's cherry-pick 1149a0dd fixes it. Delivered the already-built 15:15 Release (errsum 0) to _work/run.
Verified: CI RVAs map 1:1 onto the local Master PDB; the delivered exe stores trail stride 16 and its hashes match the build output. No game run.
Blocked: none.
Next: user retests the end of the Career Brighton race from the normal launcher; the CI release must be rebuilt to fix the installed BlurRebuilt.exe. Details in analysis "Career Brighton race-exit heap corruption".

## 2026-11-19 - session Claude AMD LUT - T273 AMD colour corruption
Did: traced the reported hue-banding to pitch-blind whole-mip memcpy uploads (Texture2D/3D/CubeUtils) into D3D11 staging locks whose rows the driver may pad; the 32^3 colour-grading LUT gets scrambled. LockResource now exposes packed rows for uncompressed textures and translates on unlock. Added dx11_texture_pitch_reference probe and its cmake/dx11.cmake target. Delivered Release Amax.exe/PDB to _work/run (sha256 7c7e1c0e2103...).
Verified: probe passes 8/8 on hardware and WARP; control with the fix disabled fails exactly the padded sizes. Release and MinSizeRel errsum 0. Debug race exit 0, normal grading in _work/t273/race/race_final.jpg (no padding on this GPU for 32^3, so regression check only).
Blocked: no AMD hardware; reporter retest needed.
Next: user review; reporter tests a build containing the fix. Not committed. Details in analysis "T273 AMD colour corruption with HDR off".

## 2026-11-21 — Codex LAN — T275

Merged T274 from base and integrated Scannou's x64 vehicle-key fix. Base Release LAN check changed from false to true on the same host and retail data. x64 Release and Master built with zero errors. Delivered base and x64 Release EXE/PDB with matching hashes. The x64 game completed LAN search, hosted a custom lobby and entered and exited the missing-car garage case (automation exit 0). Screenshot: _work/t275/garage/garage.png. Next: review the issue 13 PR and verify joining/racing from a second PC.

## 2026-11-21 — T277 — Monitor-aware fullscreen and companion build paths

Built and delivered x64 Release. Extracted PerMonitorV2 from the EXE. The game switched from 3840x2160 at 144 Hz to 1920x1080 at 144 Hz and restored the original desktop on exit. The companion built from a checkout path with spaces into an output path with spaces. The game reloaded the first save, returned 200 entries from 201 photo files, preserved a locked settings file and published a new graphics quality when writable. Logs and screenshot under _work/t277/. Physical monitor switching remains unverified because only one monitor was attached.

## 2026-12-12 - T278 - DX11 game shortcut and fullscreen popup

Found in BlurRebuilt / belongs to BlurRebuilt. Restored single-owner Alt+Enter and corrected same-aspect monitor coverage. Six placement checks pass, private dry2 resets both ways, x64 Release errsum zero. Standard launcher pair verified (EXE efd73217, PDB bdf73c98). Installed minimized smoke exit 0, _work/t278/launcher_check/check.jpg. Previous pair in _work/t278/launcher_before_dx11. No commit of this DX11 follow-up. Awaiting foreground permission for a physical Alt+Enter check and comparison of hdr_output.log window/display bounds on entry and exit.

## 2026-12-12 - T278 - Approved live fullscreen check

Found in / belongs to BlurRebuilt for DX11. Merged shared bc0b8408 via 3428df8e, keeping D3D9 backend deleted. Rebuilt x64 Release with DX11-specific edits, zero errors, hashes match standard launcher pair. Foreground round trip verified, menu visible, full output covered and original window size restored. _work/t278/final1/fullscreen.jpg. Window position changes on the return to 150 percent scale. Next isolate that movement from shell DPI placement if exact positioning is needed. DX11 edits are local and uncommitted.

## 2026-12-12 - T278 - Alt+Enter round trip verified

Found in / belongs to BlurRebuilt for DX11. Inherited the shared updates via acb392df and a7d47858. Local DX11 edits remain uncommitted. Installed x64 Release 7D0EEF0650 and matching PDB, errsum 0. Two Alt+Enter cycles returned exactly to (597,250,3179,1746), exit 0, player settings unchanged. Evidence in _work/t278/dpifinalcheck.log and dpifinalcheck/fullscreen.jpg. No pending runtime checks.

## 2026-12-18 - session Claude AMD black - T308 AMD black screen after the countdown
Found in user AMD iGPU run of the T273 build / Belongs to BlurRebuilt. Did: reproduced on this PC's AMD Radeon iGPU (career tier 1 event 1). Temporary readback diagnostics (patch kept in _work/t308/t308_diagnostic.patch, removed from source) showed NaN first written by veh_default/veh_matt/veh_paint MaterialAlphaLuminance draws on distant cars, then the 64x64 luminance, adapted luminance and exposure going NaN, blacking every material. Cause: CreateVehicleLightCubeMaps never clears the cubes on PC; cars refresh them only when visible within 60 m; T238 made them A16B16G16R16F, so AMD's uninitialised memory decodes as NaN/huge halves. Fix: run the source's console "Clean to black" block on PC too.
Verified: Release errsum 0, delivered Amax.exe/PDB to _work/run (sha256 05266d125d3411db..., c2667aac90c0babe...). AMD iGPU career race through the countdown and 25 s of racing, exposure finite, scene visible; NVIDIA regression run identical. Compute probe: NaN/inf arithmetic is identical on NVIDIA, AMD and WARP, so the vendor difference is the uninitialised contents. Before/after: _work/t308/approval.jpg.
Blocked: retail PC behaviour for the clear not recovered (no string/RTTI anchor for CreateVehicleLightCubeMaps in Blur.exe); irrelevant for its 8-bit cubes. Separate fault found: T309 (debug-menu race ground).
Next: committed with T273 on user instruction (2026-12-18). AMD iGPU control without T273 reproduced the GitHub #16/#5 corruption in the race video; the reporters need a release containing both.

## 2026-12-18 - session Claude AltEnter - T310/T267 inherited and delivered
Found in BlurRebuilt (T310) / Belongs to Blur1PC. Did: merged blur1pc d5d5cf8e (Enter ignored while left Alt is held) and 06d8e4cc (allocator statistics lock) via 8d5dd377; also merged through blur1multi, blurx and blurx-marina.
Verified: Release errsum 0, delivered EXE 90348aa4ecccd063 / PDB 309e5192cdd55de0. Queued start-screen run (_work/altenter): Alt+Enter leaves stage 0, Enter alone advances to stage 1. Injected keys do not exercise the full-screen toggle. The build includes the uncommitted T278 DX11 edits.
Blocked: none.
Next: user check with a real Alt+Enter in a menu; Blur1Multi, BlurX and Marina builds are not rebuilt or delivered.

## 2026-12-18 - session Claude AltEnter - T278 committed
Did: on user instruction, committed the DX11 T278 edits as 5ae88ba2 together with this phase's remaining notes. No code change since the delivered EXE 90348aa4ecccd063 was built.
Verified: code diff reviewed; runtime evidence is the earlier T278 round trip, not repeated here.
Blocked: none.
Next: user check with a real Alt+Enter; release.

## 2026-12-27 - session Claude vulkan-rt - T315 Clang/Ninja build
Did: added `CMakePresets.json` (`clang-speed`, `clang-master`) and `tools/build_clang.ps1`; fixed the source constructs clang-cl rejects (tagged `[Blur2PC][Clang]` where the reason is not obvious). Three faults appeared only at run time: `__attribute__` must stay blank for engine code (it changes structure layouts); libtomcrypt/libtommath take LP64 paths from `__x86_64__`, which clang-cl defines and MSVC does not (pak signature check failed); Clang drops stores made by destructors, which the physics pools read afterwards (`-fno-lifetime-dse`). Flags and reasons are in cmake/blur_common.cmake. Added `BLUR2PC_AUTODRIVE=1` (not in Master): the AI drives the player's car in scripted runs.
Verified: clang-speed and clang-master link with 0 errors. clang-speed, D3D11, private data/save folders: complete career race tier 1 event 1 (3 laps, results screen), exit 0, about 60 fps with vsync at 2560x1440. Stills in _work/run_dev/full/sheet_view.png.
Blocked: none. Not run: clang-master, split screen, online.
Next: confirm the MSVC build with these edits, then the Vulkan backend.

## 2026-12-27 - session Claude vulkan-rt - T315 closed, T316 shaders
Did: T315 closed (MSVC x64 Release also builds with these edits, errsum 0). T316: installed Vulkan SDK 1.4.370.0; vendored volk and VMA 3.5.0; added tools/vulkan_shadercompile (`fx_to_hlsl.py`, `compile_spirv.py`), which converts the D3D11 build's generated effect and built-in sources to HLSL for DXC and writes a deduplicated SPIR-V library with an index. Interface: set 0 vertex, set 1 pixel; binding = b, 32+t, 96+s; varying and vertex-input locations come from the HLSL semantic.
Verified: every program compiles and passes spirv-val (counts printed by the tool). Rendering equivalence with D3D11 is not verified: no Vulkan device exists yet.
Blocked: backend shape needs the user's decision (see plan discussion).
Next: Vulkan device, swapchain, memory and pipeline cache.

## 2026-12-27 - session Claude vulkan-rt - T316 Vulkan core
Did: added VulkanCore (device, graphics and async compute queues, VMA, two frames in flight, per-frame upload and descriptor memory, swapchain, GPU timestamps), cmake/vulkan.cmake and tools/vulkan_probe. compile_spirv.py now strips the GOOGLE reflection extensions after assigning locations.
Verified: vulkan_probe with the validation layer (synchronization checks on), RX 7700 XT; result in this session's report.
Blocked: none. The game does not link the layer yet.
Next: the D3D11-interface layer (resources and views, state objects, pipeline cache keyed on state, draw submission), then the effect runtime replacing FX11.

## 2026-12-27 - session Claude vulkan-rt - T316 resource half of the layer
Did: VulkanCore accepts uploads and releases from any thread; added VulkanFormats and VulkanLayer/VulkanResources: ID3D11Device and ID3D11DeviceContext on Vulkan for buffers, 2D/cube/3D and staging textures, views, map, update, copy, resolve, clear, flush and private data. tools/vulkan_layer/gen_stubs.py generates base classes that report any D3D11 call the layer does not provide. D24S8 is stored as D32_SFLOAT_S8 (AMD has no D24S8).
Verified: vulkan_resource_reference runs the same calls on Microsoft's D3D11 and on the layer: 162 comparisons equal, no validation errors, no leaked references. It fails when discard renaming or the sRGB clear is broken on purpose.
Blocked: none. Not covered: depth readback (staging depth copies), multisample resolve, depth clears.
Next: state objects, shaders, input layouts, pipeline cache and draws; then the effect runtime.

## 2026-12-27 - session Claude vulkan-rt - T316 drawing half of the layer
Did: added VulkanDraw (shaders, input layouts, state objects, pipeline cache, descriptor sets, draws, queries), vulkan_dump_dxbc (interfaces of all D3D11 shaders) and interface matching in compile_spirv.py. Vertex and pixel stages, up to 8 targets, one viewport.
Verified: 3719 of 3719 D3D11 shaders have a validated SPIR-V twin. vulkan_draw_reference: 30 scenes within 1/255 of Microsoft's D3D11 and 2 occlusion counts equal on an RX 7700 XT; all 4985 effects load through FX11; no validation errors or leaked references. vulkan_resource_reference still 162 of 162.
Not verified: depth bias (D32_SFLOAT scales it by the depth's exponent, D24 does not, and the driver lacks VK_EXT_depth_bias_control); sampler border colours other than black and white; swap chain, HDR and the game itself.
Next: DXGI swap chain and device creation on the layer, a build option, then the start screen. Pipelines are still created on the render thread and not saved to disk.

## 2026-12-27 - session Claude vulkan-rt - T316 the game runs on Vulkan
Did: added VulkanSwapChain (IDXGISwapChain3 on the layer), hooked it into PCD3D11GameDevice::CreateD3D11 behind BLUR_RENDERER=vulkan (D3D11 is the default and the fallback; CMake option BLUR_VULKAN), gave the HDR presenter's run-time shaders SPIR-V twins, and allowed 32 vertex slots. BLUR_VULKAN_DEBUG=1 turns on the validation layer. The exe needs the compile_spirv.py output beside it as `vulkan/`.
Verified (clang-speed, RX 7700 XT, 2560x1440, SDR): start screen, career race tier 1 event 1 for 20 s, exit 0, no call the layer does not provide. Recorded the same stretch on both renderers: _work/run_dev/t316_d3d11_vs_vulkan.png (D3D11 above the bar).
Open: one validation error, a pipeline that feeds R16G16_SINT (D3DDECLTYPE_SHORT2) to a float input at TEXCOORD1; its effect is not identified. The driver offers no scRGB surface while the display is in SDR, so the HDR path falls back to SDR and is not tested. D3D11 stayed at 60 fps with vsync="0" in the scripted run, so the renderers' speed is not compared yet.
Not run on Vulkan: full race, split screen, resolution/MSAA changes, full screen, HDR display, online, Master build.
Next: resolve the vertex format error, a fair timing run, then the cases above.

## 2026-12-27 - session Claude vulkan-rt - T316 stored pipelines, cheaper passes, timing tools, SHORT2 texture coordinates
Did (uncommitted): VulkanPipelines.cpp keeps every pipeline drawn in pipelines.bin plus the driver's cache in driver.bin (%LOCALAPPDATA%\Bizarre Creations\Blur\vulkan, or BLUR_VULKAN_CACHE) and rebuilds them on worker threads at start; keys come from shader and layout contents. Clears wait for the next use and become load operations; image barriers name their stages; timestamps no longer end a pass; typeless images list their view formats; state already recorded is not recorded again.
Timing tools: BLUR2PC_PASSTIMES=1 logs frame rate, render thread cycles and every GPU pass each 5 s; BLUR2PC_NOPRESENT=1 renders without showing frames, because Windows held windowed presents of both renderers to the 60 Hz display whatever vsync said.
Found (also in the D3D11 renderer, Belongs to Blur1PCDX11): Vertex_XYZ_SUV and Vertex_XYZ_HDR_SUV declared SHORT2 for float inputs. D3D9 converts, D3D11 reinterprets, so 0/1 coordinates read as about 0 for capped beam tracers/particles and simple rain drops. This was the open validation error. The two structs now store floats, D3D9's numeric result. The effects have not been looked at on screen. Capped beam particles copy u and the short after it, not v, as the source always has; not compared with the retail binary.
Verified: draw reference 35 scenes (5 new, for clears), resource reference 162, probe 8, all with 0 validation errors, synchronisation validation on for the first two; damaged pipeline files are survived; career race on Vulkan with validation: no messages, exit 0. Cold run built 363 pipelines while drawing (39 ms the longest); the warm run had them ready after 88 ms.
Speed gate still open: another program was using about 54% of the GPU, so the comparisons are not reliable. Undisturbed Vulkan frames hold about 1.4 ms of GPU work. Last back-to-back pair, parked at the start line: Vulkan 261-300 fps, 14.8-17.3 M cycles a frame; D3D11 268-302 fps, 13.7-14.4 M.
Next: repeat the comparison on an idle GPU, then full race, split screen, resolution/MSAA changes, full screen, HDR display, Master build.

## 2026-12-28 - session Claude vulkan-rt - T316 recording thread, speed gate
Did (uncommitted): VulkanRecorder hands every Vulkan call of a frame, with submit and present, to one thread through a ring of small callables; swap chains are still created on the window's thread with the recorder idle. BLUR_VULKAN_THREAD=0 turns it off. The per-draw path uses a 56-byte key, descriptor update templates, an inline context lock and per-texture/per-pipeline facts instead of recomputing them.
Speed (idle GPU, RX 7700 XT, Ryzen 5 7600X, 2560x1421 window, parked race, BLUR2PC_NOPRESENT=1, mean of three 5 s reports, two alternated runs each): Vulkan 458 and 473 fps, D3D11 398 and 399, Vulkan without the thread 365. Before this work, same conditions: Vulkan about 302, D3D11 about 370. The CPU is the limit for both. Measured in this one scene only.
Tried without effect: baked instead of dynamic raster/topology/stride state, depth clamp, constants in system instead of video memory.
Verified: draw reference 35 scenes and resource reference 162, three times with the thread, draw reference also without; probe 8; 0 validation errors with synchronisation validation. Career race tier 1 event 1: 20 s driven with validation, no messages; all 3 laps with BLUR2PC_AUTODRIVE=1, finished 1st, results screen, exit 0. Stills: _work/run_dev/t316_vulkan_race.jpg.
Open: a pipeline met for the first time still builds during the draw (53 ms the longest in the full race); stored ones do not. Not run on Vulkan: split screen, resolution/MSAA changes, full screen, HDR display, online, Master build.

## 2026-12-28 - session Claude vulkan-rt - T316 pickups missing for a whole race
Reported by the user on Amboy: pickup and projectile models missing, only their glow and reflections drawn.
Cause: C_AnimatedModelInstance never initialised m_InSceneGraph. Clang compiles the reset in Destroy()/RemoveFromSceneGraph() as "== 1" and the test in InsertIntoSceneGraph() as "== 0", so any other leftover byte skips both: the model gets no cull node, every position update is rejected and it is never drawn. Not a Vulkan fault. The missing initialiser is in the base source; the failure was only seen in the Clang build. Found in branch vulkan-rt / Belongs to Blur1PC (not reproduced on that phase's own executable, and not yet fixed there).
Did: both constructors set it to false. StickerManager::CheckHighSpeed returns when no car is under the player's control (index 255, met with BLUR2PC_AUTODRIVE).
Verified: Amboy, tier 1 event 2. Before: 22 of 53 pickups missing in a recorded race. Byte forced to 254: 53 of 53. Initialised: 0 of 53 in three races. After removing the logging: one more race, exit 0. Picture (forced byte left, fix right): _work/run_dev/pickups_fix.jpg. clang-speed, clang-master and MSVC Release build; draw reference 35 scenes, resource reference 162, 0 validation errors.
Not verified: a missile or mine on screen; they use the same effect class (C_AnimatedMeshSpecialFX).
Open: clang-tidy lists about 2780 constructors that leave some field unset. Most may be filled in later by loaders; not reviewed.
Next: split screen, full screen, HDR display, online and the player build on Vulkan.

## 2026-12-28 - session Claude vulkan-rt - T316 freeze while loading a race, split screen, full screen, player build
Found: one run stopped for good as the race began to load. A Flush inside an occlusion query left the query open in the submitted command buffer, so GetData returned S_FALSE for ever and C_OcclusionQuery::Visible() waited on it. Belongs to vulkan-rt.
Did: the context closes active occlusion queries before every submit and reopens them in the next frame; GetData adds the parts. -fno-strict-bool=nonzero for Clang, so any non-zero flag byte is true everywhere (see the previous entry).
Verified: new draw reference case (samples across a flush, a query released while open) failed before and equals D3D11 now; 35 scenes and 3 counters with and without the recording thread, resource reference 162, 0 validation errors. clang-speed, clang-master and MSVC build. On Vulkan with validation, no messages: split screen race (before the query fix), full screen/window/1600x900/2560x1440 switches in a race, player build race.
Timing (another program was using 66-97% of the GPU before and after, so only a rough guide): split screen race Vulkan 219-231 fps, D3D11 173-196. Parked race with the new option 12.5-13.2 M render thread cycles a frame, without it 15.2-17.1.
Pictures: _work/run_dev/split.jpg, full_screen.jpg, master_race2.jpg.
Not run on Vulkan: HDR display, online. Beam, tracer and rain effects not looked at on screen.
Next: T317, the ray tracing scene.

## 2026-12-28 - session Claude vulkan-rt - T317 acceleration structures
Survey (temporary logging, removed; Amboy tier 1 event 2 and tier 1 event 1): the world is 56-60 render list nodes with 3854-4635 primitives plus 4514-11082 instances of shared base primitives, one LOD each. 1.7-2.5 M indices, 3.2-6.3 M more through instances. Drawn positions are R32G32B32_SFLOAT, R16G16B16A16_SFLOAT and R32G32B32A32_SFLOAT; about 50 pieces use R16G16_SINT and need their own handling. Indices are 16-bit and mostly strips; all buffers are static. RenderListNode::Instance::primitiveIndex refers to the base primitives, hence GetBasePrimitive.
Did: C_RayScene (VulkanRayScene): meshes from the game's own buffers, strips and lists turned into 32-bit lists by a compute shader, builds within a per-frame triangle budget, compaction, and a top structure per frame.
Verified: vulkan_ray_reference traces 20000 rays through 24 instances of 4 meshes (all three float formats, 16/32-bit, strip/list, strip cuts, offsets into shared buffers) and tests each against every triangle on the CPU: 0 wrong after building, after compaction (217 to 67 KB) and after removing a mesh; 25-32 rays on edges not judged; 0 validation errors. Draw reference 35 scenes, resource reference 162.
Not done: nothing in the game uses it yet; builds run on the graphics queue, not async compute; no build times measured on a level.
Next: feed the level and car render lists and their transforms to C_RayScene, then the debug view against the raster image.

## 2026-12-29 - session Claude vulkan-rt - T317 level and cars in the ray tracing scene, checked against the picture
Did: SceneGraph::UpdateRayScene (RayGather) walks the scene graph once a frame, in view or not, and hands shapes and placements to Display::I_RayScene (display/device/RayScene.h, no Vulkan headers); C_RayWorld (VulkanRayWorld.cpp) turns them into C_RayScene meshes and instances. BLUR_RAY_VIEW=1 draws the scene with rays only, 2 colours where rays and the drawn depth differ (green same, cyan ray nearer, yellow ray farther, red ray misses, blue ray hits over sky); both log placements, memory and GPU times every 5 s. Without BLUR_RAY_VIEW the gatherer does nothing. Depth images can now be sampled when ray tracing is available: unsampled they read as empty.
Mechanisms found: a piece's g_mWorld comes from its own materials (F32 or DATA_INDEX), else from the model instance's element material (list 1) or its whole-model material. RenderListNode primitiveType holds D3D values (4 list, 5 strip), not RenderingData::PrimitiveType. Bounds.distanceMin/Max pick between near and far versions; "unlimited" is a quarter of FLT_MAX. Four-float positions are sprites turned to the camera (Billboard, FoliageBillboard, SyntheticBillboard, SpeedTreeLeaf); effects named *_skin are skinned (drivers, crowd). Render::GetGlobalDepthStencilBuffer is the prepass depth (no cars, 250 m); the full depth is the window's DepthStencilSurface.
Verified: Amboy tier 1 event 2 at 2560x1440 without anti-aliasing: road, buildings and cars match the drawn depth to the pixel edge; 91-99% of drawn pixels the same, the rest being the pieces listed below. Tier 1 event 1 is full of vegetation: 69-82%, solid pieces again match. About 1100-1450 placements of 1250-1450 shapes, 62-75 MB; GPU 0.7-1.2 ms a frame to build the top structure, 4-6 ms for one ray per pixel (frame limit 60, GPU shared; rough). A validated race logs no message; ray reference 0 wrong, resource reference 0 of 162 differ, draw reference 35 scenes, 0 failures. Clang, player (clang-master) and MSVC builds compile. With the view off a Vulkan and a D3D11 race run as before. Pictures: _work/run_dev/ray_view.jpg, ray_diff.jpg.
Not measured: CPU time of the gatherer; not tested: split screen with the view, leaving a race and loading another level, the view with anti-aliasing (it needs a single-sampled depth).
Not in the scene yet: skinned pieces, camera-facing sprites, glass and other blended pieces, crowd flags; dented cars use the undamaged shape (veh_* vertex shaders move vertices by g_vControlPoints and the damage volume texture); see-through textures count as solid.
Next: material table (see-through textures first, then colours), then camera-facing sprites and skinned pieces, which on green levels are a large share of the picture.

## 2026-12-29 - session Claude vulkan-rt - T317 materials and a first version of ray traced reflections
Did: rays now know what they hit. RayGather collects each piece's textures, baked light (lightmap or ambient node, vertex colours) and car paint; C_RayWorld keeps the textures in one descriptor array and a 128-byte record per placed piece. BLUR_RAY_REFLECTIONS=1 traces reflections of cars, car glass and roads (ray_reflect.glsl); 2 shows only what they add. The surface under a pixel is found with a short ray around the drawn depth, so no G-buffer is needed. Strength follows the game's shaders (veh_Paint, veh_Default, veh_Glass, RoadSurface.h); hits are lit as NightLighting.h does, which every PC effect uses; rays that miss read the cube map the cars had. While it is on, cars get no cube map and roads a black planar texture, so nothing is counted twice. The result is added to the window before the alpha passes, as the difference it makes in the stored square root of light, which works with multisampling.
Mechanisms found: Amax.Views.CubeMapEnable is off on PC, so cars reflect a fixed cube map per level. Colour and specular maps are sRGB, lightmaps and normal maps are not. A mesh's triangle list exists only after its first build, so records are filled in after it (before that, a device loss).
Not done: other shiny surfaces keep their baked cube maps; no roughness beyond texture blur by curvature; the dynamic light buffer (headlights, power-ups) does not light reflected surfaces; bump maps and dents of cars are ignored; road detail layers are ignored in reflections; sprites, drivers and crowd are missing; one view only (split screen keeps the original); switched on by environment variable only. The planar road reflection is still drawn although unused.
Verified: Amboy and tier 1 event 1 with reflections; a validated Amboy race with 8x anti-aliasing logs no message; ray, resource and draw references 0 failures; Clang, player and MSVC builds compile. 2560x1440, 8x, unpresented, one run each: 329 fps without and 192 with in the same part of the race (the clip recording makes an earlier part 191 and 146); the pass takes 2.3 ms at full clocks, the top structure 0.4 ms. Picture: _work/run_dev/reflections.jpg.
Next: skip the unused planar pass, sprites and skinned pieces, then a settings entry and roughness with a denoiser.

## 2026-12-31 T318 weapons mod (session Claude, branch freedom-mod)
A deliberate change of behaviour asked for by the user, not a port of retail. Off in network races; debug variable Perks.FreedomMod.Enable.
Did: GameLogic/FreedomMod. The power-ups keep their types, so collecting, targeting, scoring, shielding and the AI are the original ones. Railgun (shock) and minigun (bolt) are fired by the module; missile (shunt) and bomb (mine) are the original pickups, followed and given a blast where they end; barge disables cars for 3.5 s instead of shoving them; the shield also jams cars within 6.5 m; the bomb goes off after 5 s or on contact. Damage in health points, original in brackets: railgun 300 and 50 within 6 m of the beam (100), missile 150 and 50 splash (100), bomb 200 near and 100 far (100), EMP 50 (100), minigun 50 for every 13 rounds that land, at most 4 times (3 bolts of 50). Every car has one more health bar (100), counted like an upgrade slot so zones and display follow. Destruction events keep their health and bolt damage. Models are built in code because the data has none; effects of the original power-ups are not created.
Mechanisms found: the alpha pass often goes into a reduced target laid over the picture as colour + picture * alpha; motion blur leaves out what cars mark in the stencil (0xFF); GetExtents are half sizes around the model input's centre.
Fixed: vsBasicRenderTextured3D gave its outputs other semantics than its pixel shader reads. D3D11 links by register and drew it, the Vulkan renderer links by name and did not. Nothing had used it. After a built-in shader edit the SPIR-V library must be remade (vulkan_dump_dxbc, compile_spirv.py --dxbc); the build does not do it, and one missing shader stops all of C_BasicRender on Vulkan.
Verified: every weapon in scripted races (BLUR_FREEDOM_TEST) on Vulkan and D3D11, at 60 and about 250 fps; a validated race with a fresh pipeline cache logs no message; draw reference 0 failures; Clang, player and MSVC builds compile. A 91 s race of 20 cars had 4 wrecks. Picture: _work/run_dev/weapons.jpg.
Not done: sounds, names and icons are the original ones; the weapon models are not in the depth prepass, so they are blurred outside a car's outline, and not in the ray scene; split screen, a race in the Destruction mode and anti-aliasing with the mod not run. Seen once in the automation, cause unknown: the event menu took over from the quick race and the race did not load.
Next: the user plays it; then sounds and icons.

## 2026-12-31 T318 missile sounds (session Claude, branch freedom-mod)
Asked for by the user. Did: GameLogic/FreedomMod/FreedomModSound generates them while they play and adds them to the speaker mix (Audio::SetExtraMix in engine_pc.cpp, called with each frame before the clamp). Seeker: beeps that close up over 1.3 s into a steady tone while the selected missile has a target within 180 m; after launch the same tone follows the distance to the target, steady inside 20 m. Incoming: two alternating pitches, faster from 140 m in. Motor: ignition, roar, crackle and whine per missile, with distance, side and doppler. Explosion of missiles. The original shunt launch and flight sounds are not started. The tone is only a sound: missiles can be fired and home as before without waiting for it. Volume follows the effects slider; everything fades out 0.25 s after the race stops updating (pause).
Verified: spectra of a recording (BLUR_FREEDOM_WAV writes the mix as raw floats; the output rate is the audio quality option, 24 kHz here) show the beeps, the steady 1320 Hz, the alarm and the doppler; pausing silences it; no NaN. Not listened to by Claude. Not run: split screen (the first player's car is heard), surround output (front pair only).

## 2026-12-31 T318 missile lock box (session Claude, branch freedom-mod)
Asked for by the user. Did: C_FreedomMod::RenderLock draws a box around the target of the player's missile after post-processing: wide green corners that contract through amber with the seeker's beeps, a red square with a diamond on lock, kept on the target until the missile lands. It replaces the original round marker while it shows. Projected on the CPU with the view the scene was drawn with; the growth of the lock is interpolated between ticks.
Verified: pictures of the sequence on Vulkan and D3D11, a validated Vulkan run without messages, Clang, player and MSVC builds. Not run: split screen, HDR display. Picture: _work/run_dev/lock.jpg.

## 2027-01-01 T318 missile launch, lock and flight; Vulkan by default (session Claude, branch freedom-mod)
Asked for by the user. Did: GameLogic/FreedomMod/FreedomModMissile. Seeker: only with a missile selected and in the store, one car at a time, kept until it leaves the view by more than 60 degrees, is over 210 m away or out of sight for 0.6 s; acquires within 40 degrees of the player's view (so also when looking back) and 180 m. A missile without a full lock is refused with a buzz and kept (C_FreedomMod::CanFire in StartPerk), as is a second one while the first is on its way out. Launch: the boot lid opens (e_boot, turned about its front edge after C_PartList::UpdateMatrices), the launcher rises and stands up; cars without that part, the trucks, carry it on the bed. The missile is thrown up at 13 m/s with the car's speed, lights after 0.75 s and steers itself (C_FreedomMod::Fly from C_PickupShuntProjectile::Update; the original ground following is skipped): cruises over the traffic, takes the first of three ways nothing stands in, dives. Computer cars need a target in sight ahead. Reticle and tones are redone after the user's reference, Battlefield 3, from general knowledge: no source describing them could be read. The tone and box end with the launch.
Vulkan is the default renderer (user, 2027-01-01: D3D11 is not wanted); BLUR_RENDERER=d3d11 still selects D3D11, which also remains the fallback. New work is not tested on it.
Verified: 28 of 31 missiles hit on two tracks, the others met scenery; launches forced at cars up to 60 degrees aside: 29 of 31; looking back; refusal; a validated Vulkan race without messages; Clang, player and MSVC builds. One launch in a scripted run came before the script's; two repeats did not show it, and the game was reading the keyboard in the background, so a key press is likely but not proven. Not run: split screen (only the first player gets a seeker; the others fire at what is ahead). Pictures: _work/run_dev/launch.jpg.

## 2027-01-01 T318 missile after the Javelin (session Claude, branch freedom-mod)
Changed at the user's request, instead of the upright throw of the entry above: a launch tube comes out on the side the target is on, clear of the lid, turns forwards and 45 degrees up, and pushes the missile out at 6.9 m/s and a little aside. It falls free for a second, then the motor lights with a flash (earlier if the ground comes within 0.8 m), it climbs up to 26 m over the target and dives. The missile is 1.1 m by 12.7 cm with fins that fold out, dark green, instead of 1.7 m by 23 cm.

## 2027-01-01 T318 railgun in the mine's place (session Claude, branch freedom-mod)
Asked for by the user. The railgun is now the mine pickup; the shock pickup is the original again (damage, domes and all) until an airstrike takes it. The timed bomb is gone (copy of the code in _work/run_dev/backup_arsenal). Looks after the user's reference, Project Wingman: a straight white and golden beam, electricity along it, blue rings; it stays in the air where it was shot. The gun is on the car's right side, since a beam from the roof is seen end on. It charges for 1 s instead of 0.55 s. Damage as before: 300 through, 50 within 6 m.
Sound: sounds\railgun.wav beside the exe if there is one (16 bit PCM; the loudest onset is taken as the shot), else a generated one. The user's own file is only in the ignored _work/run_dev/sounds and must not be committed.
Computer drivers: in this event their skill keeps the original AI from ever aiming a mine; it only dropped them, so five cars held railguns through a whole race. CPerkSkillUsage::EvaluateMine and FireMine now ask C_FreedomMod::RailLine (a car within 3.6 degrees and in sight, 154 m ahead or 77 m behind) and wait 1 to 7 s after the pickup by skill.
Verified: a race of about a minute with 6 shots of 6 different computer drivers, 4 of them through a car (before: 2 shots in 91 s); pictures; the user's sound found in the recorded mix; a validated Vulkan race; Clang, player and MSVC builds.
Next: the airstrike on the shock pickup.

## 2027-01-01 T318 railgun aimed by hand, knocks, ranges; missile backwards (session Claude, branch freedom-mod)
Asked for by the user. Railgun: no auto aim, also for computer drivers; the beam goes where the car points. Only its height is chosen (C_FreedomMod::RailWay): within 7 degrees the one through the most cars, and raised off the road. No range limit: through every car until scenery. Distances are from the beam to a car's bodywork, not its centre: 0.5 m is a direct hit (300), 1.5 m the field (50; 6 m at first, reduced at the user's request), also beside the gun. Instead of the fixed spin C_FreedomMod::Knock applies impulses: a direct hit halves the speed and adds 15 m/s along the beam at the point where it goes in, which turns the car by the angle; the field pushes cars off the beam, 9 m/s falling to half. The shooter is kicked 9 m/s backwards by a shot ahead and 13 m/s forwards by one behind.
Missile: the tube and the missile point to the target's side, so also backwards. It no longer blows up on the road or on what it drifts into with the car's speed before it has turned round. Found: a second press while the boot opened took the target of the missile on its way out; fixed. The player's seeker has no range limit and takes a car of which any of seven points is on the screen and not hidden by scenery, and keeps it until none was for 1 s; computer drivers keep 180 m and 40 degrees. It flies up to 30 s, faster the further it has to go.
Verified on Vulkan in scripted races: 31 of 32 missiles fired backwards at cars in sight hit; 25 of 27 mixed ones, the player's from up to 113 m (one at 156 m lost its target, wrecked by others); knocks logged in both directions by side; a validated race with a fresh cache without messages; Clang, player and MSVC builds. Pictures: _work/run_dev/railgun2.jpg, missile_back.jpg.
Next: the airstrike on the shock pickup.

## 2027-01-01 T318 airstrike on the shock pickup (session Claude, branch freedom-mod)
Asked for by the user, with an A-10 of theirs. GameLogic/FreedomMod/FreedomModStrike: the shock calls an A-10 on the race leader (on the next car if that one leads itself or is being struck). 1.8 s after the call a strip 84 by 10 m is marked with red arrow heads over the road where the target will be, 32 degrees across it. They stand upright, face who comes along the road and point across it to the side the strip runs to; a wave as in a stadium runs through them from the start to the end; from 4.05 s the rounds walk along it towards the target for 0.7 s, then the aeroplane passes over, 16 m up. The rounds burst, every seventh in a fireball, as does every car that is hit. Every car whose bodywork is within 3.8 m of the strip's middle loses 1.5 bars and more than half its speed, except the one that called. Under a roof nothing lands. Computer drivers keep theirs while one is under way.
Found: the heights of the AI track data are not the road's (360 m off on this track), so the road is followed with rays from the car on; the place ahead comes from the route the car is on (GetCurrentRoute), for computer drivers on the racing line. The heavy impact screen effect hid the strike, so this pickup uses the medium one.
The player's own call is answered by sounds\strike_inbound.wav, if it is there.
Files beside the game, optional: models\a10.bin (made from the user's model by _work/run_dev/a10_convert.py), sounds\a10.wav (the user's recording, 8.36 s). Both are the user's, only in the ignored _work/run_dev, and must not be committed. Without them a plain aeroplane and a generated sound take their place.
Can be avoided: with a braking (11 m/s2 for 1.5 s, against the autopilot's throttle) or a push aside half a second after the arrows, 6 of 9 missed; with the first values, 2.3 s and 26 degrees, 3 of 9. Of 4 strikes at leading computer drivers 3 hit. No missile alarm for it.
Verified: two races with the same script, leader ahead of the fifth car at 50 s: 25 m with strikes, 174 m without (one race each); a validated race without messages before the last change, which only lets computer drivers take turns; Clang, player and MSVC builds. The game allowed 2 MB of BeginVertices data a frame, less than the aeroplane needs (2.3 MB), which dropped every effect after it; now 8 MB (D3D11GameDevice.cpp). Picture: _work/run_dev/airstrike.jpg. Not run: tracks with tall buildings beside the road, where the aeroplane is raised over them; split screen.
Next: the user plays it; names and icons are still the original ones.

## 2027-01-01 T318 minigun without aim (session Claude, branch freedom-mod)
Asked for by the user. The minigun no longer turns to a car: it shoots where the car points, and only its height follows a car in front, as with the railgun. Computer drivers use it when a car is within 3.5 degrees and 90 m. Range 200 m instead of 110. It hangs on the car's left side instead of the roof, where its own tracers were hidden behind it; tracers are thin sparks of 4.5 m, move at 240 m/s and every round has one. It spins up for 0.48 s first. Sound: sounds\minigun.wav (the user's, ignored like the others), for as long as it fires, then its run-down; without it the original bolt sound as before.
A missile's hit now has the airstrike's sound: the rounds landing in sounds\a10.wav over the generated boom.
The aeroplane is cut down to a silhouette of 2094 triangles in 32 colours (_work/run_dev/a10_simplify.py; the full one had 21000 and a 2048 x 1024 picture): 221 KB of vertices a frame instead of 2215, and the pass that draws the weapons and it takes 0.33 ms of the processor instead of 1.45 while it is in the air.

## 2027-01-01 T318 EMP as lightning, chevrons, minigun on the door (session Claude, branch freedom-mod)
After pictures from the user. The EMP blast (barge) is no longer a ring and a dome: for 1.1 s a small cloud of light stands over the car and forked bolts leave it, to the cars within its radius, the road and the sky (C_FreedomMod::UpdateEmps, Painter::Lightning: midpoint displacement with branches); close by, the whole picture turns blue for a moment (RenderFlash). Disabled cars have arcs crawling over them. What it does is unchanged. The airstrike's arrow heads are broad chevrons of two bands. The minigun hangs on the left door by arms that go into it. Pictures: _work/run_dev/emp.jpg.
Later the same day, at the user's request: both guns stand on the middle of the roof again (GunMount, C_FreedomMod::Roof: a ray on the car's collision shape, at most the height of its box), lower and slimmer than at first so that they do not cover what is aimed at. The railgun's beam is faint near the eye, since the car that shot drives along it. The EMP's cloud and bolts leave from the middle of the car; the cloud is drawn in front of the body, which would hide it.

## 2027-01-01 T318 models for the minigun and the railgun (session Claude, branch freedom-mod)
The user's models, free to use as they say; the archives hold no licence, so neither they nor what is made from them is committed. _work/run_dev/guns_convert2.py leaves out the gatling's grips and swings its drum beside it, flattens the railgun's turret base to a roof, and reduces them by edge collapse with quadrics that keeps the seams of the pictures: minigun 1698 triangles and 370 from 16 m on (8068 distinct ones in the original), railgun 2200 and 560 (6812). One picture each, 512 and 1024 wide, with the bumps of the normal maps in the colours. models\minigun.bin and models\railgun.bin beside the game: four meshes, so that the minigun's barrels turn by themselves; the parts of the railgun that glow in the original grow brighter as it charges. Without the files the simple shapes as before. Picture: _work/run_dev/guns.jpg.

## 2027-01-01 T318 airstrike holds the leading group back (session Claude, branch freedom-mod)
The user found that computer drivers got past the airstrike unharmed: they did not see it and only happened to be elsewhere. Now every one of them in front of the caller that comes to the strip (190 m before it) brakes at 17 m/s2 down to 42 percent of its speed and swerves (C_FreedomMod::FleeStrike); four in ten do so too late, when the rounds have landed and missed them. A hit takes 2.5 bars and leaves 22 percent of the speed, for the player too. Computer drivers are hit in the whole width of the strip, the player within 3.8 m of its middle as before.
Nitro: no bottles any more, and no white smoke; blue flames come out of the car's own exhausts, where its data has them (C_VehicleActor::Blur2PCExhausts, the positions of the game's own exhaust smoke), two low ones for cars without.
The nitro's original effect on the picture and the camera is back (the user missed it): hiding its effects had taken that too. A special effect is made of components, and those that stand in the world say so now (C_BaseSpecialFXComponent::Blur2PCInWorld: particles, meshes, lights, flares); C_SpecialFXManager::ms_Blur2PCScreenOnly leaves them out while the nitro's are made. Picture: _work/run_dev/nitro.jpg.
The missile plays two more recordings of the user's (ignored like the others): sounds\missile.wav from the ignition on, its steady part repeated for as long as it flies and bent by the doppler, and sounds\explosion.wav where it hits, instead of the airstrike's rounds. Without them the sounds as before.

## 2027-01-01 T318 our names and icons (session Claude, branch freedom-mod)
Asked for by the user. Names: shunt Missile, mine Railgun, shock Airstrike, barge EMP, bolt Minigun, shield EMP Shield; Nitro stays. Every text of the user interface comes through C_TextStringID::C_Loc::FindText, which asks GameLogic/FreedomMod/FreedomModNames.cpp: whole words are replaced, and about 35 help texts that described the old weapons are written anew, chosen by key and only where the text is English. All 5094 texts of the game were put through it offline (_work/run_dev/names) and the 275 changed ones read.
Icons: GameLogic/FreedomMod/FreedomModIcons.cpp draws seven signs from simple shapes. C_ResourceBundleSingle::OnCreateTexture2D offers it the DXT pictures; in perk_sheet, perk_sheet_support, their inverted versions and friend_demand_icons it finds the empty tile by comparing the tiles and puts our signs on it. No picture of the game is changed on disk or in the repository.
Pickups on the track, also dropped ones and decoys: their models have the old sign in them, so their effect is made without what stands in the world and C_FreedomMod draws a tile of the same strip there (UpdatePickups asks the race logic every tick).
In network races, where the mod is off, the names and the slots' icons are still ours although the weapons are the original ones; the pickups on the track are the original models there. Mod and challenge names that do not fit the new weapons (Mastermine, Shock Therapy) only had their words replaced.

Checked: slots, track pickups and hit messages in a scripted race; validated race, player and MSVC builds without errors. One crash in C_EventInstance::SetActive under C_VehicleParticleEmitter::Update (damage smoke, many cars wrecked) was seen once in a diagnostic build and not in three repeats of the same script; cause unknown.

## 2027-01-01 T318 weapons in split screen (session Claude, branch freedom-mod)
Asked for by the user. C_FreedomMod had one camera, one lock and one listener. Now C_FreedomMod::View holds them for each part of the screen, with the car from GetViewportFocusVehicleIndex, and RenderSolid, RenderLock and RenderFlash use the view being drawn. A sound is as loud as for the player who hears it best, and in the middle when there are more than one; the seeker's tone is that of the lock furthest on. The lock box is larger than its share of the screen so that it can be read. UITargeting hides the original marker for the player who has a lock, not for all.
Power-ups and their slots appear only some seconds after the start of a multiplayer race: that is the original (UIPerks2::UpdateActivatingIn).
Checked with scripted races (_work/run_dev/arsenal_split.sh, PLAYERS=2 or 4): locks on different cars at the same time, a shot without lock refused for that player only, missiles between players hit, EMP flash only for who is near, airstrike on the leading player, 60 fps with four. Validation: no messages during the race; 3 while the stored pipelines of earlier runs were loaded. Only the first car was driven; no pads, no real second player, sounds not listened to.

## 2027-01-01 game stops when OBS captures it (session Claude, branch freedom-mod)
Reported by the user. Found with a debugger on the stopped game: OBS's layer writes a debug string inside vkQueuePresentKHR, on the recorder thread. OutputDebugString arrives at vectored exception handlers, so LogNativeException (PCD3D11GameDevice.cpp) ran and asked the context for its shaders. The main thread held the context's lock in BeginFrame, waiting for a frame that this recorder thread had to submit: neither went on. Belongs to the Vulkan work (T315/T316): D3D11 has no second thread there, though the handler ran for every string too.
Did: the handler is installed only where there is an ID3D11InfoQueue, that is with the D3D11 debug layer, and ignores debug strings and thread names.
Verified with OBS open and its game capture on: before, the game stopped as OBS attached, twice, and OBS never reported a capture; after, OBS reports "shared texture capture successful" and the scripted race ends normally.

## 2027-01-01 music in races (session Claude, branch freedom-mod)
The user asked for it back. It was not broken: Options, Audio, music mode (ProfileOptions music_type) is off in a new retail profile, and with it off Music_Controller starts no track in a race. New profiles now start with it on; saved ones keep theirs.
Checked by recording the output of scripted races while changing the music volume: with the mode on a track of InGameMusic plays and follows the volume, with it off none does. Beware in scripted quick races: they skip SpMovieScreen, whose End sends CutsceneVideoFinished, so the music stays ducked and every race is silent without that message.
With the music on, the user could not hear the weapons (FreedomModSound adds them to the finished mix at a level set without music). Now, by the music's volume, they are up to 1.7 times louder and the rest steps back to as little as 0.38 while they sound (follower: 6 ms up, 0.4 s down); near full scale the sum bends. Without music as before. BLUR_FREEDOM_PARTS records the parts of the mix. Measured over the quarter seconds with weapons in scripted races: weapons against the rest from -6.2 dB to +5.5 dB, the seeker's and alarm's tones from -10.3 to -4.1 dB, nothing clipped. Not listened to.

## 2027-01-01 T318 mod assets in the repository and the release (session Claude, branch freedom-mod)
Asked for by the user, replacing the earlier note that the user's recordings and models stay only in ignored _work/run_dev. Stored the runtime files the mod loads beside the exe as ordinary files at assets/freedom-mod: sounds/railgun.wav, a10.wav, strike_inbound.wav, minigun.wav, missile.wav and explosion.wav; models/a10.bin, minigun.bin and railgun.bin. Nothing from the retail game is included. Git LFS was tried first but the user's fork cannot push LFS, so the files are committed directly. .github/workflows/release.yml copies both folders into the release zip beside BlurRebuilt.exe, failing if a file is missing; README.md tells the player to copy them. Checked the workflow parses and the packaging copy makes a zip with all nine files at sounds/ and models/.
