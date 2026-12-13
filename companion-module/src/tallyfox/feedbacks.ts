/*
 * Tallyfox-only feedbacks, from the state Tallyfox pushes (see link.ts).
 */
import type { CompanionFeedbackDefinitions, CompanionFeedbackSchema } from '@companion-module/base'
import type VMixInstance from '../index.js'
import { AIR_LAYER, AIR_OVERLAY, AIR_PROGRAM } from './link.js'
import { inputChoices, recordTargets, triggerChoices } from './actions.js'

export type TallyfoxFeedbacksSchema = {
  tfOnAir: CompanionFeedbackSchema<{ input: string; way: string }>
  tfTriggerEnabled: CompanionFeedbackSchema<{ trigger: string }>
  tfMultiCorderInput: CompanionFeedbackSchema<{ input: string; now: boolean }>
  tfRecordTarget: CompanionFeedbackSchema<{ target: string }>
  tfJinglePlaying: CompanionFeedbackSchema<{ input: string; pad: string }>
  tfOverlayChannel: CompanionFeedbackSchema<{ overlay: string; input: string }>
  tfReplayOn: CompanionFeedbackSchema<{ input: string }>
  tfHeadphonesInput: CompanionFeedbackSchema<{ input: string }>
  tfOutput: CompanionFeedbackSchema<{ output: string; state: string }>
  tfCallConnected: CompanionFeedbackSchema<{ input: string }>
  tfConnected: CompanionFeedbackSchema<Record<string, never>>
}

/** every Tallyfox feedback id, to re-check them when the state changes */
export const tallyfoxFeedbackIds = [
  'tfOnAir',
  'tfTriggerEnabled',
  'tfMultiCorderInput',
  'tfRecordTarget',
  'tfJinglePlaying',
  'tfOverlayChannel',
  'tfReplayOn',
  'tfHeadphonesInput',
  'tfOutput',
  'tfCallConnected',
  'tfConnected',
] as const

export const getTallyfoxFeedbacks = (instance: VMixInstance): CompanionFeedbackDefinitions<TallyfoxFeedbacksSchema> => {
  const tf = instance.tallyfox
  const input = (label = 'Input') => ({
    type: 'dropdown' as const,
    label,
    id: 'input' as const,
    default: inputChoices(instance)[0]?.id ?? '',
    choices: inputChoices(instance),
    allowCustom: true,
    tooltip: 'Pick an input, or type its number or name',
  })

  return {
    tfOnAir: {
      type: 'boolean',
      name: 'Tallyfox - Input on air (Program input / overlay / layer)',
      description: 'Tells apart the three ways an input can be on air: as the Program input, on an overlay channel, or as a layer',
      defaultStyle: { color: 0xffffff, bgcolor: 0xcc0000 },
      options: [
        input(),
        {
          type: 'dropdown',
          label: 'On air as',
          id: 'way',
          default: 'any',
          choices: [
            { id: 'any', label: 'Any way' },
            { id: 'program', label: 'The Program input' },
            { id: 'overlay', label: 'On an overlay channel' },
            { id: 'layer', label: 'A layer (of Program or of an overlay)' },
            { id: 'notProgram', label: 'On air, but not as the Program input' },
            { id: 'off', label: 'Not on air at all' },
          ],
        },
      ],
      callback: (fb) => {
        const i = tf.input(fb.options.input)
        if (!i) return false
        const air = i.air ?? (i.tally === 1 ? AIR_PROGRAM : 0)
        switch (fb.options.way) {
          case 'program':
            return (air & AIR_PROGRAM) !== 0
          case 'overlay':
            return (air & AIR_OVERLAY) !== 0
          case 'layer':
            return (air & AIR_LAYER) !== 0
          case 'notProgram':
            return air !== 0 && (air & AIR_PROGRAM) === 0
          case 'off':
            return air === 0
          default:
            return air !== 0
        }
      },
    },

    tfTriggerEnabled: {
      type: 'boolean',
      name: 'Tallyfox - Trigger enabled',
      description: 'The trigger is turned on',
      defaultStyle: { color: 0xffffff, bgcolor: 0x006400 },
      options: [
        {
          type: 'dropdown',
          label: 'Trigger',
          id: 'trigger',
          default: triggerChoices(instance)[0]?.id ?? '',
          choices: triggerChoices(instance),
          allowCustom: true,
        },
      ],
      callback: (fb) => tf.trigger(fb.options.trigger)?.enabled === true,
    },

    tfMultiCorderInput: {
      type: 'boolean',
      name: 'Tallyfox - MultiCorder records this input',
      description: 'The input is ticked for its own MultiCorder recording (optionally: and the MultiCorder is running)',
      defaultStyle: { color: 0xffffff, bgcolor: 0xcc0000 },
      options: [input(), { type: 'checkbox', label: 'Only while recording', id: 'now', default: false }],
      callback: (fb) => {
        const i = tf.input(fb.options.input)
        const s = tf.state
        if (!i || !s) return false
        return s.multiCorderInputs.includes(i.n) && (!fb.options.now || s.multiCorder)
      },
    },

    tfRecordTarget: {
      type: 'boolean',
      name: 'Tallyfox - Record button records…',
      description: 'What the Record button is set to record',
      defaultStyle: { color: 0x000000, bgcolor: 0xffcc00 },
      options: [{ type: 'dropdown', label: 'Records', id: 'target', default: 'Program', choices: recordTargets, allowCustom: true }],
      callback: (fb) => {
        const feed = tf.state?.recordFeed ?? ''
        const want = String(fb.options.target).trim()
        /* a feed (Program, Clean…), OBS, or an input by key, number or name */
        if (feed === want.toLowerCase()) return true
        const i = /^(program|clean|preview|multiview|overlays|obs)$/i.test(want) ? undefined : tf.input(want)
        return !!i && feed === `input:${i.key}`
      },
    },

    tfJinglePlaying: {
      type: 'boolean',
      name: 'Tallyfox - Jingle playing',
      description: 'A jingle pad is playing (any pad, or the one given by number or name)',
      defaultStyle: { color: 0x000000, bgcolor: 0x00cc66 },
      options: [input('Jingle pad input'), { type: 'textinput', label: 'Pad (empty = any)', id: 'pad', default: '', useVariables: true }],
      callback: (fb) => {
        const j = tf.input(fb.options.input)?.jingles
        if (!j || j.playing < 0) return false
        const pad = String(fb.options.pad ?? '').trim()
        if (pad === '') return true
        const n = Number(pad)
        if (Number.isInteger(n) && n > 0) return j.playing === n - 1
        return (j.pads[j.playing] ?? '').toLowerCase() === pad.toLowerCase()
      },
    },

    tfOverlayChannel: {
      type: 'boolean',
      name: 'Tallyfox - Overlay channel in use',
      description: 'Something (or the input given) is on the overlay channel',
      defaultStyle: { color: 0xffffff, bgcolor: 0xd06000 },
      options: [
        { type: 'dropdown', label: 'Overlay channel', id: 'overlay', default: '1', choices: [1, 2, 3, 4, 5, 6, 7, 8].map((n) => ({ id: String(n), label: `Overlay ${n}` })) },
        { ...input('Input (empty = any)'), default: '' },
      ],
      callback: (fb) => {
        const on = tf.state?.overlays[Number(fb.options.overlay) - 1] ?? 0
        if (!on) return false
        if (String(fb.options.input ?? '').trim() === '') return true
        return tf.input(fb.options.input)?.n === on
      },
    },

    tfReplayOn: {
      type: 'boolean',
      name: 'Tallyfox - Instant replay ready',
      description: "The replay input's buffer is recording, so a replay can be shown",
      defaultStyle: { color: 0xffffff, bgcolor: 0x006400 },
      options: [input('Replay input')],
      callback: (fb) => tf.input(fb.options.input)?.replay?.on === true,
    },

    tfHeadphonesInput: {
      type: 'boolean',
      name: 'Tallyfox - Headphones on this input',
      description: 'The headphones are listening to the input',
      defaultStyle: { color: 0x000000, bgcolor: 0xffcc00 },
      options: [input()],
      callback: (fb) => tf.input(fb.options.input)?.audio?.solo === true,
    },

    tfOutput: {
      type: 'boolean',
      name: 'Tallyfox - External output running',
      description: 'An external output (by name) is running, or recording',
      defaultStyle: { color: 0xffffff, bgcolor: 0xcc0000 },
      options: [
        {
          type: 'dropdown',
          label: 'Output',
          id: 'output',
          default: tf.state?.outputs[0]?.name ?? '',
          choices: (tf.state?.outputs ?? []).map((o) => ({ id: o.name, label: `${o.n}  ${o.name}` })),
          allowCustom: true,
        },
        {
          type: 'dropdown',
          label: 'State',
          id: 'state',
          default: 'active',
          choices: [
            { id: 'active', label: 'Running' },
            { id: 'recording', label: 'Recording' },
          ],
        },
      ],
      callback: (fb) => {
        const want = String(fb.options.output).trim().toLowerCase()
        const n = Number(want)
        const o = tf.state?.outputs.find((x) => x.name.toLowerCase() === want || x.n === n)
        return !!o && (fb.options.state === 'recording' ? o.recording : o.active)
      },
    },

    tfCallConnected: {
      type: 'boolean',
      name: 'Tallyfox - Call: return feed connected',
      description: "A call or phone input's return feed to the guest is connected",
      defaultStyle: { color: 0xffffff, bgcolor: 0x006400 },
      options: [input('Call input')],
      callback: (fb) => tf.input(fb.options.input)?.call?.status === 'Connected',
    },

    tfConnected: {
      type: 'boolean',
      name: "Tallyfox - Following Tallyfox's state",
      description: 'The Web API connection is up (the Tallyfox feedbacks and variables are live)',
      defaultStyle: { color: 0xffffff, bgcolor: 0x006400 },
      options: [],
      callback: () => tf.connected,
    },
  }
}
