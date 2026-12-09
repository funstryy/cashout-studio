import type { ChannelSettings, MasterSettings } from './mixerEngine'
import type { EffectNode } from './customEffects'

export interface Clip {
  id: string
  sourceUrl: string
  sourceLabel: string
  /** Position on the global timeline, in seconds. */
  timelineStart: number
  /** Offset into the source audio where playback of this clip begins, in seconds. */
  trimStart: number
  /** Offset into the source audio where playback of this clip ends, in seconds. */
  trimEnd: number
  /** Linear clip gain, 1 = unchanged. Optional for older projects. */
  gain?: number
  /** A muted clip stays on the timeline but is neither played nor rendered. */
  muted?: boolean
  /** Fade-in and fade-out, in seconds. Absent means the engine's 15 ms
   *  anti-click default. */
  fadeIn?: number
  fadeOut?: number
}

/**
 * A plugin that has been printed onto a track.
 *
 * This is a record of what was done, not a live effect chain: a native plugin
 * cannot sit in the browser's signal path, so applying one renders the clips
 * through it and replaces them. Keeping the list means a track can still say
 * what it has been through, and a plugin can be reopened with the settings
 * that print used.
 */
export interface AppliedPlugin {
  /** As the plugin reports itself - this is what shows on the track. */
  name: string
  /** The bundle, so its window can be reopened from the track. */
  path: string
  /** The saved settings this print used. */
  stateKey: string
  /** When it was printed, so the order shown is the order it happened. */
  appliedAt: string
}

/**
 * A VST3 running live in the native engine's insert path, saved with the
 * project so reopening can put it back.
 *
 * Distinct from `AppliedPlugin`: that one was printed onto the clip and the
 * render is the result. This one stays loaded and processes in real time, so
 * what has to be saved is its own state blob, not a rendered file.
 */
export interface VstInsertRef {
  /** Mixer insert slot on the lane. */
  slot: number
  /** The plugin bundle. */
  path: string
  /** As the plugin reports itself, for the UI. */
  name: string
  /** IComponent/IEditController state (hex), captured before saving. */
  state?: string
}

export interface TimelineLane {
  id: string
  name: string
  clips: Clip[]
  settings: ChannelSettings
  /** Track colour, used by the header swatch and the clips on it. */
  color?: string
  /** Optional so projects saved before this existed still load. */
  plugins?: AppliedPlugin[]
  /** Live native VST3 inserts on this lane, restored when the project and the
   *  engine are both open again. */
  vstInserts?: VstInsertRef[]
  /**
   * Live Web Audio inserts, in order. Unlike `plugins` (native VSTs, which
   * can only be printed), these run in the signal path while you listen and
   * are saved with the project.
   */
  liveInserts?: EffectNode[]
  /** Sidechain key per insert slot: slot index -> source track (lane) index.
   *  Only earlier tracks can be a key, which keeps routing acyclic. */
  sidechains?: Record<string, number>
}

/**
 * A rack channel's native instrument, saved with the project.
 *
 * The engine is stateless between runs: this is what lets a reopened project
 * rebuild the same instrument instead of falling back to a default.
 */
export interface NativeInstrumentState {
  kind: 'sampler' | 'synth'
  waveform?: number
  octave?: number
  detuneCents?: number
  attack?: number
  decay?: number
  sustain?: number
  release?: number
  cutoff?: number
  resonance?: number
  filterType?: number
  gain?: number
  pitchSemitones?: number
}

/**
 * One note in a channel's piano roll.
 *
 * Positions are in steps rather than seconds, deliberately: a pattern has to
 * survive a tempo change, and a note recorded at 140 BPM that stays on beat
 * three when the project moves to 128 is the whole point of a sequencer.
 */
export interface RackNote {
  id: string
  /** Where it starts, in steps from the top of the pattern. Fractional is
   *  allowed - that is how a note lands off the grid after a nudge. */
  start: number
  /** How long it sounds, in steps. */
  length: number
  /** MIDI note number. 60 is middle C, which is also the channel's own
   *  unpitched playback rate - a note at 60 sounds like the raw sample. */
  key: number
  /** 0..1. Scales the note's gain, not the channel's. */
  velocity: number
  /** -1 (left) .. 1 (right), 0 centre. Optional: older projects have none. */
  pan?: number
  /** Fine pitch in cents, -100..100. Optional: older projects have none. */
  detune?: number
  /** Per-note expression, 0..1, sent to a live VST insert as
   *  kNoteExpressionValueEvent. Optional: older projects have none. */
  expression?: number
  /** A muted note stays drawn but is not scheduled. */
  muted?: boolean
}

/** One sample, the steps that fire it, and the notes that pitch it. */
export interface RackChannel {
  id: string
  name: string
  sourceUrl: string
  /** One flag per step; the array's length is the pattern length. */
  steps: boolean[]
  settings: ChannelSettings
  /** Semitones, so one sample can cover more than one note. */
  pitch?: number
  /**
   * The piano roll's contents.
   *
   * A channel is either a step channel or a note channel, the same way FL
   * Studio works: once there are notes, the step row stops being what plays
   * and becomes a summary of it. Keeping both on one channel rather than
   * splitting the types means a hi-hat programmed on the grid can be opened
   * in the piano roll and given real pitches without being rebuilt.
   */
  notes?: RackNote[]
  /** Whether the notes or the steps are what sounds. Set the moment the
   *  first note is drawn, so the two can never both play at once. */
  mode?: 'steps' | 'notes'
  /** The channel's colour in the rack and the roll. Optional for old projects. */
  color?: string
  /** The key/scale the roll highlights, remembered with the channel. */
  scale?: { root: number; type: string }
  /** Per-step gain in step mode, 0..1. Optional: absent means every step is 1. */
  stepVelocity?: number[]
  /** A disabled channel is silent and costs nothing - it is not built at all. */
  enabled?: boolean
  /** The native instrument this channel plays. Absent = the default sampler. */
  instrument?: NativeInstrumentState
}

export const MIDDLE_C = 60

export function channelNotes(channel: RackChannel): RackNote[] {
  return channel.notes ?? []
}

export function channelMode(channel: RackChannel): 'steps' | 'notes' {
  return channel.mode ?? (channel.notes?.length ? 'notes' : 'steps')
}

/** One channel's data inside a pattern: what the step row and the roll hold. */
export interface RackPatternData {
  steps: boolean[]
  stepVelocity?: number[]
  notes?: RackNote[]
  mode?: 'steps' | 'notes'
}

/**
 * A pattern: a snapshot of every channel's sequencing data.
 *
 * Channels themselves (sample, name, mixer strip, volume) belong to the rack
 * and are shared by all patterns, exactly like FL: the same kick is in every
 * pattern, but it is programmed differently in each. The live channel data is
 * what the editors work on; switching patterns captures it into the current
 * pattern and loads the next one.
 */
export interface RackPattern {
  id: string
  name: string
  color?: string
  /** Keyed by channel id. */
  data: Record<string, RackPatternData>
}

export interface ChannelRack {
  channels: RackChannel[]
  /** A bar is four beats, so 16 is a sixteenth-note grid. */
  stepsPerBar: number
  bars: number
  /** Swing, 0..1: how far the odd steps are pushed late. Optional for old projects. */
  swing?: number
  /** Patterns, added after the first version: absent in old projects. */
  patterns?: RackPattern[]
  activePatternId?: string
}

export interface LoopRegion {
  enabled: boolean
  startSec: number
  endSec: number
}

/** One point of an automation clip; position is 0..1 inside the clip. */
export interface AutomationPoint {
  position: number
  value: number
  curve: 'step' | 'linear' | 'smooth'
}

/**
 * An automation clip on the arrangement.
 *
 * `target` is a stable string, not an object reference, so a clip survives
 * reordering and reloading:
 *   instrument:<channel>:<param>
 *   effect:<track>:<slot>:<param>
 *   mixer:<track>:volume|pan
 *   insert-bypass:<track>:<slot>
 */
export interface AutomationClip {
  id: string
  /** Optional display name; the target label is used when absent. */
  name?: string
  target: string
  startSec: number
  lengthSec: number
  loop: boolean
  enabled: boolean
  points: AutomationPoint[]
}

export interface TimelineProject {
  /** Schema version; migrated on load by audio/projectSchema.ts. */
  version: number
  lanes: TimelineLane[]
  master: MasterSettings
  pxPerSecond: number
  /** Optional so projects saved before the transport existed still load. */
  bpm?: number
  loop?: LoopRegion
  /** Optional so projects saved before the rack existed still load. */
  rack?: ChannelRack
  /** Arrangement markers, added by the v2 schema. */
  markers?: unknown[]
  /** Automation clips, added by the v2 schema. */
  automation?: AutomationClip[]
}

export const DEFAULT_BPM = 100

export function projectBpm(project: TimelineProject): number {
  return project.bpm ?? DEFAULT_BPM
}

export function projectLoop(project: TimelineProject): LoopRegion {
  return project.loop ?? { enabled: false, startSec: 0, endSec: 0 }
}

export function lanePlugins(lane: TimelineLane): AppliedPlugin[] {
  return lane.plugins ?? []
}

export function clipDuration(clip: Clip): number {
  return clip.trimEnd - clip.trimStart
}

export function clipEnd(clip: Clip): number {
  return clip.timelineStart + clipDuration(clip)
}

export function projectDuration(project: TimelineProject): number {
  let max = 0
  for (const lane of project.lanes) {
    for (const clip of lane.clips) {
      max = Math.max(max, clipEnd(clip))
    }
  }
  return max
}
