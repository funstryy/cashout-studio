// @vitest-environment jsdom
/**
 * Component-level checks for the design system and the migrated DAW surfaces.
 *
 * The TypeScript build proves the templates compile, but not that a key emits
 * the event the workspace listens for, or that the piano roll draws a note
 * where the channel says it is. These mount the real components.
 */
import { describe, expect, it } from 'vitest'
import { mount } from '@vue/test-utils'
import { createI18n } from 'vue-i18n'
import DawButton from '../components/shared/daw/DawButton.vue'
import DawSelect from '../components/shared/daw/DawSelect.vue'
import DawToggle from '../components/shared/daw/DawToggle.vue'
import TransportBar from '../components/editor/TransportBar.vue'
import ChannelStrip from '../components/shared/ChannelStrip.vue'
import PianoRoll from '../components/editor/PianoRoll.vue'
import ProjectSettingsDialog from '../components/editor/ProjectSettingsDialog.vue'
import { defaultChannelSettings, defaultMasterSettings } from '../audio/mixerEngine'
import type { RackChannel } from '../audio/timelineTypes'

function i18n() {
  return createI18n({
    legacy: false,
    locale: 'en',
    messages: {
      en: {
        editor: {
          play: 'Play', stop: 'Stop', record: 'Record', click: 'Click', loop: 'Loop',
          undo: 'Undo', redo: 'Redo',
        },
        common: { reset: 'Reset', save: 'Save' },
      },
    },
    missingWarn: false,
    fallbackWarn: false,
  })
}

const global = { plugins: [i18n()] }

const transportProps = {
  playing: false,
  recording: false,
  armed: false,
  positionSec: 0,
  totalSec: 10,
  bpm: 120,
  loopEnabled: false,
  metronome: false,
  dirty: false,
  saving: false,
  projectName: 'Song',
  canUndo: false,
  canRedo: false,
  collabLive: false,
  collabPeers: 0,
}

function rackChannel(overrides: Partial<RackChannel> = {}): RackChannel {
  return {
    id: 'c1',
    name: 'Lead',
    color: '#24e1c0',
    steps: Array.from({ length: 16 }, () => false),
    settings: defaultChannelSettings(),
    notes: [],
    mode: 'notes',
    ...overrides,
  } as unknown as RackChannel
}

describe('design system primitives', () => {
  it('DawButton renders its slot and emits click', async () => {
    const wrapper = mount(DawButton, { slots: { default: 'Hit' } })
    expect(wrapper.text()).toBe('Hit')
    await wrapper.trigger('click')
    expect(wrapper.emitted('click')).toHaveLength(1)
  })

  it('DawButton lights its cap when active', () => {
    const wrapper = mount(DawButton, { props: { active: true }, slots: { default: 'On' } })
    expect(wrapper.classes()).toContain('key-on')
  })

  it('DawSelect renders every option and emits the chosen value', async () => {
    const wrapper = mount(DawSelect, {
      props: {
        modelValue: 'a',
        options: [{ value: 'a', label: 'Alpha' }, { value: 'b', label: 'Beta' }],
      },
    })
    expect(wrapper.findAll('option')).toHaveLength(2)
    await wrapper.get('select').setValue('b')
    expect(wrapper.emitted('update:modelValue')?.[0]).toEqual(['b'])
  })

  it('DawToggle emits the flipped state', async () => {
    const wrapper = mount(DawToggle, { props: { modelValue: false, label: 'MON' } })
    await wrapper.trigger('click')
    expect(wrapper.emitted('update:modelValue')?.[0]).toEqual([true])
  })
})

describe('TransportBar', () => {
  it('routes the transport keys to their events', async () => {
    const wrapper = mount(TransportBar, { props: transportProps, global })
    await wrapper.get('[title="Play"]').trigger('click')
    await wrapper.get('[title="Stop"]').trigger('click')
    await wrapper.get('[title="Record"]').trigger('click')
    expect(wrapper.emitted('play')).toHaveLength(1)
    expect(wrapper.emitted('stop')).toHaveLength(1)
    expect(wrapper.emitted('record')).toHaveLength(1)
  })

  it('turns the play key into pause while playing', async () => {
    const wrapper = mount(TransportBar, { props: { ...transportProps, playing: true }, global })
    await wrapper.get('[title="Play"]').trigger('click')
    expect(wrapper.emitted('pause')).toHaveLength(1)
    expect(wrapper.emitted('play')).toBeUndefined()
  })
})

describe('ChannelStrip', () => {
  it('emits a patched channel when mute is pressed', async () => {
    const wrapper = mount(ChannelStrip, {
      props: { modelValue: defaultChannelSettings(), label: 'Track 1', showPanMuteSolo: true },
      global,
    })
    const mute = wrapper.findAll('button').find((button) => button.text() === 'M')
    expect(mute).toBeTruthy()
    await mute!.trigger('click')
    const first = wrapper.emitted('update:modelValue')?.[0]?.[0] as { muted: boolean }
    expect(first.muted).toBe(true)
  })

  it('emits reset from the header key', async () => {
    const wrapper = mount(ChannelStrip, {
      props: { modelValue: defaultChannelSettings(), label: 'Track 1' },
      global,
    })
    const reset = wrapper.findAll('button').find((button) => button.text() === 'Reset')
    await reset!.trigger('click')
    expect(wrapper.emitted('reset')).toHaveLength(1)
  })
})

describe('ProjectSettingsDialog', () => {
  const base = {
    name: 'Song',
    bpm: 120,
    loop: { enabled: false, startSec: 0, endSec: 8 },
    master: defaultMasterSettings(),
    zoom: 40,
    trackCount: 2,
    schemaVersion: 2,
  }

  // DawDialog teleports to the body; the stub keeps the content in the
  // wrapper so it can be queried.
  const mountDialog = () =>
    mount(ProjectSettingsDialog, { props: base, global: { ...global, stubs: { teleport: true } } })

  it('emits a renamed project', async () => {
    const wrapper = mountDialog()
    await wrapper.get('input[type="text"]').setValue('New name')
    expect(wrapper.emitted('update:name')?.[0]).toEqual(['New name'])
  })

  it('emits the loop region when it is enabled', async () => {
    const wrapper = mountDialog()
    const toggle = wrapper.findAll('button').find((button) => button.text().includes('Off'))
    await toggle!.trigger('click')
    expect(wrapper.emitted('update:loop')?.[0]?.[0]).toMatchObject({ enabled: true, endSec: 8 })
  })

  it('emits the master volume from its fader', async () => {
    const wrapper = mountDialog()
    await wrapper.findAll('input[type="range"]')[0].setValue('0.5')
    const emitted = wrapper.emitted('update:master')?.[0]?.[0] as { volume: number }
    expect(emitted.volume).toBeCloseTo(0.5)
  })

  it('emits the timeline zoom', async () => {
    const wrapper = mountDialog()
    await wrapper.findAll('input[type="range"]')[1].setValue('80')
    expect(wrapper.emitted('update:zoom')?.[0]).toEqual([80])
  })
})

describe('PianoRoll', () => {
  it('draws a channel note on its key row', () => {
    const channel = rackChannel({
      notes: [{ id: 'n1', start: 0, length: 2, key: 60, velocity: 0.8 }],
    })
    const wrapper = mount(PianoRoll, {
      props: { channel, totalSteps: 16, stepsPerBar: 16, playhead: null },
      global,
    })
    const note = wrapper.find('[title^="C4"]')
    expect(note.exists()).toBe(true)
    expect(note.attributes('style')).toContain('left: 0px')
  })

  it('offers the expression lane', async () => {
    const channel = rackChannel({
      notes: [{ id: 'n1', start: 0, length: 1, key: 60, velocity: 0.8 }],
    })
    const wrapper = mount(PianoRoll, {
      props: { channel, totalSteps: 16, stepsPerBar: 16, playhead: null },
      global,
    })
    const button = wrapper.findAll('button').find((b) => b.text() === 'pianoRoll.expressionLane')
    expect(button).toBeTruthy()
    await button!.trigger('click')
    expect(button!.classes()).toContain('key-on')
  })

  it('creates a note when the grid is clicked with the draw tool', async () => {
    const channel = rackChannel()
    const wrapper = mount(PianoRoll, {
      props: { channel, totalSteps: 16, stepsPerBar: 16, playhead: null },
      global,
    })
    await wrapper.get('.pr-grid').trigger('pointerdown', { button: 0, clientX: 10, clientY: 10 })
    expect(channel.notes).toHaveLength(1)
  })
})
