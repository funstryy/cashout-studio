# VST3 parameter automation

## SDK

- Source: the official Steinberg VST3 SDK, https://github.com/steinbergmedia/vst3sdk
- Pinned: tag/commit `3cdf9ca` ("VST3 SDK 3.8.1"), cloned with submodules.
- Location: `external/vst3sdk/` (gitignored: it is a dependency, not project source).
- Acquisition:

```powershell
git clone --depth 1 --recurse-submodules --shallow-submodules `
  https://github.com/steinbergmedia/vst3sdk.git external/vst3sdk
```

- License: Steinberg dual license. Cashout uses the GPLv3 option, which is
  compatible with Cashout's AGPL-3.0. The SDK's own notices stay in the
  dependency folder; see `docs/THIRD_PARTY_NOTICES.md`.

## Build

`engine/CMakeLists.txt` already had the `CASHOUT_ENGINE_VST3` option (default
ON) pointing at `external/vst3sdk`. Verified with clang 23 / llvm-mingw:

```powershell
cmake -S engine -B engine/build-vst3 -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCASHOUT_ENGINE_VST3=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
cmake --build engine/build-vst3 --target cashout_engine
```

Result: `cashout_engine.exe` links against the real SDK (`sdk_hosting`,
`base`, `pluginterfaces`).

## Parameter model (`engine/src/vst_insert.*`)

- On load, after the component and controller are connected through
  `PlugProvider`, the controller's parameters are enumerated with
  `getParameterCount` / `getParameterInfo`.
- `Impl::parameterIds` maps Cashout's 0-based parameter index to the plugin's
  stable VST3 `ParamID`. The plugin is always addressed by ID, never by name.
- `VstInsert::setParameter(int index, float value)` overrides the mixer's
  `InsertProcessor` hook and forwards to the existing `setParameter(ParamID,
  normalised)` path, which queues the change through `IParameterChanges` for
  the next processing block and also updates the controller so the plugin's
  own editor follows.
- Discovery accessors: `parameterCount()`, `parameterId(index)`,
  `parameterName(index)`, `parameterValue(index)`.

## Automation integration

Automation targets of kind `Effect` already carry `track`, `slot` and
`param`. The mixer delivers them to the insert's `setParameter(index, value)`,
which now reaches the plugin. Offline rendering uses the same mixer path.

## Same-toolchain ABI experiment

To separate a host bug from a MinGW/MSVC boundary issue, `engine/tests/mini_plugin.cpp`
is a minimal original VST3 plugin (single component, one automatable gain
parameter, no editor) built by this same clang/MinGW toolchain:

```powershell
cmake -S engine -B engine/build-vst3 -DCASHOUT_BUILD_VST3_TEST_PLUGIN=ON
cmake --build engine/build-vst3 --target cashout_mini_test
```

Current status: the target configures but does not build yet. The VST3 SDK's
own `sdk` library fails to compile under MinGW in
`public.sdk/source/vst/utility/alignedalloc.h:59`, which uses
`std::aligned_alloc` - absent from MinGW's standard library (the SDK only
special-cases `_MSC_VER`). Precise blocker; a documented SDK patch or a
different allocator shim is the next step, not a host change.

The option is OFF by default, so the product build is unaffected.

## Real-plugin verification (2026-12-09)

`scripts/test_vst3_automation.py` starts the VST3-enabled engine, loads an
installed plugin, enumerates its parameters, sweeps them and compares rendered
WAVs.

Result with four installed plugins (pureLimit, Thorus, Gatelab 2, trueBalance):

- The engine loads each plugin successfully (`{'ok': true, 'name': ...}`).
- `IEditController::getParameterCount()` returns **0** for every one of them,
  even after the component state is passed with `setComponentState`.
- Therefore **no parameter could be automated or rendered**, and VST3
  automation is **not verified**. The test correctly reports FAIL.

This is a host-side problem, not a plugin-specific one. The first follow-up
experiment - enumerate with `getParameterInfo` instead of trusting
`getParameterCount` - also returned nothing (`getParameterInfo(0)` fails), so
the controller answers no parameter queries at all.

Next lines of investigation, in order of cost:

1. `setComponentHandler` on the controller (no ready-made handler in the SDK;
   a minimal `IComponentHandler` has to be implemented).
2. Build one of the SDK sample plugins with this same MinGW/clang toolchain
   and load it: if it reports parameters, the fault is in the MSVC/MinGW
   boundary of the controller interface; if not, it is in this host's
   provider setup. This needs disk space and is the decisive experiment.

Also tried and still returning zero: `setComponentHandler` with a minimal
host-side `IComponentHandler` (now attached in `VstInsert::load`), and
enumerating with `getParameterInfo` instead of `getParameterCount`.

The existing `setParameter(id, value)` delivery path is implemented and
compiles, but it must not be described as working until this test passes.

The plugin editor, parameter list in the UI and ParamID persistence depend on
enumeration working, so they remain open.

- Persist parameters by `ParamID` in the project (the engine command still
  carries an index, resolved at load).
- Expose the parameter list through the engine's JSON protocol and the
  plugin rack UI.
- Verify with a real test plugin: the SDK's sample plugins can be built for
  this, and the acceptance workflow (enumerate, automate, save, reopen,
  render) is not yet demonstrated with an actual plugin.
- Component/controller state persistence already exists in the plugin host
  path; parameter-level restoration must be added with the project format.

No claim of working VST3 automation is made until that plugin test passes.
