# Dash Learner v0.3.1 — Geode source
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
- Download the Win64 artifact and extract the .geode package. The included workflow asks the official builder for the SDK version specified in mod.json. No workflow has been run or verified here.
- If the workflow reports a compile error, send its full log; SDK interfaces must be verified by compiling.

## Training in game
1. Use a separate local editor copy of a short, deterministic, cube-only classic level. Open it in ordinary PlayLayer (for example Save and Play). No online ranked levels, leaderboard submissions, platformer mode, dual, or practice checkpoint runs.
2. Pause the level. Click the circular AI button in the right-side pause menu. The mod arms and invokes the native restart action. Click AI again in the pause menu to stop.
3. Let the game restart naturally after deaths. The mod reads native progress, attempt duration and reset/death/completion events. It increments its own training attempts and deaths without user feedback.
4. Click AI again in the pause menu or exit the level to stop input and save. Pausing aborts the active candidate; restart to continue if still armed.
5. A successful local completion ends training automatically. Each unique local level data string has its own brain file in the mod's save directory, so level edits create a fresh brain. Progress, counts and best candidate persist; random exploration state and last-run statistics do not.
6. Avoid manual jumps while actively training, because they can contaminate candidate scores. Do not use modified physics or changing start positions between attempts.
## Learning method and scope
This is an evolutionary search, not a general-purpose neural network or a pre-made replay. It mutates pulse jump timings near its previous furthest point, retains improved candidates, and enforces release gaps. It uses the game's internal progression counter for timing rather than a wall clock, sampled in the command-processing hook, before the native tick. The independent learner tests verify mutation constraints, fitness comparison, persistent best plans, deduplicated terminal events and completion. This does not guarantee a solution to every level. Low rendering update rates can still skip short input pulses, and nondeterministic level triggers can corrupt fitness. Exact game hook timings and UI layout remain untested. The v0.3.1 brain file is separate from the old brain because previously missed jump inputs could contaminate the fitness history. The HUD appears only while training and is hidden in the pause menu. Only simple cube levels are supported; other modes need different controls and are not automatically detected in all cases.
