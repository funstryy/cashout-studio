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

## Known remaining work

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
