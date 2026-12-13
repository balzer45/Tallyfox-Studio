/*
 * Tallyfox-only variables (all start with tf_), from the state Tallyfox pushes.
 */
import type { CompanionVariableDefinitions } from '@companion-module/base'
import type VMixInstance from '../index.js'
import { TallyfoxLink } from './link.js'

export type TallyfoxVariablesSchema = Partial<Record<`tf_${string}`, string | number>>

export const tallyfoxDefinitions = (instance: VMixInstance): CompanionVariableDefinitions => {
  const d: CompanionVariableDefinitions = {}
  const s = instance.tallyfox.state
  if (!instance.config.tallyfoxState) return d
  d['tf_connected'] = { name: "Tallyfox: following Tallyfox's state (true/false)" }
  if (!s) return d
  d['tf_project'] = { name: 'Tallyfox: project name' }
  d['tf_version'] = { name: 'Tallyfox: version' }
  d['tf_record_target'] = { name: 'Tallyfox: what the Record button records' }
  d['tf_multicorder_inputs'] = { name: 'Tallyfox: inputs the MultiCorder records on their own' }
  d['tf_headphones'] = { name: 'Tallyfox: what the headphones hear' }
  for (const t of s.triggers) {
    d[`tf_trigger_${t.n}_name`] = { name: `Tallyfox: trigger ${t.n} name` }
    d[`tf_trigger_${t.n}_enabled`] = { name: `Tallyfox: trigger ${t.n} enabled (true/false)` }
  }
  for (let ch = 1; ch <= s.overlays.length; ch++) {
    d[`tf_overlay_${ch}_name`] = { name: `Tallyfox: overlay ${ch}, input on it` }
    d[`tf_overlay_${ch}_last_name`] = { name: `Tallyfox: overlay ${ch}, input a press brings back` }
    d[`tf_overlay_${ch}_position`] = { name: `Tallyfox: overlay ${ch} position` }
  }
  for (const i of s.inputs) {
    d[`tf_input_${i.n}_air`] = { name: `Tallyfox: input ${i.n} (${i.title}) on air as (Program, Overlay, Layer)` }
    if (i.score) {
      for (const k of ['team1', 'team2', 'score1', 'score2', 'period', 'clock']) d[`tf_score_${i.n}_${k}`] = { name: `Tallyfox: scoreboard ${i.n} (${i.title}) ${k}` }
    }
    if (i.jingles) {
      d[`tf_jingle_${i.n}_playing`] = { name: `Tallyfox: jingle pad ${i.n} (${i.title}) playing now` }
      i.jingles.pads.forEach((_p, k) => (d[`tf_jingle_${i.n}_pad_${k + 1}`] = { name: `Tallyfox: jingle pad ${i.n}, pad ${k + 1} name` }))
    }
    if (i.replay) {
      d[`tf_replay_${i.n}_status`] = { name: `Tallyfox: replay ${i.n} (${i.title}) status` }
      d[`tf_replay_${i.n}_speed`] = { name: `Tallyfox: replay ${i.n} speed (%)` }
      d[`tf_replay_${i.n}_length`] = { name: `Tallyfox: replay ${i.n} length (s)` }
    }
    if (i.call) {
      d[`tf_call_${i.n}_guest`] = { name: `Tallyfox: call ${i.n} (${i.title}) guest` }
      d[`tf_call_${i.n}_status`] = { name: `Tallyfox: call ${i.n} return feed` }
    }
    if (i.list) {
      d[`tf_list_${i.n}_current`] = { name: `Tallyfox: list ${i.n} (${i.title}) clip playing` }
    }
  }
  return d
}

export const tallyfoxValues = (instance: VMixInstance): Record<string, string | number> => {
  const v: Record<string, string | number> = {}
  const tf = instance.tallyfox
  const s = tf.state
  if (!instance.config.tallyfoxState) return v
  v['tf_connected'] = String(tf.connected)
  if (!s) return v
  const title = (n: number): string => (n > 0 ? (s.inputs[n - 1]?.title ?? '') : '')
  v['tf_project'] = s.project
  v['tf_version'] = s.version
  v['tf_record_target'] = s.recordOutput
  v['tf_multicorder_inputs'] = s.multiCorderInputs.map(title).join(', ')
  v['tf_headphones'] = s.headphones?.hearing ?? ''
  for (const t of s.triggers) {
    v[`tf_trigger_${t.n}_name`] = t.name
    v[`tf_trigger_${t.n}_enabled`] = String(t.enabled)
  }
  s.overlays.forEach((n, k) => {
    v[`tf_overlay_${k + 1}_name`] = title(n)
    v[`tf_overlay_${k + 1}_last_name`] = title(s.overlayInfo?.[k]?.last ?? 0)
    v[`tf_overlay_${k + 1}_position`] = s.overlayInfo?.[k]?.pos ?? ''
  })
  for (const i of s.inputs) {
    v[`tf_input_${i.n}_air`] = TallyfoxLink.airText(i.air)
    if (i.score) {
      v[`tf_score_${i.n}_team1`] = i.score.team1
      v[`tf_score_${i.n}_team2`] = i.score.team2
      v[`tf_score_${i.n}_score1`] = i.score.score1
      v[`tf_score_${i.n}_score2`] = i.score.score2
      v[`tf_score_${i.n}_period`] = i.score.period ?? ''
      v[`tf_score_${i.n}_clock`] = i.score.clock ?? ''
    }
    if (i.jingles) {
      v[`tf_jingle_${i.n}_playing`] = i.jingles.playing >= 0 ? (i.jingles.pads[i.jingles.playing] ?? '') : ''
      i.jingles.pads.forEach((p, k) => (v[`tf_jingle_${i.n}_pad_${k + 1}`] = p))
    }
    if (i.replay) {
      v[`tf_replay_${i.n}_status`] = i.replay.status
      v[`tf_replay_${i.n}_speed`] = i.replay.speed
      v[`tf_replay_${i.n}_length`] = i.replay.len
    }
    if (i.call) {
      v[`tf_call_${i.n}_guest`] = i.call.guest
      v[`tf_call_${i.n}_status`] = i.call.status
    }
    if (i.list) {
      v[`tf_list_${i.n}_current`] = i.list.items[i.list.current]?.name ?? ''
    }
  }
  return v
}
