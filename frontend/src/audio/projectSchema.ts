/**
 * The project schema and its migrations.
 *
 * A Cashout project is JSON stored in the library, and it has to keep
 * opening across releases. Rather than a `version: 1` field nobody reads,
 * every loaded project goes through here: the version decides which
 * migrations run, and the result is a project with every field the DAW reads
 * present and sane.
 *
 * Two rules:
 *   1. Never drop what we do not understand. Unknown keys are carried
 *      through, because a newer build's project opened by an older one
 *      should lose the newer features, not the user's data.
 *   2. Never mutate the input. A failed load must leave the object on disk
 *      - and the one in memory - exactly as it was.
 */
import { defaultRack } from './channelRack'
import { defaultMasterSettings, withChannelDefaults } from './mixerEngine'
import type { ChannelSettings, MasterSettings } from './mixerEngine'
import type { Clip, LoopRegion, TimelineLane, TimelineProject, AutomationClip, AutomationPoint, VstInsertRef } from './timelineTypes'

/** Bumped whenever the shape changes. v2 added the normalized rack, tempo,
 *  loop, markers and automation collections. */
export const PROJECT_VERSION = 2

export const DEFAULT_PX_PER_SECOND = 40
export const DEFAULT_BPM = 100

type Raw = Record<string, unknown>

function asRecord(value: unknown): Raw {
  return value && typeof value === 'object' && !Array.isArray(value) ? (value as Raw) : {}
}

function asNumber(value: unknown, fallback: number): number {
  const n = Number(value)
  return Number.isFinite(n) ? n : fallback
}

function normalizeClip(raw: unknown, index: number): Clip | null {
  const clip = asRecord(raw)
  const sourceUrl = typeof clip.sourceUrl === 'string' ? clip.sourceUrl : ''
  if (!sourceUrl) return null
  const trimStart = Math.max(0, asNumber(clip.trimStart, 0))
  const trimEnd = Math.max(trimStart, asNumber(clip.trimEnd, trimStart))
  return {
    ...(clip as Partial<Clip>),
    id: typeof clip.id === 'string' && clip.id ? clip.id : `clip-${index}`,
    sourceUrl,
    sourceLabel: typeof clip.sourceLabel === 'string' ? clip.sourceLabel : sourceUrl,
    timelineStart: Math.max(0, asNumber(clip.timelineStart, 0)),
    trimStart,
    trimEnd,
    gain: clip.gain == null ? undefined : Math.max(0, asNumber(clip.gain, 1)),
    muted: clip.muted === true,
    fadeIn: clip.fadeIn == null ? undefined : Math.max(0, asNumber(clip.fadeIn, 0)),
    fadeOut: clip.fadeOut == null ? undefined : Math.max(0, asNumber(clip.fadeOut, 0)),
  }
}

const CURVES = new Set(['step', 'linear', 'smooth'])

/**
 * Normalizes an automation clip without judging its target: an unknown target
 * is kept (and the native render reports it) rather than dropped, because
 * losing a user's automation silently is worse than a clip that does nothing
 * until the plugin or parameter comes back.
 */
function normalizeAutomation(raw: unknown, index: number): AutomationClip | null {
  const clip = asRecord(raw)
  const target = typeof clip.target === 'string' ? clip.target.trim() : ''
  if (!target) return null
  const points: AutomationPoint[] = Array.isArray(clip.points)
    ? clip.points
        .map((entry) => {
          const point = asRecord(entry)
          const curve = String(point.curve)
          return {
            position: Math.max(0, Math.min(1, asNumber(point.position, 0))),
            value: asNumber(point.value, 0),
            curve: (CURVES.has(curve) ? curve : 'linear') as AutomationPoint['curve'],
          }
        })
        .sort((a, b) => a.position - b.position)
    : []
  return {
    ...(clip as Partial<AutomationClip>),
    id: typeof clip.id === 'string' && clip.id ? clip.id : `auto-${index}`,
    target,
    startSec: Math.max(0, asNumber(clip.startSec, 0)),
    lengthSec: Math.max(0.05, asNumber(clip.lengthSec, 1)),
    loop: clip.loop !== false,
    enabled: clip.enabled !== false,
    points,
  }
}

function normalizeVstInsert(raw: unknown, index: number): VstInsertRef | null {
  const ref = asRecord(raw)
  const path = typeof ref.path === 'string' ? ref.path : ''
  if (!path) return null
  return {
    slot: Math.max(0, Math.floor(asNumber(ref.slot, index))),
    path,
    name: typeof ref.name === 'string' ? ref.name : path,
    state: typeof ref.state === 'string' ? ref.state : '',
  }
}

function normalizeLane(raw: unknown, index: number): TimelineLane {
  const lane = asRecord(raw)
  const clips = Array.isArray(lane.clips)
    ? lane.clips.map(normalizeClip).filter((clip): clip is Clip => clip !== null)
    : []
  const vstInserts = Array.isArray(lane.vstInserts)
    ? lane.vstInserts
        .map((entry, i) => normalizeVstInsert(entry, i))
        .filter((ref): ref is VstInsertRef => ref !== null)
    : undefined
  return {
    ...(lane as Partial<TimelineLane>),
    id: typeof lane.id === 'string' && lane.id ? lane.id : `lane-${index}`,
    name: typeof lane.name === 'string' ? lane.name : `Track ${index + 1}`,
    clips,
    settings: withChannelDefaults(lane.settings as Partial<ChannelSettings> | undefined),
    vstInserts,
  }
}

/**
 * The rack, with its notes' optional values brought into range. New fields on
 * a note (expression) are kept, never dropped, and never left out of range.
 */
function normalizeRack(raw: unknown): TimelineProject['rack'] {
  if (!raw) return defaultRack()
  const rack = raw as NonNullable<TimelineProject['rack']>
  return {
    ...rack,
    channels: (rack.channels ?? []).map((channel) => ({
      ...channel,
      notes: channel.notes?.map((note) => (
        note.expression == null
          ? note
          : { ...note, expression: Math.max(0, Math.min(1, asNumber(note.expression, 0.5))) }
      )),
    })),
  }
}

/**
 * Migrates any stored project to the current schema.
 *
 * Accepts unknown input on purpose: it is also fed collaborator documents and
 * backups, which are exactly where a half-written object comes from.
 */
export function migrateProject(raw: unknown): TimelineProject {
  const source = asRecord(raw)
  const version = Math.max(1, Math.floor(asNumber(source.version, 1)))

  // v1 -> v2: the fields that used to be optional become guaranteed, and each
  // lane is normalized. v1 data is otherwise untouched.
  const lanes = Array.isArray(source.lanes) ? source.lanes.map(normalizeLane) : []
  const master = { ...defaultMasterSettings(), ...asRecord(source.master) } as MasterSettings

  const project: TimelineProject = {
    ...(source as Partial<TimelineProject>),
    version: PROJECT_VERSION,
    lanes,
    master,
    pxPerSecond: Math.max(5, Math.min(400, asNumber(source.pxPerSecond, DEFAULT_PX_PER_SECOND))),
    bpm: Math.max(20, Math.min(300, asNumber(source.bpm, DEFAULT_BPM))),
    loop: {
      enabled: false,
      startSec: 0,
      endSec: 0,
      ...asRecord(source.loop),
    } as LoopRegion,
    rack: normalizeRack(source.rack),
    automation: Array.isArray(source.automation)
      ? source.automation
          .map(normalizeAutomation)
          .filter((clip): clip is AutomationClip => clip !== null)
      : [],
  }

  if (version < PROJECT_VERSION) {
    project.markers = Array.isArray(source.markers) ? (source.markers as never[]) : []
  }

  return project
}
