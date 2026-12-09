/**
 * Automation editing model.
 *
 * Pure helpers for the automation editor and the same interpolation rules the
 * native engine uses (engine/src/automation.h), so a curve drawn here sounds
 * like the curve that is rendered.
 */
import type { AutomationClip, AutomationPoint, TimelineProject } from './timelineTypes'

export interface AutomationTarget {
  /** The stable target string stored in the project. */
  id: string
  label: string
  group: string
}

const clamp01 = (value: number): number => Math.max(0, Math.min(1, value))

/**
 * Every parameter the project can currently automate.
 *
 * Built from the actual project objects: rack instruments that exist, mixer
 * tracks that exist, inserts that are loaded. Nothing is offered that the
 * engine cannot address.
 */
export function buildAutomationTargets(project: TimelineProject): AutomationTarget[] {
  const targets: AutomationTarget[] = []
  const rack = project.rack
  for (const [index, channel] of (rack?.channels ?? []).entries()) {
    targets.push({ id: `instrument:${index}:cutoff`, label: `${channel.name} · Cutoff`, group: 'Instruments' })
    targets.push({ id: `instrument:${index}:resonance`, label: `${channel.name} · Resonance`, group: 'Instruments' })
    targets.push({ id: `instrument:${index}:gain`, label: `${channel.name} · Level`, group: 'Instruments' })
  }
  for (const [index, lane] of project.lanes.entries()) {
    targets.push({ id: `mixer:${index}:volume`, label: `${lane.name} · Volume`, group: 'Mixer' })
    targets.push({ id: `mixer:${index}:pan`, label: `${lane.name} · Pan`, group: 'Mixer' })
    for (const [slot, insert] of (lane.liveInserts ?? []).entries()) {
      targets.push({
        id: `insert-bypass:${index}:${slot}`,
        label: `${lane.name} · ${insert.kind} bypass`,
        group: 'Inserts',
      })
    }
  }
  return targets
}

export function createAutomationClip(target: string, startSec: number, lengthSec = 4): AutomationClip {
  return {
    id: crypto.randomUUID(),
    target,
    startSec: Math.max(0, startSec),
    lengthSec: Math.max(0.25, lengthSec),
    loop: false,
    enabled: true,
    points: [
      { position: 0, value: 0.5, curve: 'linear' },
      { position: 1, value: 0.5, curve: 'linear' },
    ],
  }
}

export function sortPoints(points: AutomationPoint[]): AutomationPoint[] {
  return [...points].sort((a, b) => a.position - b.position)
}

export function interpolate(from: number, to: number, t: number, curve: AutomationPoint['curve']): number {
  const x = clamp01(t)
  if (curve === 'step') return from
  if (curve === 'smooth') return from + (to - from) * (x * x * (3 - 2 * x))
  return from + (to - from) * x
}

/** The clip's value at an absolute project time, or null outside it. */
export function evaluateClip(clip: AutomationClip, seconds: number): number | null {
  if (!clip.enabled || clip.points.length === 0 || clip.lengthSec <= 0) return null
  let local = seconds - clip.startSec
  if (local < 0) return null
  if (clip.loop) {
    local = ((local % clip.lengthSec) + clip.lengthSec) % clip.lengthSec
  } else if (local > clip.lengthSec) {
    return null
  }
  const points = sortPoints(clip.points)
  const t = local / clip.lengthSec
  if (t <= points[0].position) return points[0].value
  for (let i = 0; i + 1 < points.length; i++) {
    const a = points[i]
    const b = points[i + 1]
    if (t <= b.position) {
      const span = b.position - a.position
      return interpolate(a.value, b.value, span > 0 ? (t - a.position) / span : 1, a.curve)
    }
  }
  return points[points.length - 1].value
}

/** Adds a point and keeps the list ordered. Mutates the clip, like an editor. */
export function addPoint(clip: AutomationClip, position: number, value: number, curve: AutomationPoint['curve'] = 'linear'): void {
  clip.points = sortPoints([...clip.points, { position: clamp01(position), value: clamp01(value), curve }])
}

/** Removes a point, never going below the two a curve needs. */
export function removePoint(clip: AutomationClip, index: number): void {
  if (clip.points.length <= 2) return
  clip.points.splice(index, 1)
}

export function movePoint(clip: AutomationClip, index: number, position: number, value: number): void {
  const point = clip.points[index]
  if (!point) return
  point.position = clamp01(position)
  point.value = clamp01(value)
  clip.points = sortPoints(clip.points)
}

/** Moves a clip on the timeline; it can never start before zero. */
export function moveClip(clip: AutomationClip, startSec: number): void {
  clip.startSec = Math.max(0, startSec)
}

/** Resizes a clip; it keeps at least a quarter second so it stays grabbable. */
export function resizeClip(clip: AutomationClip, lengthSec: number): void {
  clip.lengthSec = Math.max(0.25, lengthSec)
}

/**
 * A clip's points as a polyline in a unit box (0..1 x, 0..1 y with y up),
 * sampled from the same evaluator the engine mirrors.
 */
export function curvePolyline(clip: AutomationClip, samples = 32): string {
  const view: AutomationClip = { ...clip, enabled: true, loop: false }
  const points: string[] = []
  for (let i = 0; i <= samples; i++) {
    const t = i / samples
    const value = evaluateClip(view, clip.startSec + t * clip.lengthSec) ?? 0
    points.push(`${t.toFixed(4)},${(1 - value).toFixed(4)}`)
  }
  return points.join(' ')
}
