import { describe, expect, it } from 'vitest'
import { PROJECT_VERSION, migrateProject } from '../projectSchema'
import { evaluateClip } from '../automationModel'
import type { AutomationClip } from '../timelineTypes'

const v1Project = {
  version: 1,
  lanes: [
    {
      id: 'lane-a',
      name: 'Drums',
      clips: [
        { id: 'clip-1', sourceUrl: '/api/tracks/1/audio', sourceLabel: 'Kick', timelineStart: 4, trimStart: 0, trimEnd: 2 },
      ],
      settings: { volume: 0.8, pan: -0.2 },
    },
  ],
  master: { volume: 0.9 },
  pxPerSecond: 60,
  bpm: 128,
  futureFeature: { keep: 'me' },
}

describe('migrateProject', () => {
  it('upgrades a v1 project and keeps its content', () => {
    const project = migrateProject(v1Project)
    expect(project.version).toBe(PROJECT_VERSION)
    expect(project.lanes).toHaveLength(1)
    expect(project.lanes[0].name).toBe('Drums')
    expect(project.lanes[0].clips[0].sourceUrl).toBe('/api/tracks/1/audio')
    expect(project.bpm).toBe(128)
    expect(project.rack).toBeTruthy()
    expect(project.loop).toEqual({ enabled: false, startSec: 0, endSec: 0 })
  })

  it('fills missing channel settings instead of leaving them undefined', () => {
    const project = migrateProject(v1Project)
    const settings = project.lanes[0].settings
    expect(settings.eq).toEqual({ low: 0, mid: 0, high: 0 })
    expect(settings.comp.ratio).toBe(1)
    expect(settings.reverb.mix).toBe(0)
    expect(settings.volume).toBe(0.8)
    expect(settings.pan).toBe(-0.2)
  })

  it('never drops keys it does not understand', () => {
    const project = migrateProject(v1Project) as unknown as Record<string, unknown>
    expect(project.futureFeature).toEqual({ keep: 'me' })
  })

  it('keeps live VST inserts and their state across save and reopen', () => {
    const saved = {
      ...v1Project,
      lanes: [
        {
          ...v1Project.lanes[0],
          vstInserts: [
            { slot: 0, path: 'C:/VST3/Thorus.vst3', name: 'Thorus', state: '08000000cdccccccccccec3f' },
            { slot: 2, path: 'C:/VST3/Gatelab 2.vst3', name: 'Gatelab 2', state: '' },
          ],
        },
      ],
    }
    // The same trip a project makes: JSON on disk, then migration on open.
    const reopened = migrateProject(JSON.parse(JSON.stringify(saved)))
    expect(reopened.lanes[0].vstInserts).toEqual(saved.lanes[0].vstInserts)
  })

  it('keeps a note expression through save and reopen, clamped to 0..1', () => {
    const saved = {
      ...v1Project,
      rack: {
        channels: [
          {
            id: 'ch1',
            notes: [
              { id: 'n1', start: 0, length: 1, key: 60, velocity: 0.8, expression: 0.4 },
              { id: 'n2', start: 2, length: 1, key: 62, velocity: 0.8, expression: 1.7 },
            ],
          },
        ],
      },
    }
    const reopened = migrateProject(JSON.parse(JSON.stringify(saved)))
    expect(reopened.rack?.channels[0].notes?.[0].expression).toBe(0.4)
    expect(reopened.rack?.channels[0].notes?.[1].expression).toBe(1)
  })

  it('drops a live insert entry that has no plugin path', () => {
    const project = migrateProject({
      ...v1Project,
      lanes: [{ ...v1Project.lanes[0], vstInserts: [{ slot: 0, path: '', name: 'gone' }] }],
    })
    expect(project.lanes[0].vstInserts).toEqual([])
  })

  it('does not mutate its input', () => {
    const before = JSON.stringify(v1Project)
    migrateProject(v1Project)
    expect(JSON.stringify(v1Project)).toBe(before)
  })

  it('drops clips with no audio source rather than painting empty boxes', () => {
    const project = migrateProject({
      version: 1,
      lanes: [{ id: 'l', name: 'x', clips: [{ id: 'bad' }, { id: 'ok', sourceUrl: '/a' }], settings: {} }],
    })
    expect(project.lanes[0].clips.map((c) => c.id)).toEqual(['ok'])
  })

  it('accepts garbage without throwing', () => {
    expect(() => migrateProject(null)).not.toThrow()
    expect(migrateProject('nonsense').lanes).toEqual([])
  })

  it('keeps native instrument and live insert state across a save and reopen', () => {
    const stored = {
      version: 2,
      lanes: [{
        id: 'lane-1',
        name: 'Lead',
        clips: [],
        settings: {},
        liveInserts: [
          { id: 'fx-1', kind: 'filter', values: { freq: 800, q: 2, type: 1 } },
        ],
      }],
      master: {},
      rack: {
        channels: [{
          id: 'ch-1',
          name: 'Lead',
          sourceUrl: '/api/tracks/1/audio',
          steps: [],
          settings: {},
          instrument: { kind: 'synth', waveform: 2, cutoff: 2500, release: 0.4 },
        }],
        stepsPerBar: 16,
        bars: 1,
      },
    }
    const reopened = migrateProject(JSON.parse(JSON.stringify(stored)))
    expect(reopened.lanes[0].liveInserts).toEqual(stored.lanes[0].liveInserts)
    expect(reopened.rack!.channels[0].instrument).toEqual(stored.rack.channels[0].instrument)
  })

  it('normalizes automation clips and keeps unknown targets', () => {
    const project = migrateProject({
      version: 1,
      lanes: [],
      automation: [
        {
          id: 'a1',
          target: 'instrument:0:cutoff',
          startSec: -2,
          lengthSec: 0,
          points: [
            { position: 2, value: 1, curve: 'weird' },
            { position: 0.5, value: 0.2, curve: 'step' },
          ],
        },
        { target: 'future:thing', points: [] },
        { points: [] }, // no target: dropped
      ],
    })
    expect(project.automation).toHaveLength(2)
    const first = project.automation![0]
    expect(first.startSec).toBe(0)
    expect(first.lengthSec).toBe(0.05)
    expect(first.points.map((p) => p.position)).toEqual([0.5, 1])
    expect(first.points[1].curve).toBe('linear')
    expect(project.automation![1].target).toBe('future:thing')
  })

  it('reopens automation with the same evaluated curve', () => {
    const clip: AutomationClip = {
      id: 'a1',
      target: 'instrument:0:cutoff',
      startSec: 1,
      lengthSec: 2,
      loop: false,
      enabled: true,
      points: [
        { position: 0, value: 0.2, curve: 'linear' },
        { position: 1, value: 0.9, curve: 'smooth' },
      ],
    }
    const reopened = migrateProject({ version: 2, lanes: [], automation: [clip] })
    const before = evaluateClip(clip, 1.5)
    const after = evaluateClip(reopened.automation![0], 1.5)
    expect(before).not.toBeNull()
    expect(after).toBeCloseTo(before!)
  })
})
