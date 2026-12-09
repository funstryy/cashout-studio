/**
 * The channel rack: a step sequencer over one-shot samples.
 *
 * The timeline answers "what plays at 1:24"; the rack answers "what is the
 * pattern". They are different questions and a DAW needs both - laying a
 * hi-hat out as sixteen dragged clips is not the same work as clicking
 * sixteen squares.
 *
 * Steps are scheduled ahead on the audio clock, for the same reason the
 * metronome is: a timer that fires the hits directly drifts by tens of
 * milliseconds under load, which at a sixteenth-note grid is the difference
 * between a groove and a stumble.
 *
 * The graph is built from the same buildChannel() the mixer uses, so a
 * channel's volume, pan, EQ and reverb behave exactly as they do on a track,
 * and a bounced pattern sounds like what was heard.
 */
import {
  applyChannelSettings,
  buildChannel,
  defaultChannelSettings,
  getReverbImpulse,
} from './mixerEngine'
import type { BuiltChannel, ChannelSettings, MasterSettings } from './mixerEngine'
import { MIDDLE_C, channelMode, channelNotes } from './timelineTypes'
import type { ChannelRack, RackChannel, RackNote, RackPattern } from './timelineTypes'

export const STEPS_PER_BAR_CHOICES = [8, 16, 32] as const
export const BAR_CHOICES = [1, 2, 4] as const

export function defaultRack(): ChannelRack {
  return { channels: [], stepsPerBar: 16, bars: 1 }
}

export const CHANNEL_COLORS = ['#24e1c0', '#38bdf8', '#f0b429', '#34d399', '#f43f5e', '#a78bfa', '#fb923c', '#e879f9']

/**
 * A stable colour per channel name.
 *
 * Deterministic rather than random: a project reopened tomorrow has to look
 * the same, and the channel's colour is part of how you find it in a busy
 * rack. An explicit colour on the channel always wins.
 */
function colorFor(name: string): string {
  let hash = 0
  for (let i = 0; i < name.length; i++) hash = (hash * 31 + name.charCodeAt(i)) >>> 0
  return CHANNEL_COLORS[hash % CHANNEL_COLORS.length]
}

export function newRackChannel(name: string, sourceUrl: string, totalSteps: number): RackChannel {
  return {
    id: crypto.randomUUID(),
    name,
    sourceUrl,
    steps: new Array(totalSteps).fill(false),
    settings: defaultChannelSettings(),
    pitch: 0,
    color: colorFor(name),
    enabled: true,
  }
}

export function rackTotalSteps(rack: ChannelRack): number {
  return Math.max(1, rack.stepsPerBar * rack.bars)
}

/**
 * When a step sounds, in seconds from the top of the pattern.
 *
 * Swing pushes every odd step later, which is what turns a straight grid into
 * a shuffle: the off-beats wait. It is applied here, in the one place both the
 * live scheduler and the offline bounce ask for a step's time, so what is
 * heard and what is rendered cannot drift apart.
 */
export function stepTime(step: number, stepSec: number, swing = 0): number {
  const amount = Math.max(0, Math.min(1, swing))
  return step * stepSec + (step % 2 === 1 ? amount * 0.5 * stepSec : 0)
}

/** One step, in seconds. A bar is four beats, so a 16-step bar is sixteenths. */
export function stepDuration(bpm: number, stepsPerBar: number): number {
  const secondsPerBar = (60 / Math.max(1, bpm)) * 4
  return secondsPerBar / Math.max(1, stepsPerBar)
}

export function rackDuration(rack: ChannelRack, bpm: number): number {
  return rackTotalSteps(rack) * stepDuration(bpm, rack.stepsPerBar)
}

// ─────────────────────────── patterns ───────────────────────────

export const PATTERN_COLORS = ['#24e1c0', '#38bdf8', '#f0b429', '#34d399', '#f43f5e', '#a78bfa', '#fb923c', '#e879f9']

function fitSteps<T>(list: T[] | undefined, total: number, empty: T): T[] {
  const out = new Array<T>(total).fill(empty)
  if (list) for (let i = 0; i < Math.min(total, list.length); i++) out[i] = list[i]
  return out
}

/** Writes the live channel data into the active pattern. */
export function capturePattern(rack: ChannelRack): void {
  const pattern = rack.patterns?.find((p) => p.id === rack.activePatternId)
  if (!pattern) return
  for (const channel of rack.channels) {
    pattern.data[channel.id] = {
      steps: [...channel.steps],
      stepVelocity: channel.stepVelocity ? [...channel.stepVelocity] : undefined,
      notes: channel.notes ? channel.notes.map((note) => ({ ...note })) : undefined,
      mode: channel.mode,
    }
  }
}

/** Loads a pattern into the live channels, resized to the current grid. */
function loadPattern(rack: ChannelRack, pattern: RackPattern): void {
  const total = rackTotalSteps(rack)
  for (const channel of rack.channels) {
    const data = pattern.data[channel.id]
    channel.steps = fitSteps(data?.steps, total, false)
    channel.stepVelocity = data?.stepVelocity ? fitSteps(data.stepVelocity, total, 1) : undefined
    channel.notes = data?.notes ? data.notes.map((note) => ({ ...note })) : []
    channel.mode = data?.mode
  }
}

/**
 * Gives a rack patterns if it has none (old projects, or a brand new rack).
 * Returns the active one. Idempotent.
 */
export function ensurePatterns(rack: ChannelRack): RackPattern {
  if (!rack.patterns) rack.patterns = []
  let active = rack.patterns.find((p) => p.id === rack.activePatternId)
  if (!active) {
    active = { id: crypto.randomUUID(), name: 'Pattern 1', color: PATTERN_COLORS[0], data: {} }
    rack.patterns.push(active)
    rack.activePatternId = active.id
    capturePattern(rack)
  }
  return active
}

/** Switches the live channels to another pattern. Returns the new active one. */
export function activatePattern(rack: ChannelRack, id: string): RackPattern | null {
  const target = rack.patterns?.find((p) => p.id === id)
  if (!target) return null
  capturePattern(rack)
  rack.activePatternId = target.id
  loadPattern(rack, target)
  return target
}

export function addPattern(rack: ChannelRack): RackPattern {
  ensurePatterns(rack)
  capturePattern(rack)
  const count = (rack.patterns?.length ?? 0) + 1
  const pattern: RackPattern = {
    id: crypto.randomUUID(),
    name: `Pattern ${count}`,
    color: PATTERN_COLORS[count % PATTERN_COLORS.length],
    data: {},
  }
  rack.patterns!.push(pattern)
  rack.activePatternId = pattern.id
  // A new pattern starts empty rather than as a copy of the last one - the
  // copy button is right beside it for when that is what you meant.
  loadPattern(rack, pattern)
  return pattern
}

export function duplicatePattern(rack: ChannelRack): RackPattern | null {
  const active = rack.patterns?.find((p) => p.id === rack.activePatternId)
  if (!active) return null
  capturePattern(rack)
  const copy: RackPattern = {
    id: crypto.randomUUID(),
    name: `${active.name} copy`,
    color: active.color,
    data: JSON.parse(JSON.stringify(active.data)),
  }
  rack.patterns!.push(copy)
  rack.activePatternId = copy.id
  loadPattern(rack, copy)
  return copy
}

export function removePattern(rack: ChannelRack, id: string): void {
  if (!rack.patterns || rack.patterns.length <= 1) return // keep one
  const index = rack.patterns.findIndex((p) => p.id === id)
  if (index === -1) return
  const wasActive = rack.activePatternId === id
  rack.patterns.splice(index, 1)
  if (wasActive) {
    const next = rack.patterns[Math.max(0, index - 1)]
    rack.activePatternId = next.id
    loadPattern(rack, next)
  }
}

export function renamePattern(rack: ChannelRack, id: string, name: string): void {
  const pattern = rack.patterns?.find((p) => p.id === id)
  if (pattern) pattern.name = name.trim() || pattern.name
}

export function cyclePatternColor(rack: ChannelRack, id: string): void {
  const pattern = rack.patterns?.find((p) => p.id === id)
  if (!pattern) return
  const index = PATTERN_COLORS.indexOf(pattern.color ?? PATTERN_COLORS[0])
  pattern.color = PATTERN_COLORS[(index + 1) % PATTERN_COLORS.length]
}

/** Steps are stored per channel, so changing the pattern length has to keep
 *  what was already programmed rather than starting everyone over. */
export function resizeChannelSteps(rack: ChannelRack): void {
  const total = rackTotalSteps(rack)
  for (const channel of rack.channels) {
    if (channel.steps.length === total) continue
    const next = new Array<boolean>(total).fill(false)
    for (let i = 0; i < Math.min(total, channel.steps.length); i++) next[i] = channel.steps[i]
    channel.steps = next
    // Accents follow the steps they belong to; dropping them on a resize
    // would silently flatten every programmed accent to full velocity.
    if (channel.stepVelocity) {
      const velocities = new Array<number>(total).fill(1)
      for (let i = 0; i < Math.min(total, channel.stepVelocity.length); i++) velocities[i] = channel.stepVelocity[i]
      channel.stepVelocity = velocities
    }
  }
}

function effectiveGain(settings: ChannelSettings, anySolo: boolean): number {
  if (settings.muted) return 0
  if (anySolo && !settings.solo) return 0
  return settings.volume
}

function playbackRate(channel: RackChannel): number {
  return Math.pow(2, (channel.pitch ?? 0) / 12)
}

/**
 * The rate for one note.
 *
 * Pitch is resampling, not time-stretching: a note an octave up plays at
 * double speed and therefore half the length. That is what a sampler does
 * and what people expect from a drum machine - an 808 pitched up should get
 * shorter and snappier, not stay the same length with a higher tone.
 */
function noteRate(channel: RackChannel, note: RackNote): number {
  const detuneCents = note.detune ?? 0
  return Math.pow(2, ((note.key - MIDDLE_C) + (channel.pitch ?? 0)) / 12 + detuneCents / 1200)
}

/** Every event a channel produces in one pass of the pattern. */
interface ScheduledHit {
  /** Offset from the start of the pattern, in steps. */
  step: number
  rate: number
  gain: number
  /** Stereo position, -1..1. */
  pan: number
  /** Steps, or null to let the sample ring out. A note has a length; a step
   *  does not, which is the practical difference between the two modes. */
  lengthSteps: number | null
}

/**
 * What a channel plays for one pass, from whichever half of it is live.
 *
 * Steps and notes are mutually exclusive on purpose - see RackChannel. This
 * is the single place that decides which, so the live scheduler and the
 * offline render can never disagree about what a pattern contains.
 */
export function channelHits(channel: RackChannel, totalSteps: number): ScheduledHit[] {
  if (channel.enabled === false) return []
  if (channelMode(channel) === 'notes') {
    return channelNotes(channel)
      .filter((note) => note.start < totalSteps && !note.muted)
      .map((note) => ({
        step: note.start,
        rate: noteRate(channel, note),
        gain: Math.max(0, Math.min(1, note.velocity)),
        pan: Math.max(-1, Math.min(1, note.pan ?? 0)),
        lengthSteps: note.length,
      }))
  }
  const hits: ScheduledHit[] = []
  for (let index = 0; index < totalSteps; index++) {
    if (channel.steps[index]) {
      hits.push({
        step: index,
        rate: playbackRate(channel),
        gain: Math.max(0, Math.min(1, channel.stepVelocity?.[index] ?? 1)),
        pan: 0,
        lengthSteps: null,
      })
    }
  }
  return hits
}

/**
 * Connects one hit to its channel input.
 *
 * Velocity and pan each get their own node only when they are not neutral,
 * so a plain one-shot stays a single connection. The nodes are created by
 * the caller's context (live or offline) and are garbage-collected with the
 * source once it ends.
 */
function connectHit(ctx: BaseAudioContext, source: AudioBufferSourceNode, hit: ScheduledHit, input: AudioNode): void {
  let node: AudioNode = source
  if (hit.gain < 0.999) {
    const gain = ctx.createGain()
    gain.gain.value = hit.gain
    node.connect(gain)
    node = gain
  }
  if (hit.pan !== 0) {
    const panner = ctx.createStereoPanner()
    panner.pan.value = hit.pan
    node.connect(panner)
    node = panner
  }
  node.connect(input)
}

interface Graph {
  master: BuiltChannel
  channels: Map<string, BuiltChannel>
}

function buildGraph(
  ctx: BaseAudioContext,
  rack: ChannelRack,
  master: MasterSettings,
  destination: AudioNode,
): Graph {
  const impulse = getReverbImpulse(ctx.sampleRate)
  const masterChannel = buildChannel(ctx, true, impulse)
  masterChannel.output.connect(destination)
  applyChannelSettings(masterChannel, master, master.volume)

  const channels = new Map<string, BuiltChannel>()
  const anySolo = rack.channels.some((c) => c.settings.solo)
  for (const channel of rack.channels) {
    // A switched-off channel is not built at all: no nodes, no oscillator
    // bookkeeping, and nothing for the scheduler to feed. That is what makes
    // the switch a real CPU saving rather than a mute.
    if (channel.enabled === false) continue
    const built = buildChannel(ctx, false, impulse)
    built.output.connect(masterChannel.input)
    applyChannelSettings(built, channel.settings, effectiveGain(channel.settings, anySolo))
    channels.set(channel.id, built)
  }
  return { master: masterChannel, channels }
}

export interface RackHandle {
  stop(): void
}

const MAX_TAIL_SEC = 8
const LOOK_AHEAD_SEC = 0.2
const TICK_MS = 25

/**
 * Plays the pattern on a loop until stopped.
 *
 * `onStep` reports the step being heard, not the step being scheduled - the
 * scheduler runs up to 200 ms ahead, and a playhead that ran that far ahead of
 * the sound would look broken.
 */
export function startRack(options: {
  ctx: AudioContext
  rack: ChannelRack
  master: MasterSettings
  buffers: Map<string, AudioBuffer>
  bpm: number
  onStep?: (step: number) => void
}): RackHandle {
  const { ctx, rack, master, buffers, bpm, onStep } = options
  const graph = buildGraph(ctx, rack, master, ctx.destination)
  const total = rackTotalSteps(rack)
  const stepSec = stepDuration(bpm, rack.stepsPerBar)

  const startedAt = ctx.currentTime + 0.05
  let nextStep = 0
  const live: AudioBufferSourceNode[] = []

  const timer = window.setInterval(() => {
    // Settings are re-applied every tick so moving a fader or hitting mute
    // takes effect while the pattern is running, without rebuilding the graph.
    const anySolo = rack.channels.some((c) => c.settings.solo)
    for (const channel of rack.channels) {
      const built = graph.channels.get(channel.id)
      if (built) applyChannelSettings(built, channel.settings, effectiveGain(channel.settings, anySolo))
    }
    applyChannelSettings(graph.master, master, master.volume)

    const horizon = ctx.currentTime + LOOK_AHEAD_SEC
    while (startedAt + stepTime(nextStep, stepSec, rack.swing) < horizon) {
      const at = startedAt + stepTime(nextStep, stepSec, rack.swing)
      const index = nextStep % total
      for (const channel of rack.channels) {
        const built = graph.channels.get(channel.id)
        const buffer = buffers.get(channel.sourceUrl)
        if (!built || !buffer) continue
        // Hits are recomputed per step rather than cached, so a note drawn
        // while the pattern is looping is heard on the next pass instead of
        // after a restart.
        for (const hit of channelHits(channel, total)) {
          if (Math.floor(hit.step) !== index) continue
          const source = ctx.createBufferSource()
          source.buffer = buffer
          source.playbackRate.value = hit.rate
          // Velocity and pan ride their own nodes so they scale the note
          // without touching the channel fader the user set.
          connectHit(ctx, source, hit, built.input)
          // Fractional starts are what a nudged note is made of.
          source.start(at + (hit.step - index) * stepSec)
          if (hit.lengthSteps != null) {
            // A held note is cut at its end, with a short release so the
            // stop is not a click.
            const endsAt = at + (hit.step - index + hit.lengthSteps) * stepSec
            source.stop(endsAt + 0.02)
          }
          live.push(source)
          source.onended = () => {
            const index = live.indexOf(source)
            if (index !== -1) live.splice(index, 1)
            source.disconnect()
          }
        }
      }
      nextStep += 1
    }

    if (onStep) {
      const elapsed = ctx.currentTime - startedAt
      if (elapsed >= 0) {
        const inLoop = elapsed % (total * stepSec)
        let sounding = 0
        for (let step = 0; step < total; step++) {
          if (stepTime(step, stepSec, rack.swing) <= inLoop) sounding = step
          else break
        }
        onStep(sounding)
      }
    }
  }, TICK_MS)

  return {
    stop() {
      window.clearInterval(timer)
      for (const source of live.slice()) {
        source.onended = null
        try {
          source.stop()
        } catch {
          // already finished - fine
        }
        source.disconnect()
      }
      live.length = 0
      graph.master.output.disconnect()
      for (const built of graph.channels.values()) built.output.disconnect()
    },
  }
}

/**
 * Renders the pattern offline, through the same graph, for bouncing onto the
 * timeline.
 *
 * A tail is rendered past the end of the pattern so a crash or an 808 that
 * outlasts the last step is not chopped off. The caller trims the clip to the
 * pattern length, which keeps it tiling seamlessly while leaving the tail
 * reachable by dragging the clip's edge.
 */
export async function renderRack(options: {
  rack: ChannelRack
  master: MasterSettings
  buffers: Map<string, AudioBuffer>
  bpm: number
  repeats: number
  sampleRate: number
}): Promise<{ buffer: AudioBuffer; patternSec: number }> {
  const { rack, master, buffers, bpm, repeats, sampleRate } = options
  const total = rackTotalSteps(rack)
  const stepSec = stepDuration(bpm, rack.stepsPerBar)
  const patternSec = total * stepSec * Math.max(1, repeats)

  let tail = 0
  for (const channel of rack.channels) {
    const buffer = buffers.get(channel.sourceUrl)
    if (!buffer) continue
    // The slowest hit is the longest one: a note pitched down an octave
    // plays at half speed and rings for twice as long.
    const slowest = channelHits(channel, total).reduce(
      (min, hit) => Math.min(min, hit.rate),
      playbackRate(channel),
    )
    tail = Math.max(tail, buffer.duration / Math.max(0.05, slowest))
  }
  // Capped, because a channel is not always a one-shot. Rack a whole song as
  // a sample and an untrimmed tail would render the entire song past the end
  // of a two-second pattern; eight seconds covers any 808 or crash worth
  // keeping and nothing worth waiting for.
  tail = Math.min(tail, MAX_TAIL_SEC)

  const length = Math.ceil((patternSec + tail) * sampleRate)
  const ctx = new OfflineAudioContext(2, Math.max(1, length), sampleRate)
  const graph = buildGraph(ctx, rack, master, ctx.destination)

  // The same channelHits() the live scheduler uses, so a bounce cannot
  // disagree with what was heard.
  for (let pass = 0; pass < Math.max(1, repeats); pass++) {
    const passStart = pass * total * stepSec
    for (const channel of rack.channels) {
      const built = graph.channels.get(channel.id)
      const buffer = buffers.get(channel.sourceUrl)
      if (!built || !buffer) continue
      for (const hit of channelHits(channel, total)) {
        const source = ctx.createBufferSource()
        source.buffer = buffer
        source.playbackRate.value = hit.rate
        connectHit(ctx, source, hit, built.input)
        const at = passStart + stepTime(hit.step, stepSec, rack.swing)
        source.start(at)
        if (hit.lengthSteps != null) source.stop(at + hit.lengthSteps * stepSec + 0.02)
      }
    }
  }

  return { buffer: await ctx.startRendering(), patternSec }
}
