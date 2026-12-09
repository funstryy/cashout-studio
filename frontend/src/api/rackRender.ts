import { apiJson } from './http'
import type { AutomationClip, ChannelRack, TimelineLane } from '../audio/timelineTypes'

export interface RackRenderResult {
  id: number
  title: string
  audio_url: string
  seconds: number
  channels: number
  notes: number
  steps: number
  missingSamples: string[]
  approximated: string[]
}

/**
 * Renders the rack through Cashout's native engine (offline, no audio device)
 * and returns the library track it produced.
 */
export function renderRackNative(payload: {
  rack: ChannelRack
  lanes?: TimelineLane[]
  automation?: AutomationClip[]
  bpm: number
  repeats: number
  title: string
}): Promise<RackRenderResult> {
  return apiJson<RackRenderResult>('/api/engine/rack/render', payload)
}
