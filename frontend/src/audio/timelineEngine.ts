/**
 * Generalized N-lane Web Audio engine for the timeline editor, built on the
 * same per-channel effect chain as mixerEngine.ts (buildChannel/
 * applyChannelSettings, exported from there for reuse here) - the mixer's
 * own buildMixGraph/STEM_NAMES stay fixed at exactly 4 stems and are
 * untouched; this module is the arbitrary-lane-count counterpart.
 */
import { applyChannelSettings, buildChannel, getReverbImpulse } from './mixerEngine'
import type { BuiltChannel, ChannelSettings, MasterSettings } from './mixerEngine'
import { buildChain } from './customEffects'
import type { BuiltChain, EffectNode } from './customEffects'

export interface TimelineGraph {
  ctx: BaseAudioContext
  lanes: BuiltChannel[]
  master: BuiltChannel
  /** Where a lane's clips connect: the insert chain's input, or the channel. */
  laneInputs: AudioNode[]
  /** Live insert chains, kept so they can be disposed with the graph. */
  chains: BuiltChain[]
}

export function buildTimelineGraph(
  ctx: BaseAudioContext,
  laneCount: number,
  impulse: AudioBuffer,
  laneInserts?: (EffectNode[] | undefined)[],
): TimelineGraph {
  const master = buildChannel(ctx, true, impulse)
  master.output.connect(ctx.destination)
  const lanes: BuiltChannel[] = []
  const laneInputs: AudioNode[] = []
  const chains: BuiltChain[] = []
  for (let i = 0; i < laneCount; i++) {
    const ch = buildChannel(ctx, false, impulse)
    ch.output.connect(master.input)
    lanes.push(ch)

    // Inserts sit before the channel fader, the way a console's insert point
    // does: the effect sees the raw clip, and the fader still rides the
    // result. A chain with nothing active is not built at all.
    const inserts = laneInserts?.[i] ?? []
    if (inserts.some((effect) => !effect.bypassed)) {
      const chain = buildChain(ctx, inserts)
      chain.output.connect(ch.input)
      chains.push(chain)
      laneInputs.push(chain.input)
    } else {
      laneInputs.push(ch.input)
    }
  }
  return { ctx, lanes, master, laneInputs, chains }
}

export function effectiveLaneGain(settings: ChannelSettings, anySolo: boolean): number {
  if (settings.muted) return 0
  if (anySolo && !settings.solo) return 0
  return settings.volume
}

export function applyLaneSettings(graph: TimelineGraph, laneIndex: number, settings: ChannelSettings, effectiveVolume: number): void {
  applyChannelSettings(graph.lanes[laneIndex], settings, effectiveVolume)
}

export function applyMasterSettings(graph: TimelineGraph, settings: MasterSettings): void {
  applyChannelSettings(graph.master, settings, settings.volume)
}

function disconnectChannel(ch: BuiltChannel): void {
  ch.volumeGain.disconnect()
  ch.eqLow.disconnect()
  ch.eqMid.disconnect()
  ch.eqHigh.disconnect()
  ch.comp.disconnect()
  ch.panner?.disconnect()
  ch.dryGain.disconnect()
  ch.wetGain.disconnect()
  ch.convolver.disconnect()
  ch.analyser?.disconnect()
}

/** Must be called when the editor closes/navigates away, same discipline as
 * mixerEngine's disconnectMixGraph - otherwise the processing graph (silent
 * but allocated) stays alive across repeated open/close cycles. */
export function disconnectTimelineGraph(graph: TimelineGraph): void {
  for (const chain of graph.chains) chain.dispose()
  for (const ch of graph.lanes) disconnectChannel(ch)
  disconnectChannel(graph.master)
}

export interface ScheduledClip {
  laneIndex: number
  buffer: AudioBuffer
  timelineStart: number
  trimStart: number
  trimEnd: number
  /** Linear clip gain, 1 when absent. */
  gain?: number
  /** Fade lengths in seconds; the engine's 15 ms anti-click default when absent. */
  fadeIn?: number
  fadeOut?: number
}

const DEFAULT_FADE = 0.015

/**
 * Writes a clip's level envelope: fade in, hold, fade out.
 *
 * The 15 ms default is the anti-click ramp that was always here; a clip with
 * explicit fades gets exactly those instead, which is what makes a long
 * crossfade or a tape-style fade possible. Both fades are clamped to half the
 * clip so they can never cross and leave the hold negative.
 */
function rampClip(
  param: AudioParam,
  when: number,
  duration: number,
  level: number,
  fadeIn = DEFAULT_FADE,
  fadeOut = DEFAULT_FADE,
): void {
  const inSec = Math.max(0, Math.min(fadeIn, duration / 2))
  const outSec = Math.max(0, Math.min(fadeOut, duration / 2))
  param.setValueAtTime(inSec > 0 ? 0 : level, when)
  if (inSec > 0) param.linearRampToValueAtTime(level, when + inSec)
  if (outSec > 0) {
    param.setValueAtTime(level, Math.max(when + inSec, when + duration - outSec))
    param.linearRampToValueAtTime(0, when + duration)
  }
}

export interface TimelinePlaybackHandle {
  stop(): void
}

/** Schedules every clip that hasn't finished by playFromSec, all at once,
 * via AudioBufferSourceNode.start(when, offset, duration) - clips starting
 * in the future and clips already "in progress" at playFromSec are both
 * handled by the same branch below, the only difference being the `offset`
 * (and `when`) passed to start(). */
export function scheduleTimeline(
  graph: TimelineGraph,
  clips: ScheduledClip[],
  playFromSec: number,
  ctxStartTime: number,
  onEnded: () => void,
): TimelinePlaybackHandle {
  const ctx = graph.ctx as AudioContext
  const sources: AudioBufferSourceNode[] = []
  const fadeGains: GainNode[] = []
  let lastEnd = -Infinity
  let lastSrc: AudioBufferSourceNode | null = null

  for (const clip of clips) {
    const clipDuration = clip.trimEnd - clip.trimStart
    const clipTimelineEnd = clip.timelineStart + clipDuration
    if (clipDuration <= 0 || clipTimelineEnd <= playFromSec) continue // finished or empty

    let when: number
    let offset: number
    let duration: number
    if (clip.timelineStart >= playFromSec) {
      when = ctxStartTime + (clip.timelineStart - playFromSec)
      offset = clip.trimStart
      duration = clipDuration
    } else {
      when = ctxStartTime
      offset = clip.trimStart + (playFromSec - clip.timelineStart)
      duration = clipTimelineEnd - playFromSec
    }
    // Defensive clamp against the actual decoded buffer, mirroring the
    // clamp style already used in mixerEngine's playFrom().
    offset = Math.min(offset, Math.max(0, clip.buffer.duration - 0.001))
    duration = Math.max(0, Math.min(duration, clip.buffer.duration - offset))
    if (duration <= 0) continue

    const src = ctx.createBufferSource()
    src.buffer = clip.buffer

    // Level envelope: explicit fades or the 15 ms anti-click default. A clip
    // that starts mid-way through its fade (after a seek) keeps only the
    // part of the fade that is still ahead of the playhead.
    const fadeGain = ctx.createGain()
    const skipped = Math.max(0, playFromSec - clip.timelineStart)
    const fadeIn = Math.max(0, (clip.fadeIn ?? DEFAULT_FADE) - skipped)
    rampClip(fadeGain.gain, when, duration, Math.max(0, clip.gain ?? 1), fadeIn, clip.fadeOut)

    src.connect(fadeGain)
    fadeGain.connect(graph.laneInputs[clip.laneIndex])
    src.start(when, offset, duration)
    sources.push(src)
    fadeGains.push(fadeGain)

    if (clipTimelineEnd > lastEnd) {
      lastEnd = clipTimelineEnd
      lastSrc = src
    }
  }

  if (lastSrc) lastSrc.onended = () => onEnded()

  return {
    stop() {
      for (const src of sources) {
        src.onended = null
        try {
          // Legal even for a source scheduled to start in the future but
          // that hasn't started yet - cancels it before it ever plays.
          src.stop()
        } catch {
          // already stopped/ended - fine
        }
        src.disconnect()
      }
      for (const g of fadeGains) {
        try {
          g.disconnect()
        } catch {
          // already disconnected - fine
        }
      }
    },
  }
}

/** Offline render for export - same graph-building/settings-applying code
 * path as the live preview, at t=0 (no playhead concept needed for a render
 * that always starts from the beginning). */
export async function renderTimeline(
  clips: ScheduledClip[],
  laneSettings: ChannelSettings[],
  masterSettings: MasterSettings,
  totalDurationSec: number,
  sampleRate: number,
  laneInserts?: (EffectNode[] | undefined)[],
): Promise<AudioBuffer> {
  const ctx = new OfflineAudioContext(2, Math.max(1, Math.ceil(totalDurationSec * sampleRate)), sampleRate)
  const graph = buildTimelineGraph(ctx, laneSettings.length, getReverbImpulse(sampleRate), laneInserts)
  const anySolo = laneSettings.some((s) => s.solo)
  laneSettings.forEach((s, i) => applyLaneSettings(graph, i, s, effectiveLaneGain(s, anySolo)))
  applyMasterSettings(graph, masterSettings)
  for (const clip of clips) {
    const duration = clip.trimEnd - clip.trimStart
    if (duration <= 0) continue
    const src = ctx.createBufferSource()
    src.buffer = clip.buffer
    const fadeGain = ctx.createGain()
    const when = clip.timelineStart
    rampClip(fadeGain.gain, when, duration, Math.max(0, clip.gain ?? 1), clip.fadeIn, clip.fadeOut)
    src.connect(fadeGain)
    fadeGain.connect(graph.laneInputs[clip.laneIndex])
    src.start(when, clip.trimStart, duration)
  }
  return ctx.startRendering()
}
