# Dash Learner v0.6.16 — Geode source
Target: Windows x64, GD 2.2081, Geode SDK/loader 5.11.2.
This is a C++ source project, not a precompiled .geode or DLL. It replaces the screen-capture Python approach; there is no Python installation required. The independent learner was compiled and exercised on Linux, but the Geode integration was not compiled here because the SDK and Windows build environment are unavailable. Do not assume the mod is runtime-tested.

## Build a .geode
Option A: Windows local build
1. Install Visual Studio C++ desktop build tools, CMake and the official Geode CLI: https://docs.geode-sdk.org/getting-started/geode-cli
2. Install/configure the SDK at the **v5.11.2** tag and the matching Windows binaries. Consult https://docs.geode-sdk.org/getting-started/sdk and the official release at https://github.com/geode-sdk/geode/releases/tag/v5.11.2. Do not build against a 2.209 or v6 SDK.
3. Open a new developer terminal to pick up GEODE_SDK. Run Build.bat or run `geode build` in this directory. On success the CLI may auto-install to its configured profile; otherwise locate the generated ccoil.dashlearner.geode under build.
4. Install the generated package into the corresponding Geode mods folder and restart the game.
Option B: GitHub Actions (no local SDK required)
- Create a repository you control, add the entire source directory including .github/workflows/build.yml, and run the Build Geode 2.2081 mod workflow from the Actions tab.
- Download the Win64 artifact and extract the .geode package. The included workflow asks the official builder for the SDK version specified in mod.json. The CI workflow compiles the Windows package; live game testing remains separate.
- If the workflow reports a compile error, send its full log; SDK interfaces must be verified by compiling.

## Training in game
1. Open a local editor copy of a normal classic level. Training is for local experiments, not leaderboard submissions. Practice, platformer and dual mode are unsupported.
2. Pause. The mode button cycles V3 (default), Hybro (V4), and Neuro. Click AI to start training and restart. Click AI again to stop. Switching modes stops training until started again.
3. The HUD reports native attempts, deaths, wins, progress, seconds, inputs sent, the nearby hazard distance, and current hold/release and gamemode. Pause aborts the current trial; restart to resume if still armed.
4. Each level stores independent brains for the three selectable models. Retired Timing and V2 saves remain readable and untouched by ordinary training. Do not manually jump during training.

## Experimental neuroevolution
Neuro uses a small neural controller for each of eight gamemodes, taking geometry proximity, ground state, velocity, speed, gravity, and the current button state as inputs. It may tap, hold, release or wait based on the sensed state, rather than editing a predefined click schedule. It starts from a rough heuristic and evolves weights from trial fitness; occasional larger mutations explore different behaviour. Timing mode retains the original timestamp optimiser. The geometry sensor is a static snapshot of approximate object rectangles taken at reset; moving or changing objects, slopes, portals and other special interactions are not fully modelled. Other gamemodes have experimental policies, not guaranteed solutions. The standalone controller tests cover sensor response, mutation, fitness and persistence; actual in-game behaviour needs testing.

## Training history (G button)
Open the G pause-menu button to see the selected mode’s recorded outcomes. X is actual attempt number, Y is percentage. Each page contains up to 40 outcomes; arrows page through records or select individual trials. Auto scales Y to the page’s highest progress, Full fixes Y at 100%. Red: hazard, orange: solid or slope, gray: other/unknown, green: completion. The detail panel shows the collision object ID when available, gamemode, input state, grounded state, coordinates and velocity. History is saved independently for each level and mode. Older attempts were not recorded by v0.4.0 and cannot appear retroactively. Collision classification is based on the object supplied by the native death hook, not inferred intent.

## Saved sessions (S button)
Six slots per local level, each with independent Hybro, V3 and Neuro brains and logs. Slot 1 uses the original filenames, preserving existing data. Slots 2–6 start empty until trained. Select a row to save and stop current training and switch slots. The selected slot persists across restarts, and the HUD identifies it. Run / total counts attempts since opening this level or switching slots versus all attempts in this slot. The history graph uses the selected slot.

## Neuro V2 (V2 mode)
The V2 controller uses localized action-value learning (not a neural-network weight mutation), based on 90-unit spatial cells plus sensor state. It selects waiting, taps, 24-tick holds, 72-tick holds, or release intervals. It rewards observed forward progress and passing spatial cells, penalizes the fatal action and recent decisions, and concentrates exploration near the furthest known point. Repeated earlier failures allow recovery exploration. V2 stores a separate brain and history per slot. The other modes remain unchanged. HUD shows reward/penalty totals for the running attempt. It is still experimental and does not guarantee human-like performance.

## V2.1 reward rebalance
V2 earns one point for each new percentage point reached in a run (not for each decision or elapsed tick). Death costs 3 + 0.4 × reached percentage points, distributed among up to four recent decisions. A completion adds 15 points. Original V2 files remain untouched; rebalance uses a fresh local2 brain/history so incompatible reward values cannot contaminate the experiment.

## V3 predictive learner and Visuals (V)
V3 calibrates horizontal speed, gravity and jump velocity from observed cube movement, searches hold/release paths up to 180 normalized full physics steps ahead and replans every two steps. It treats static solid tops as landing surfaces and sides/undersides as collisions. Repeated deaths adjust approximate hazard margins and test alternate physics estimates. Normal-gravity cube only; other modes fall back to the independent V2 controller. This is a bounded approximate planner, not a full physics replay or neural network. Static rectangular geometry does not fully model slopes, moving objects, orbs, portals, or exact triangular hitboxes.
Toggle V in the pause menu, select V3, and start AI training. The overlay uses world units: red hazard rectangles and dangerous faces, blue solid labels, green landable tops and surviving planned path, orange partial plan, red predicted failure, muted blue alternate surviving path. The motion estimates and observed jump/missed counts are shown above the cube. V3 has new separate save files and recorded history. The overlay and player-layer alignment require live testing.

## 0.6.1 manual teaching / pause inspector
- H (human) in the lower-left pause menu enables manual teaching and disables automatic input. Resume from the current position or restart and play normally. Press, hold and release jump as usual. At death, pause, restart, or completion, the mod saves examples at least 40 game units behind the farthest point you reached (or all examples on completion), avoiding the immediate fatal tail.
- H again stops teaching; AI restarts V3. Matching demonstrated position, height, vertical velocity, mode, and gravity can supply the action instead of the planner. A DEMO label identifies this. This is local imitation memory, not general neural-network training; unobserved states still use V3.
- V enables the overlay. Pause freezes the last snapshot, and View hides pause controls and the pause backdrop (if it is a color layer); Back restores them. The overlay is parented to the PlayLayer once and uses the player's parent world transform converted back to the overlay's coordinates; persistent line pools avoid repeatedly clearing the draw buffer. Labels are culled to reduce overlap. Visual alignment and native hooks still require actual game testing.
- Demonstrations use independent .teach files per V3 session and do not change earlier timing, neuro or V2 files.

## 0.6.2 physics normalization and reset controls
The native progress counter advances two increments per full physics step and one per half step. The new planner uses world units per 1/240 second and converts native Vels to those units. A standard normal-speed cube starts with approximately 66–67 units of jump rise and 123 units travel; observed velocity and position refine the model within plausible normal-cube bounds. Internal speed settings select a baseline for each speed portal. Old PREDICT1 calibration is discarded automatically while V3 attempts, recorded history, and teaching demonstrations remain. Cyan dotted curve is the unobstructed jump, separate from collision-tested selected and alternative trajectories. This is still approximate normal-gravity cube physics, not exact handling of mini cube, unusual gravity or moving objects.
In S, select a session and use Clear mode (current model only) or Clear slot (all four models, history, demonstrations and calibration). Press again to confirm. Files are moved to the local cleared-training recovery folder; other slots are unaffected. Training stops before clearing.

## 0.6.3 slope geometry, transfer and record burst
- Static slope surfaces are queried from the native object, with occupied triangular geometry rather than the whole bounding rectangle. Upright cube planner can ride floor slopes; wave lookahead compares held/released trajectories against triangles. Rotated/moving/custom interactions remain approximate.
- Red outlines and labels indicate dangerous solid surfaces, hazards and slopes. V3 visuals show hold/release estimates in every mode including teaching; non-cube previews are approximate short constant-input projections, not native collision replays. Green/blue show no predicted collision within the preview, red marks a predicted collision.
- V2 and V3 keep independent per-level local brains and separate relative-state action tables. Matching tables from other levels in the same slot/model are imported when entering a level or selecting a slot. No positions or click times are transferred. Positive evidence requires surviving another 45 units; terminal failure is negatively credited. V3 cube only uses shared knowledge to break equally safe planning choices. Old data remains valid, but transferable knowledge begins accumulating with this version. Clear removes this level's contribution, not other levels' knowledge.
- A new progress record (over the prior best by 0.05 percentage points) grants +20 once per run. The HUD briefly highlights the boost for 0.6 seconds; normal progress rewards and escalating death penalty remain. Timing and Neuro V1 fitness are unchanged.

- V3 ship and wave search short sequences of hold/release decisions, favoring survival and clearance. Ship acceleration is refined from measured motion when input is unchanged. Other non-cube modes remain sensor-driven and have estimated visual rollouts.

Teaching memory now retains independent hold/release votes from repeated successful demonstrations. Conflicting observations return control to the planner rather than blindly copying the newest session. Older DASHTEACH1 examples migrate on load; new demonstrations also train the transferable sensory model from successful prefixes.

## 0.6.4 outcome-driven learning
V3 records actual held/released decisions (including demonstrations), position, mode, grounded state, gravity, velocity and predicted survival. On a real death it stores the collision position, native object ID/type and recent causal actions; repeated identical failures increase the cost of similar decisions inside cube, ship and wave beam searches. Successful passage beyond a previous death location reduces the learned risk. When a recent prediction falsely promised survival, the planner increases its local collision safety margin. A strongly contradicted demonstration may be vetoed in favor of a viable alternative. Relative sensor-context failure evidence is imported from other levels in the same session slot, without transferring their absolute death locations. The HUD reports learned failure-state count and false-safe corrections. The new .mistakes sidecar is included in session clearing, and missing old files are accepted; older attempts do not retroactively contain these detailed decision traces. All estimates remain approximate and live performance must be tested.

## 0.6.5 practice, StartPos and shape geometry
- Practice and StartPos sessions train on the actual spawn/checkpoint state. The same level memory learns from those runs; rewards count progress from the segment start, and a segment completion never updates the full-level best or win total. History records start/end percentages; blue vertical lines show partial attempts. Training from practice/StartPos resumes from the paused position; native checkpoints govern retries. Timing/Neuro modes automatically switch to V3 for partial runs; V2/V3 both support partial scoring.
- Circular hazards use native collision radius and centre; non-quarter-turn objects use native oriented-box corners. Circle/box and convex polygon/box narrow-phase checks avoid empty bounding-box corners. The overlay now shows hazards red, solids/slopes blue, and predicted collisions red. Rotated native boxes are not a reconstruction of arbitrary art or every custom shape. Geometry transforms are sampled at reset/segment start; continuously moving geometry and exact player rotation remain limitations.

## v0.6.6 — failed takeoff correction
Manual failed cube jumps no longer become positive demonstrations simply because they travel 40 units. The learner records manual failures and assigns airborne deaths to the observed takeoff instead of the preceding waits. Demonstrations cannot override a clearly unsafe predicted action or a known bad takeoff when waiting is safe. Existing session files remain compatible.

## v0.6.7 — Interactives
Orbs, pads, and portals are indexed separately from solids/hazards. The overlay identifies their activation rectangles in yellow, with purple saved demonstration samples. The normal-gravity cube beam search simulates optional yellow/pink/red/black orbs and automatic yellow/pink/red pads using provisional impulse estimates. Gravity, dash, teleport, spider and trigger interactions and portals are recognised but not simulated; the game still executes them natively. Existing save keys are unchanged outside nearby interaction contexts.

## v0.6.8 — Shared-input duals

- Dual portals no longer stop training or teaching. True two-player input and platformer remain unsupported.
- V3 uses a shared-action beam planner for both avatars, including separate modes, gravity, velocity, size and solid/hazard collision checks. One press/release is synchronized to both native players. Other models continue using their original first-player policy with shared input.
- Teaching matches both avatars' states; solo examples never match dual examples. Old teaching saves load automatically; new dual lessons use DASHTEACH3. Do not downgrade after writing new lessons without backing up sessions.
- Dual death history records the affected avatar, with separate mistake files for each. Session clearing also clears those files.
- Visuals display both paths and joint estimated survival. The dual model is approximate, especially portals, interactives and gravity transitions within the predicted horizon: it replans using actual game state rather than claiming exact physics.
- Standalone regression tests include mirrored dual balls and joint demonstration persistence. In-game Windows verification is still required.

## v0.6.9 — Balanced wave control

- Dedicated V3 wave planning favors deliberate diagonals, corridor clearance and longer holds while keeping survival ahead of click cost. Tight passages use finer search steps, including immediate reversals.
- Uses observed horizontal motion and stable wave slopes to calibrate speed and mini-wave/gravity changes. Replans frequently instead of blindly replaying click timing.
- Wave demonstrations still inform decisions; very short noisy reversals are discouraged if a safer plan exists. Dual-wave branches also penalize extra changes.
- No increased reward for wave sections, no CPS cap, no save format changes.
- Synthetic tests cover a wide corridor, urgent reversal, mini/inverted motion, and speed calibration. Windows in-game verification is still required.


## v0.6.10 — Decision Inspector
- Pause and select **Brain** to inspect recent V3 decisions and the last fatal sequence. Use arrows to navigate, Latest to jump to the end, and Recent / Last death to switch traces.
- The chart compares the cached selected and alternative planner routes with actual subsequent motion (which may include replanning). Purple identifies the second avatar.
- Shows estimated survival ticks, planner action versus executed action, demo match/rejection, memory risk, actual position and native velocity, and the death outcome and new memory entries or false-safe corrections.
- Live ON toggles a lightweight gameplay status line. Capture is bounded and in-memory only; no changes to training saves, physics or rewards. No probability or simulated emotional state is reported.

## v0.6.11 — Section training and pause continuity
- Enable native practice mode and auto-checkpoints (or place checkpoints yourself), then press AI. StartPos runs work the same way. Partial runs select V3 automatically and use the native respawn position; they do not count as full completions.
- Successful actual input/state samples from partial runs are banked in a distinct .practice memory, including dual states. Unsafe final approaches are excluded; a successful segment completion banks its tail. Normal runs can consult these lessons, after manual teaching and subject to the planner/mistake veto. Native checkpoint placement is not modified.
- Pausing freezes new decisions and keeps the training attempt alive. Resume continues instead of aborting. The independent pause latch guards against late physics callbacks.
- Cube prediction handles blue/green gravity orbs and blue gravity pads, upside-down cube acceleration, and buffered/consumed orb inputs. These are approximate simulated effects, not exact native orb or special dash/teleport physics.
- Old saves are compatible, and clearing V3 clears learned practice samples. Moving or editing StartPos objects may change the existing level-content save key; use a single unchanged editor level for shared lessons.

## v0.6.12 — Global saves, skill transfer and noclip learning
- Saves > Clear All archives all models, history, demonstrations, practice memories, physics calibration and mistakes across every recognised level in the active session slot. Confirm twice. Other slots and unrelated files are left intact.
- Existing exact context knowledge is weighted more strongly. A transient similar-geometry index is derived from older saved knowledge without changing the format or duplicating imported data. It preserves mode, distance, gravity, ground, input state, velocity, and interaction identity. Familiar local situations explore less but continue adapting; predicted survival takes priority. Dual mistake memories are also imported independently.
- NC in pause menu marks an external noclip run as learning-only. It does not enable or change noclip itself. V3 additionally suspects noclip after sustained deep hazard/solid overlap or a prevented native death callback; detection is heuristic and can miss or falsely flag objects. Use NC explicitly for reliable score isolation. Suspected/marked runs cannot record full wins or bests. Unsafe collision stretches and their run-up/recovery are excluded from section memories. Practice and StartPos continue using the same guarded section memory.
- Old saves still load. Noclip history has runKind 3; earlier versions may skip these rows.

## v0.6.13 — Speedhack timing and automatic practice
- Native command updates remain the primary input hook; a guarded primary-player physics fallback handles movement when command hooks are missing. Native held-button state is checked before commands so stale cached input cannot leave a button down.
- The logical training clock tracks native progress and callback simulation duration. When a speedhack batches steps, the cube, ship, wave and dual planners account for the longer interval before the next input opportunity. The HUD shows a step length beside input count on long intervals. This cannot create missing physics steps or guarantee compatibility with every speedhack.
- Pause > AP enables optional automatic practice for V3, default off on entry to a level. After six deaths within 55 world units, it switches using native practice mode on the next restart. During owned practice it requests native checkpoints at relatively clear locations and learns the sections.
- After passing the obstacle by eight percentage points (up to 100%), it banks the safe portion and schedules a normal restart. If the native completion screen appears first, the user can restart manually. Manual practice, StartPos, and noclip learning are not auto-switched. AP can be disabled without forcing an exit from native practice.
- All existing training files remain compatible. Windows integration and actual speedhack behaviour require in-game verification.

### Interface refresh (v0.6.13)
Dark, bordered controls with clipped diagonal stripes, fixed-size press behavior, full pause-control names, active-save highlighting, and separated chart/details and save-management footers. Save paths and formats are unchanged. Auto P is the automatic practice toggle.

## v0.6.14 — Hybro (V4), Neuro and solid geometry
- V3, Hybro and Neuro are the only selectable models. Timing and V2 are retired from the UI; their old files are not automatically deleted or rewritten.
- Hybro has an independent predictive brain, history, demonstrations, mistakes, practice memories and Neuro genome. It uses V3's route search and learned collision risk; a confident neural vote can choose the competing route only when both routes have sufficient estimated survival and are close in length. Dual voting requires agreement across both players. Demonstrations and mistake checks still take precedence. The neural genome evolves on full attempts where it actually changed a choice; practice/StartPos and noclip do not contaminate its full-attempt fitness. Hybro starts fresh instead of modifying or silently cloning V3/Neuro saves. The Brain inspector reports neural choices and the HUD shows a neural override count.
- Neuro has stronger plateau exploration, shorter tap commitment, a small hold/release deadband, a reachable-orb sensor prior, and progress-based selection (no reward for remaining longer at the same percentage). The old genome storage format remains valid.
- Walking modes distinguish supported landings from side/underside collisions. Cube predictions scale body geometry for mini mode, no longer infer an infinite floor from a platform, keep solid collision margins separate from hazards, and follow supported rising or descending inclines. Slope indexing samples the native slope inside its bounds and falls back to native floor/wall orientation rather than a full rectangle. Green shows the gravity-facing supported edge, blue the solid outline, red hazards. Wave/ship keep conservative collision checks rather than pretending all surfaces are walkable.
- Approximate physics and static geometry are still not exact GD collision simulation. Actual in-game Windows integration, collision alignment, and whether Hybro outperforms V3 must be tested.

## v0.6.15 — Windows constructor hotfix
Explicit Hybro construction fixes MSVC C2512 when resetting a training save. No save format or learner behaviour changes.

## v0.6.16 — World knowledge and meaningful inputs
- V3 and Hybro acquire a separate per-mode, per-size model from actual consecutive physics observations: speed per speed band, held/released acceleration, wave slope, takeoff impulse, gravity-switch velocity and observed landing offsets. Counts and estimates survive restarts. Ball, UFO, robot, spider and swing now use single-avatar multi-action rollouts with the learned parameters instead of raw sensor-only decisions. Cube, ship, wave and dual use their existing search plus measured parameters.
- Actual nearby orb/pad/portal transitions provide type-specific evidence about impulses, gravity reversals, mode, size and speed changes. Solid supports and genuine native deaths are recorded by object type. Ambiguous simultaneous interactions, dubious movement and ordinary clicks are excluded where possible. Transfer uses only relative mode/type knowledge from other levels in the same slot/model, never their coordinates or click sequences. Unknown or complex triggers, moving geometry and teleport destinations remain approximate or unsupported.
- Native No Touch interactives are excluded from activation predictions. For an airborne real press inside an orb core, three separate no-response attempts mark that particular instance as suspect; genuine responses can reverse a suspicion during manual teaching. Such suspicions never transfer to other levels. Grey overlay identifies No Touch / suspect fake orbs.
- Edge-trigger modes no longer re-send presses merely because the native button was consumed. New airborne ball/spider presses without a plausible orb are suppressed. Mode changes invalidate cached generic plans. Brain and HUD show sampled mode observations and object-type counts.
- The new .world sidecar follows the existing save slot, clear and recovery archive system. Old saves load without a sidecar. Marked or detected noclip intervals do not contribute to world physics; genuine practice and teaching observations do.
- These are learned approximations, not exact native simulation or guaranteed progress. Windows compilation and in-game Nine Circles behavior remain unverified.
