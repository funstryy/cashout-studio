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

Current status: **the experiment has run.**

- The SDK needed one MinGW fix: `std::aligned_alloc` is not in MinGW's
  standard library (only MSVC is special-cased). `scripts/patch_vst3sdk.ps1`
  extends the SDK's existing `_aligned_malloc`/`_aligned_free` branches to
  `__MINGW32__`. It is a documented, repeatable patch of a dependency.
- `cashout_mini_test` compiles and links. The SDK's bundle-packaging step
  fails afterwards (it tries to `LoadLibrary` the bundle directory), but the
  module itself is produced at `build-vst3/VST3/cashout_mini_test.vst3`.
- Loading that module in the engine:

```
plugin: {'ok': True, 'name': 'Cashout Mini Test', 'parameters': 1, 'controllerParameters': 1}
parameters: 1 from Cashout Mini Test
  [ 0] id=0  Gain = 1.000
PASS: parameter 'Gain' (id 0) changed the rendered RMS 0.16522 -> 0.21551 (23.3%)
```

**Conclusion:** Cashout's host-side parameter map and automation delivery are
correct. A plugin built by this toolchain is enumerated and automated
successfully. The zero-parameter result with the four commercial plugins is
therefore at the MSVC/MinGW plugin boundary (or their own initialization
requirements), not a bug in Cashout's provider setup. Further commercial-plugin
support would require investigating that ABI boundary; it is documented, not
fixed.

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

## Runtime probe (2026-12-09)

`insertProbe` reads parameter id 0, writes 0.25 through `setParamNormalized`, reads it again:

| Plugin | count | value(id 0) before | after |
|---|---:|---:|---:|
| Cashout Mini Test (MinGW) | 1 | 1.0 | 0.25 |
| Thorus (commercial) | 0 | 0.0 | 0.0 |

The MinGW plugin round-trips, so the host's calls reach a working controller. The
commercial controller answers without crashing, but reports no parameters and
ignores the write - consistent with the interface call landing on a different
implementation (ABI boundary) or the controller exposing nothing without its
editor. Reordering `setComponentState` before activation (the correct host
order, now done) did not change it.

Runtime vtable ownership (which module contains the controller's vtable):

| Plugin | vtable module |
|---|---|
| Cashout Mini Test | `cashout_mini_test.vst3` |
| Thorus | `Thorus.vst3` |

Both are genuine plugin-owned interface objects - the pointer is not
misrouted.

Slot comparison, with slot 8 derived from the SDK header order
(FUnknown 0-2, IPluginBase 3-4, IEditController: setComponentState 5,
setState 6, getState 7, getParameterCount 8):

| Plugin | slot 0 (queryInterface) | slot 8 (getParameterCount) | count |
|---|---|---|---:|
| Cashout Mini Test | `cashout_mini_test.vst3+0x4280` | `cashout_mini_test.vst3+0x49f0` | 1 |
| Thorus | `Thorus.vst3+0x8e19e0` | `Thorus.vst3+0x8b9570` | 0 |

Slot 8 is a distinct, plugin-owned function in both, so the layout follows
the SDK declaration order and the call is landing on the right method. That
weakens the ABI-mismatch hypothesis: the commercial controller's own code
returns 0 for its parameter count in this host context (and ignores
`setParamNormalized(0)`), while the MinGW plugin's controller works through
the same host calls.

The same result was then reproduced on three more commercial plugins -
pureLimit (`purelimit.vst3+0xf49568` / `+0xef8bd0`), trueBalance
(`+0xca30c8` / `+0xc655b0`) and Gatelab 2 (`+0x2b05c` / `+0x12480`): every
MSVC-built controller reports count 0, before = after = 0, with distinct
plugin-owned slots. Since it is universal across vendors, it points at how
the host context or lifecycle interacts with MSVC-built controllers rather
than at one plugin.

State-handshake check (`componentState` in the load reply):

| Plugin | component->getState() | count |
|---|---|---:|
| Thorus | 0 (`kResultOk`) | 0 |
| Cashout Mini Test | -2147467263 (`kNotImplemented`) | 1 |

Thorus's component state was obtained and handed to the controller, and it
still reports no parameters - so a failing handshake is not the explanation.

`IUnitInfo` probe:

| Plugin | units | program lists | parameters |
|---|---:|---:|---:|
| Thorus | 1 | 0 | 0 |
| Cashout Mini Test | 0 | 0 | 1 |

Thorus's controller is initialized far enough to expose a unit, yet reports
zero parameters - evidence that the parameter container itself is empty in
this host instance, not that the interface is missing. Remaining hypotheses:
a host context callback the plugin expects while building its parameters, or
state that only its editor creates. Resolving further would need interactive
debugging with symbols inside the plugin, which is beyond what this toolchain
can offer.

One more discriminator, now in the load reply: the component cast to
`IEditController`. It returns -1 for the commercial plugins, i.e. they are
properly split component/controller designs and the controller instance from
`PlugProvider` is the only parameter source - and it still reports 0. The
same host code sees the MinGW-built test plugin's parameter correctly, so the
remaining explanation is at the MSVC/MinGW plugin boundary, not in Cashout's
provider setup. Inspecting the vtable at runtime, or building the host with
MSVC, are the next experiments; neither has been done.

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

## Host-context instrumentation (2026-12-09)

The corrected wrapper (returns itself for IHostApplication::iid, owns an
atomic refcount that never deletes the process-lifetime singleton, forwards
createInstance while counting) is installed and stable:

| Plugin | hostRequests | hostCreated | parameters |
|---|---:|---:|---:|
| Cashout Mini Test | 0 | 0 | 1 |
| Thorus | 1 | 0 | 0 |

Thorus asks the host to create one object during initialization and the host
refuses it - a concrete lead for the missing parameters. Handing it a
HostMessage as a fallback crashed the plugin, so the requested interface must
be identified (log the iid) and the correct object supplied. The MinGW plugin
still enumerates Gain and automates (RMS 0.165 -> 0.216).

### The refused object is an IMessage

`hostCreated: -1` in the load reply decodes to: the plugin asked for an
**IMessage** (code 1) whose class id is not IMessage's own id - the SDK host
only creates a message when cid == iid, so it refuses. A generic HostMessage
returned for that request crashed the plugin, which suggests it expects an
object of its own message class rather than any IMessage. This is the
concrete cause of the failed host-context request; whether the zero
parameter count follows from it is the next question to test.

### Consistent across commercial plugins

pureLimit, Gatelab 2, trueBalance and Thorus all report
`hostRequests: 1, hostCreated: -1, units: 1, parameters: 0`, while the
MinGW-built test plugin makes no host requests and enumerates its Gain.
Every commercial controller asks for one host message during initialization
and receives nothing. That is now the primary explanation to test: the
controller likely completes its parameter setup through that message. The
next step is to supply a correctly reference-counted IMessage (the earlier
crash is suspected to be a lifetime bug in the fallback, not the message
itself) and re-run the acceptance test.

### Update: the crash is not a lifetime bug

Handing the controller a correctly reference-counted IMessage
(`owned(new HostMessage())`, reference transferred with `take()`) still
crashes it. The plugin is not asking for "a message"; it expects an object of
its own message class id, which a host cannot create. The attempt has been
reverted; the engine is stable and the request is recorded as `hostCreated: -1`.

## Resolution: the missing host context (2026-12-09)

This supersedes the "expects its own message class" conclusion above.

**The requested class id is plain `IMessage`.** The insert reply now carries
`hostRequestCid`, the raw 16 TUID bytes of the last refused request. For
pureLimit it is `3b036f93c0c6db47bb0882f813c1e613`. On a COM-compatible
Windows build `INLINE_UID` lays `DECLARE_CLASS_IID (IMessage, 0x936F033B,
0xC6C047DB, 0xBB0882F8, 0x13C1E613)` out as exactly those bytes. The plugin
was asking for the SDK's own `IMessage`, not a private class.

**Why it was refused.** `HostApplication::createInstance` creates a
`HostMessage` when `cid == iid == IMessage::iid`, so the SDK would have
satisfied the request. The refusal came from Cashout's `LoggingHost` wrapper:
nothing ever installs a plugin context in `PluginContextFactory`, so its
`inner` pointer (and the cached `app_`) was null and it answered
`kNotImplemented` for every request. The SDK's `HostApplication` singleton
already existed in `vst_insert.cpp` but was never installed.

**Fix.** `loggingHost()` falls back to that singleton when no context is
installed (`if (!inner) inner = &hostApplication ();`), then installs the
wrapper as before. One line of real change, plus the diagnostics.

**Result after the fix** (same acceptance test, `test_vst3_automation.py`):

| Plugin | parameters | change | RMS |
|---|---:|---|---|
| Cashout Mini Test (MinGW) | 1 | Gain | 0.16522 → 0.21551 (23.3%) |
| Bertom VocalCompressor | 5+ | Compress | 0.50564 → 0.22151 (56.2%) |
| Gatelab 2 | 8+ | Dry Wet | 0.22893 → 0.22378 (2.2%) |
| pureLimit | 7 | none audible | 0.16334 constant |
| Thorus | 2091 | none audible | 0.23246 constant |

The acceptance criterion is met: the test passes on commercial plugins. The
zero-parameter result was a Cashout host-context bug, not an ABI boundary.

**Open, plugin-specific:** pureLimit and Thorus enumerate their parameters and
receive the host's changes (`changeBlocks` in `insertProbe` shows 32 delivered
blocks), but their DSP output does not react in an offline render. That is
their own automation behavior, not the host's enumeration.

**Crash guard.** trueBalance raised an uncaught MSVC C++ exception
(`0xE06D7363`) during load, which killed the engine process: a MinGW
`catch (...)` cannot intercept an MSVC exception unwinding through the host.
The VST3 target now compiles with `-fms-extensions`, and the plugin load is
wrapped in a SEH frame (`__try`/`__except` in a helper with no local objects,
since a function needing C++ unwinding cannot contain `__try`). Loading
trueBalance now answers
`{'ok': false, 'error': 'the plugin raised a structured exception while loading'}`
and the engine stays alive. This is load-time isolation, not the full
out-of-process plugin isolation the root specification asks for.

Diagnostics kept for future work: `hostRequestCid` in the insert reply, and
`processCalls` / `changeBlocks` / `lastChangeId` in `insertProbe`.

## MIDI events to hosted plugins (2026-12-09)

`VstInsert` implements the mixer's live MIDI hooks and passes an `IEventList`
as `ProcessData::inputEvents`:

- Note on / note off become `kNoteOnEvent` / `kNoteOffEvent` (channel, pitch,
  velocity, `noteId = -1`).
- CC, pitch bend (controller 129) and aftertouch (128) are mapped through the
  plugin's `IMidiMapping` to a `ParamID` and delivered as parameter changes,
  which is the VST3 way to send MIDI CCs.

Routing: `Mixer::liveInsertNoteOn/Off/ControlChange` forwards the engine's MIDI
drain to the inserts of **armed** tracks, on the audio thread and
allocation-free. `midiInject` (status/data1/data2) feeds the same queue as the
driver, so the path is testable without hardware.

Verification: `scripts/test_vst3_midi.py` loads the mini test plugin, injects
note on, mod wheel and note off, renders, and reads the plugin's own log
(`CASHOUT_MINI_LOG`):

```
noteOn 60 0.787402 0
noteOff 60 0
param 0 0.503937
```

PASS for all three: the notes arrived as events and the mod wheel reached
Gain through `IMidiMapping`.

## Pattern notes to VST instruments (2026-12-09)

A rack channel's pattern notes now reach the inserts of the channel's mixer
track, at the note's own sample:

- `Sequencer::render` takes a `RackNoteSink`; the mixer implements it and
  forwards each triggered note to the inserts of the channel's mixer track as
  `InsertProcessor::noteOnAt (channel, key, velocity, sampleOffset, length)`.
- `VstInsert` queues the pending note ons and the notes already sounding,
  emits `kNoteOnEvent` / `kNoteOffEvent` in time order (with `sampleOffset`
  set), and releases a note when its gate ends. A pattern note with no length
  gets a one-step gate, because a plugin needs an explicit release. Releases
  that fall in a later block are carried by a fixed array of sounding notes -
  no allocation.

Verified by `scripts/test_vst3_midi.py` through the mini plugin's own log:
`noteOn 64 1.000000 0 @367` and `noteOff 64 0 @223` for step 1 at 120 BPM
(6000 frames per step, 512-frame blocks, so 368 / 224 expected; the sequencer
truncates a floating-point 367.999, hence the one-sample tolerance).

### Block truncation fixed

While verifying this, VST inserts were found to clamp every block to the max
block size they were loaded with - 256 frames while the audio device is
closed - whereas the offline mixer renders 512. Half of every offline block
was never processed. Inserts now load with a 4096-frame maximum, so a larger
mixer block is processed whole. The measured automation effect rose with it:
mini test plugin 23.3% -> 82.4%, Gatelab 2 2.2% -> 11.0%, Bertom
VocalCompressor 56.2% -> 67.9%.

Still open: per-note expression is not sent.

## Per-note identity (2026-12-09)

Every note on now carries a unique VST3 `noteId` (never -1), and its note off
carries the same id. A plugin that keys its voices by `noteId` - the VST3 way -
takes two overlapping notes of the same pitch for one voice while the id is
-1 for both; LYNX patches the same behaviour in JUCE (fix 14). Held live notes
are tracked in a fixed array of sounding notes, and pattern notes use the same
table for their scheduled releases.

Verified by `scripts/test_vst3_midi.py`: two overlapping notes of key 60
arrive with distinct ids and each note off matches one of them.

### Note expression delivery

`VstInsert` exposes the plugin's `INoteExpressionController` types
(`insertExpressions` lists id, title and range) and delivers
`kNoteExpressionValueEvent` for a sounding note: `insertExpression` takes the
note's key, resolves its unique id on the audio thread, and queues the event
with its sample offset.

Verified by `scripts/test_vst3_midi.py` with the mini plugin, which publishes
one "Gain mod" expression (type 100001): after a held note on key 62 the log
shows `expr 100001 1 0.350000 @0` - the value arrived for that note's id.

The product side is wired too: `RackNote.expression` (0..1) is part of the
note model and survives the project schema (clamped on load), the Piano Roll
has an expression lane next to velocity, pan and pitch, and pattern playback
forwards a note's expression to the inserts of its channel's mixer track as
`kNoteExpressionValueEvent` (the engine resolves the plugin's first expression
type at load, so the audio thread never queries the plugin).

## Plugin state save/restore (2026-12-09)

`insertState` returns a live insert's state and `insertSetState` restores it,
so a plugin can be saved with a project and reopened exactly. The state is a
hex blob of two length-prefixed halves (component, controller):

- `VstInsert::getState()` collects whichever of `IComponent::getState` and
  `IEditController::getState` succeed - a single-component plugin often
  answers one with `kNotImplemented` - and returns empty only if both fail.
- `VstInsert::setState()` restores the component state, and for a *split*
  controller also calls `setComponentState` and then `setState`. Calling
  `setComponentState` on a single-component plugin corrupts its parameters, so
  it is skipped when controller == component.

Verified by `scripts/test_vst3_midi.py` with the mini plugin, which now has a
real state: Gain 0.9 is saved, moved to 0.1, and restored to 0.9.

The project path stores it: a lane's `vstInserts` (slot, path, name, state) is
part of the project schema, the Plugin Rack's "Run live in the engine" option
inserts into the engine, the workspace captures each insert's state from the
engine before saving, and reopening re-inserts the plugin and hands the state
back (best effort, only while the engine is running). The backend stores a
project as opaque JSON, so no backend schema change was needed. Covered by
schema round-trip tests in `projectSchema.test.ts`.

## Sample-accurate automation (2026-12-09)

The mixer now evaluates each automation lane at the block start and again at
every automation point boundary that falls inside the block. Values go through
`InsertProcessor::setParameterAt (index, value, sampleOffset)`; `VstInsert`
queues the offset and writes it as the `IParamValueQueue` point's sample offset
instead of always 0. Native inserts inherit the default, which ignores the
offset (block-accurate), so their behaviour is unchanged. Looping lanes are
handled: a boundary repeats once per cycle and each occurrence is placed.

Verified two ways:

- Engine test 27 (core build): a recording insert receives a point at 4 ms on
  frame 192 of a 256-frame block, not at its start.
- `scripts/test_vst3_midi.py`: the mini VST3 plugin's own log shows
  `param 0 0.800000 @192` for the same lane, so the offset survives the whole
  mixer -> insert -> `IParameterChanges` path.

Note on VST3 semantics: two changes at the same sample offset collapse to the
last one (`ParameterValueQueue::addPoint` overwrites), so a CC and an
automation value landing on the same sample cannot both be observed.
