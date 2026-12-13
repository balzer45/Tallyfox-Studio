/*
 * Tallyfox presets: ready-made buttons built from the project Tallyfox has open
 * (its triggers, inputs, scoreboards, jingle pads, cameras…). They are rebuilt when
 * those change.
 */
import type { CompanionPresetDefinitions, CompanionPresetGroup, CompanionPresetSection } from '@companion-module/base'
import type VMixInstance from '../index.js'
import type { VMixInstanceTypes } from '../utils.js'
import { recordTargets } from './actions.js'

type Defs = CompanionPresetDefinitions<VMixInstanceTypes>
type Group = CompanionPresetGroup<VMixInstanceTypes>

const WHITE = 0xffffff
const BLACK = 0x000000
const RED = 0xcc0000
const GREEN = 0x009900
const ORANGE = 0xd06000
const AMBER = 0xb08000
const GREY = 0x333333

const button = (text: string, down: any[], up: any[] = [], feedbacks: any[] = [], size = '14', bgcolor = BLACK): any => ({
  name: text.replace(/\$\([^)]*\)/g, '…').replace(/\\n/g, ' '),
  type: 'simple',
  style: { text, size, color: WHITE, bgcolor },
  steps: [{ down, up }],
  feedbacks,
})
const act = (actionId: string, options: Record<string, unknown>) => ({ actionId, options })
const fb = (feedbackId: string, options: Record<string, unknown>, style: Record<string, unknown>) => ({ feedbackId, options, style })

export const getTallyfoxPresets = (instance: VMixInstance): { definitions: Defs; structure: CompanionPresetSection<VMixInstanceTypes>[] } => {
  const s = instance.tallyfox.state
  const defs: Defs = {}
  const groups: Group[] = []
  if (!instance.config.tallyfoxState || !s) return { definitions: defs, structure: [] }
  const v = (name: string) => `$(${instance.label}:${name})`
  const group = (id: string, name: string, description: string, ids: string[]) => {
    if (ids.length) groups.push({ id: `tf_${id}`, type: 'simple', name, description, presets: ids })
  }

  /* on-air tally: one button per input, coloured by how it's on air */
  {
    const ids: string[] = []
    for (const i of s.inputs) {
      const id = `tf_air_${i.key}`
      defs[id] = button(
        `${i.title}`,
        [act('tfFunction', { function: 'PreviewInput', input: i.key, value: '', duration: '' })],
        [],
        [
          fb('inputPreview', { input: i.key, mix: 1, fg: WHITE, bg: GREEN, tally: '' }, {}),
          fb('tfOnAir', { input: i.key, way: 'layer' }, { bgcolor: AMBER, color: WHITE }),
          fb('tfOnAir', { input: i.key, way: 'overlay' }, { bgcolor: ORANGE, color: WHITE }),
          fb('tfOnAir', { input: i.key, way: 'program' }, { bgcolor: RED, color: WHITE }),
        ],
      )
      ids.push(id)
    }
    group('air', 'On-air tally', 'Press: preview. Red = the Program input, orange = on an overlay, amber = a layer, green = preview', ids)
  }

  /* triggers */
  {
    const ids: string[] = []
    for (const t of s.triggers) {
      const id = `tf_trigger_${t.n}`
      defs[id] = button(
        `⚡ ${t.name}`,
        [act('tfTrigger', { mode: 'fire', trigger: t.name, input: '' })],
        [],
        [fb('tfTriggerEnabled', { trigger: t.name }, { bgcolor: 0x003a00 }), fb('tfTriggerEnabled', { trigger: t.name }, { color: 0x777777 })],
        '14',
      )
      /* the second feedback greys the text when the trigger is off */
      ;(defs[id] as any).feedbacks[1].isInverted = true
      ids.push(id)
      const tid = `tf_trigger_${t.n}_toggle`
      const toggle = button(
        `${t.name}\\n${v(`tf_trigger_${t.n}_enabled`)}`,
        [act('tfTrigger', { mode: 'toggle', trigger: t.name, input: '' })],
        [],
        [fb('tfTriggerEnabled', { trigger: t.name }, { bgcolor: GREEN })],
      )
      toggle.name = `${t.name}: enable / disable`
      defs[tid] = toggle
      ids.push(tid)
    }
    group('triggers', 'Triggers', 'Run each trigger (green when enabled), or turn it on and off', ids)
  }

  /* MultiCorder: inputs on their own */
  {
    const ids: string[] = []
    for (const i of s.inputs) {
      const id = `tf_iso_${i.key}`
      defs[id] = button(
        `ISO\\n${i.title}`,
        [act('tfMultiCorderInput', { input: i.key, mode: 'toggle' })],
        [],
        [fb('tfMultiCorderInput', { input: i.key, now: false }, { bgcolor: 0x660000 }), fb('tfMultiCorderInput', { input: i.key, now: true }, { bgcolor: RED })],
      )
      ids.push(id)
    }
    group('iso', 'MultiCorder inputs', 'Record an input on its own (its picture and isolated audio). Dark red = ticked, red = recording', ids)
  }

  /* Record button target */
  {
    const ids: string[] = []
    for (const t of recordTargets) {
      const id = `tf_rec_${t.id}`
      defs[id] = button(`REC\\n${t.id}`, [act('tfRecordTarget', { target: t.id })], [], [fb('tfRecordTarget', { target: t.id }, { bgcolor: AMBER })])
      ids.push(id)
    }
    group('rec', 'Record button: what it records', 'Choose what the Record button records', ids)
  }

  /* overlay channels: Tallyfox positions */
  {
    const ids: string[] = []
    for (let ch = 1; ch <= s.overlays.length; ch++) {
      for (const pos of ['Fullscreen', 'PIP']) {
        const id = `tf_ovpos_${ch}_${pos}`
        defs[id] = button(
          `OV${ch}\\n${pos}`,
          [act('tfOverlayPlace', { overlay: String(ch), mode: 'position', position: pos, effect: 'Fade', duration: 500 })],
          [],
          [fb('tfOverlayChannel', { overlay: String(ch), input: '' }, { bgcolor: ORANGE })],
        )
        ids.push(id)
      }
    }
    group('ovpos', 'Overlay channels: fullscreen / PIP', 'Place an overlay channel (orange while something is on it)', ids)
  }

  /* per-input kinds */
  for (const i of s.inputs) {
    if (i.score) {
      const ids: string[] = []
      const score = (team: 1 | 2) => v(`tf_score_${i.n}_score${team}`)
      const name = (team: 1 | 2) => v(`tf_score_${i.n}_team${team}`)
      const add = (team: 1 | 2, pts: number, id: string, label: string) => {
        defs[id] = button(label, [act('tfScoreboard', { input: i.key, mode: 'add', team: String(team), value: String(pts) })], [], [], '14')
        ids.push(id)
      }
      defs[`tf_sb_${i.key}_show`] = button(`${name(1)} ${score(1)}\\n${name(2)} ${score(2)}\\n${v(`tf_score_${i.n}_period`)}`, [], [], [], '14', GREY)
      ids.push(`tf_sb_${i.key}_show`)
      add(1, 1, `tf_sb_${i.key}_h1`, `${name(1)}\\n+1`)
      add(1, -1, `tf_sb_${i.key}_hm`, `${name(1)}\\n−1`)
      add(2, 1, `tf_sb_${i.key}_a1`, `${name(2)}\\n+1`)
      add(2, -1, `tf_sb_${i.key}_am`, `${name(2)}\\n−1`)
      defs[`tf_sb_${i.key}_next`] = button(`NEXT\\nPERIOD`, [act('tfScoreboard', { input: i.key, mode: 'next', team: '1', value: '' })])
      defs[`tf_sb_${i.key}_reset`] = button(`RESET`, [act('tfScoreboard', { input: i.key, mode: 'reset', team: '1', value: '' })])
      ids.push(`tf_sb_${i.key}_next`, `tf_sb_${i.key}_reset`)
      group(`sb_${i.key}`, `Scoreboard: ${i.title}`, 'Scores and periods', ids)
    }
    if (i.jingles) {
      const ids: string[] = []
      i.jingles.pads.forEach((p, k) => {
        if (!p) return
        const id = `tf_jingle_${i.key}_${k + 1}`
        defs[id] = button(
          p,
          [act('tfJingle', { mode: 'play', input: i.key, pad: String(k + 1) })],
          [],
          [fb('tfJinglePlaying', { input: i.key, pad: String(k + 1) }, { bgcolor: GREEN })],
        )
        ids.push(id)
      })
      defs[`tf_jingle_${i.key}_stop`] = button('STOP', [act('tfJingle', { mode: 'stop', input: i.key, pad: '' })], [], [], '18', 0x550000)
      ids.push(`tf_jingle_${i.key}_stop`)
      group(`jingle_${i.key}`, `Jingles: ${i.title}`, 'Each pad (green while it plays); press a playing pad to stop it', ids)
    }
    if (i.ptz) {
      const ids: string[] = []
      const dirs: [string, string][] = [
        ['UpLeft', '↖'],
        ['Up', '↑'],
        ['UpRight', '↗'],
        ['Left', '←'],
        ['Right', '→'],
        ['DownLeft', '↙'],
        ['Down', '↓'],
        ['DownRight', '↘'],
      ]
      for (const [d, arrow] of dirs) {
        const id = `tf_ptz_${i.key}_${d}`
        defs[id] = button(
          arrow,
          [act('tfPTZ', { input: i.key, command: `Move${d}`, speed: 0.5, preset: 1 })],
          [act('tfPTZ', { input: i.key, command: 'MoveStop', speed: 0.5, preset: 1 })],
          [],
          '30',
        )
        ids.push(id)
      }
      defs[`tf_ptz_${i.key}_home`] = button('HOME', [act('tfPTZ', { input: i.key, command: 'Home', speed: 0.5, preset: 1 })])
      defs[`tf_ptz_${i.key}_zin`] = button(
        'ZOOM\\nIN',
        [act('tfPTZ', { input: i.key, command: 'ZoomIn', speed: 0.5, preset: 1 })],
        [act('tfPTZ', { input: i.key, command: 'ZoomStop', speed: 0.5, preset: 1 })],
      )
      defs[`tf_ptz_${i.key}_zout`] = button(
        'ZOOM\\nOUT',
        [act('tfPTZ', { input: i.key, command: 'ZoomOut', speed: 0.5, preset: 1 })],
        [act('tfPTZ', { input: i.key, command: 'ZoomStop', speed: 0.5, preset: 1 })],
      )
      ids.push(`tf_ptz_${i.key}_home`, `tf_ptz_${i.key}_zin`, `tf_ptz_${i.key}_zout`)
      for (let p = 1; p <= 4; p++) {
        defs[`tf_ptz_${i.key}_p${p}`] = button(`PRESET\\n${p}`, [act('tfPTZ', { input: i.key, command: 'RecallPreset', speed: 0.5, preset: p })])
        ids.push(`tf_ptz_${i.key}_p${p}`)
      }
      group(`ptz_${i.key}`, `PTZ: ${i.title}`, 'Hold an arrow or zoom button to move; presets 1-4', ids)
    }
    if (i.replay) {
      const ids: string[] = []
      defs[`tf_replay_${i.key}_go`] = button(
        'REPLAY',
        [act('tfReplay', { input: i.key, mode: 'replay', value: '' })],
        [],
        [fb('tfReplayOn', { input: i.key }, { bgcolor: 0x003a00 })],
        '18',
      )
      defs[`tf_replay_${i.key}_again`] = button('AGAIN', [act('tfReplay', { input: i.key, mode: 'again', value: '' })])
      ids.push(`tf_replay_${i.key}_go`, `tf_replay_${i.key}_again`)
      for (const sp of [25, 50, 100]) {
        defs[`tf_replay_${i.key}_s${sp}`] = button(`${sp}%`, [act('tfReplay', { input: i.key, mode: 'speed', value: String(sp) })])
        ids.push(`tf_replay_${i.key}_s${sp}`)
      }
      group(`replay_${i.key}`, `Replay: ${i.title}`, 'Instant replay', ids)
    }
  }

  /* any function, as a starting point */
  defs['tf_any'] = button('Tallyfox\\nfunction', [act('tfFunction', { function: 'Cut', input: '', value: '', duration: '' })], [], [], '14', GREY)
  defs['tf_link'] = button('Tallyfox\\nstate', [], [], [fb('tfConnected', {}, { bgcolor: GREEN })], '14', 0x550000)
  group('general', 'General', 'Run any Tallyfox function; a button that shows whether Tallyfox is being followed', ['tf_any', 'tf_link'])

  return {
    definitions: defs,
    structure: [{ id: 'tallyfox', name: 'Tallyfox', description: 'Tallyfox Studio features beyond the vMix API', definitions: groups }],
  }
}
