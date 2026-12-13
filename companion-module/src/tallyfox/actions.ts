/*
 * Tallyfox-only actions. Everything goes through the same TCP connection as the vMix
 * actions ("FUNCTION Name Input=…&Value=…"), so they work whatever the Web API does;
 * the Web API only fills the drop-downs (inputs, triggers, functions…).
 */
import type { CompanionActionDefinitions, CompanionActionSchema, DropdownChoice } from '@companion-module/base'
import type VMixInstance from '../index.js'
import type { TfInput } from './link.js'

type Opt = string | number | boolean | undefined

export type TallyfoxActionsSchema = {
  tfTrigger: CompanionActionSchema<{ mode: string; trigger: string; input: string }, void>
  tfFunction: CompanionActionSchema<{ function: string; input: string; value: string; duration: string }, void>
  tfMultiCorderInput: CompanionActionSchema<{ input: string; mode: string }, void>
  tfRecordTarget: CompanionActionSchema<{ target: string }, void>
  tfJingle: CompanionActionSchema<{ mode: string; input: string; pad: string }, void>
  tfScoreboard: CompanionActionSchema<{ input: string; mode: string; team: string; value: string }, void>
  tfPTZ: CompanionActionSchema<{ input: string; command: string; speed: number; preset: number }, void>
  tfOverlayPlace: CompanionActionSchema<{ overlay: string; mode: string; position: string; effect: string; duration: number }, void>
  tfReplay: CompanionActionSchema<{ input: string; mode: string; value: string }, void>
  tfHeadphones: CompanionActionSchema<{ mode: string; input: string; bus: string }, void>
  tfLayer: CompanionActionSchema<{ input: string; layer: number; mode: string }, void>
  tfListItem: CompanionActionSchema<{ input: string; item: number; mode: string }, void>
}

/** "FUNCTION Name Input=…&Value=…" on the TCP API */
export const tfSend = async (instance: VMixInstance, name: string, params: Record<string, Opt> = {}): Promise<void> => {
  const query = Object.entries(params)
    .filter(([, v]) => v !== undefined && v !== '')
    .map(([k, v]) => `${k}=${encodeURIComponent(String(v))}`)
    .join('&')
  return instance.tcp.sendCommand(`FUNCTION ${name}${query ? ' ' + query : ''}`)
}

/** inputs for a drop-down: stored by key (survives renumbering), number or name typed also work */
export const inputChoices = (instance: VMixInstance, only?: (i: TfInput) => boolean): DropdownChoice[] =>
  (instance.tallyfox.state?.inputs ?? []).filter((i) => !only || only(i)).map((i) => ({ id: i.key, label: `${i.n}  ${i.title}` }))

const firstInput = (instance: VMixInstance, only?: (i: TfInput) => boolean): string => (instance.tallyfox.state?.inputs ?? []).find((i) => !only || only(i))?.key ?? ''

export const triggerChoices = (instance: VMixInstance): DropdownChoice[] => (instance.tallyfox.state?.triggers ?? []).map((t) => ({ id: t.name, label: `${t.n}  ${t.name}` }))

export const recordTargets: DropdownChoice[] = [
  { id: 'Program', label: 'Program' },
  { id: 'Clean', label: 'Clean (Program without overlays)' },
  { id: 'Preview', label: 'Preview' },
  { id: 'Multiview', label: 'Multiview' },
  { id: 'Overlays', label: 'Overlays only' },
  { id: 'OBS', label: "OBS's own recording" },
]

const overlayChoices: DropdownChoice[] = [1, 2, 3, 4, 5, 6, 7, 8].map((n) => ({ id: String(n), label: `Overlay ${n}` }))

const inputOption = (instance: VMixInstance, label = 'Input', only?: (i: TfInput) => boolean) => ({
  type: 'dropdown' as const,
  label,
  id: 'input' as const,
  default: firstInput(instance, only),
  choices: inputChoices(instance, only),
  allowCustom: true,
  tooltip: 'Pick an input, or type its number or name',
})

export const getTallyfoxActions = (instance: VMixInstance): CompanionActionDefinitions<TallyfoxActionsSchema> => {
  const fns = instance.tallyfox.functions
  const functionChoices: DropdownChoice[] = fns.map((f) => ({
    id: f.name,
    label: `${f.section}${f.group !== f.section ? ' › ' + f.group : ''} › ${f.name}`,
  }))
  const pipChoices: DropdownChoice[] = [
    { id: 'Fullscreen', label: 'Fullscreen' },
    { id: 'PIP', label: 'Picture-in-picture (last box used)' },
    ...(instance.tallyfox.state?.pipBoxes ?? []).map(([id, name]) => ({ id, label: name })),
  ]
  const effectChoices: DropdownChoice[] = (instance.tallyfox.state?.effects ?? []).map(([id, name]) => ({ id, label: name }))

  return {
    tfTrigger: {
      name: 'Tallyfox - Trigger',
      description: 'Run a trigger, or turn it on or off',
      options: [
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'fire',
          choices: [
            { id: 'fire', label: 'Run it now' },
            { id: 'on', label: 'Enable' },
            { id: 'off', label: 'Disable' },
            { id: 'toggle', label: 'Enable / disable' },
          ],
        },
        {
          type: 'dropdown',
          label: 'Trigger',
          id: 'trigger',
          default: triggerChoices(instance)[0]?.id ?? '',
          choices: triggerChoices(instance),
          allowCustom: true,
          tooltip: 'Pick a trigger, or type its name or number',
        },
        {
          type: 'textinput',
          label: 'Input passed on as $trigger (optional)',
          id: 'input',
          default: '',
          isVisibleExpression: `$(options:mode) === 'fire'`,
          useVariables: true,
        },
      ],
      callback: async (action) => {
        const fn = { fire: 'FireTrigger', on: 'TriggerOn', off: 'TriggerOff', toggle: 'TriggerToggle' }[action.options.mode] ?? 'FireTrigger'
        return tfSend(instance, fn, { Value: action.options.trigger, Input: action.options.mode === 'fire' ? action.options.input : undefined })
      },
    },

    tfFunction: {
      name: 'Tallyfox - Run any Tallyfox function',
      description: 'Every function Tallyfox has (the list comes from Tallyfox, grouped as in its own picker)',
      options: [
        {
          type: 'dropdown',
          label: 'Function',
          id: 'function',
          default: 'Cut',
          choices: functionChoices.length ? functionChoices : [{ id: 'Cut', label: 'Cut' }],
          allowCustom: true,
          tooltip: 'Type to search. See Tallyfox: Help > Function Reference, or http://<tallyfox>:8088/functions',
        },
        { type: 'textinput', label: 'Input', id: 'input', default: '', useVariables: true },
        { type: 'textinput', label: 'Value', id: 'value', default: '', useVariables: true },
        { type: 'textinput', label: 'Duration (ms)', id: 'duration', default: '', useVariables: true },
      ],
      callback: async (action) =>
        tfSend(instance, String(action.options.function).trim(), {
          Input: action.options.input,
          Value: action.options.value,
          Duration: action.options.duration,
        }),
    },

    tfMultiCorderInput: {
      name: 'Tallyfox - MultiCorder: record an input on its own',
      description: "The input's own picture and isolated audio, as its own file. Starts at once if the MultiCorder is running",
      options: [
        inputOption(instance),
        {
          type: 'dropdown',
          label: 'Record it',
          id: 'mode',
          default: 'toggle',
          choices: [
            { id: 'toggle', label: 'Toggle' },
            { id: 'on', label: 'On' },
            { id: 'off', label: 'Off' },
          ],
        },
      ],
      callback: async (action) => tfSend(instance, 'SetMultiCorderInput', { Input: action.options.input, Value: action.options.mode }),
    },

    tfRecordTarget: {
      name: 'Tallyfox - Record button: what it records',
      description: 'Program, Clean, Preview, Multiview, Overlays, an input, or OBS',
      options: [
        {
          type: 'dropdown',
          label: 'Record',
          id: 'target',
          default: 'Program',
          choices: [...recordTargets, ...inputChoices(instance).map((c) => ({ id: c.id, label: `Input ${c.label}` }))],
          allowCustom: true,
        },
      ],
      callback: async (action) => tfSend(instance, 'SetRecordOutput', { Value: action.options.target }),
    },

    tfJingle: {
      name: 'Tallyfox - Jingle pad',
      description: 'Play a pad (pressing a playing pad again stops it) or stop the jingle playing',
      options: [
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'play',
          choices: [
            { id: 'play', label: 'Play pad' },
            { id: 'stop', label: 'Stop' },
          ],
        },
        inputOption(instance, 'Jingle pad input', (i) => !!i.jingles),
        { type: 'textinput', label: 'Pad (number or name)', id: 'pad', default: '1', useVariables: true, isVisibleExpression: `$(options:mode) === 'play'` },
      ],
      callback: async (action) =>
        action.options.mode === 'stop'
          ? tfSend(instance, 'StopJingles', { Input: action.options.input })
          : tfSend(instance, 'PlayJingle', { Input: action.options.input, Value: action.options.pad }),
    },

    tfScoreboard: {
      name: 'Tallyfox - Scoreboard',
      description: 'Scores, team names and periods of a scoreboard input',
      options: [
        inputOption(instance, 'Scoreboard', (i) => !!i.score),
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'add',
          choices: [
            { id: 'add', label: 'Add points (negative takes away)' },
            { id: 'set', label: 'Set score' },
            { id: 'team', label: 'Set team name' },
            { id: 'next', label: 'Next period' },
            { id: 'prev', label: 'Previous period' },
            { id: 'period', label: 'Set period text' },
            { id: 'reset', label: 'Reset (scores 0, first period, clock)' },
          ],
        },
        {
          type: 'dropdown',
          label: 'Team',
          id: 'team',
          default: '1',
          choices: [
            { id: '1', label: 'Home (1)' },
            { id: '2', label: 'Away (2)' },
          ],
          isVisibleExpression: `['add','set','team'].includes($(options:mode))`,
        },
        {
          type: 'textinput',
          label: 'Value',
          id: 'value',
          default: '1',
          useVariables: true,
          isVisibleExpression: `['add','set','team','period'].includes($(options:mode))`,
        },
      ],
      callback: async (action) => {
        const { input, mode, team, value } = action.options
        switch (mode) {
          case 'add':
            return tfSend(instance, 'ScoreAdd', { Input: input, Value: `${team},${value || 1}` })
          case 'set':
            return tfSend(instance, 'SetScore', { Input: input, Value: `${team},${value || 0}` })
          case 'team':
            return tfSend(instance, 'SetTeamName', { Input: input, Value: `${team},${value}` })
          case 'next':
            return tfSend(instance, 'NextPeriod', { Input: input })
          case 'prev':
            return tfSend(instance, 'NextPeriod', { Input: input, Value: -1 })
          case 'period':
            return tfSend(instance, 'SetPeriod', { Input: input, Value: value })
          default:
            return tfSend(instance, 'ResetScoreboard', { Input: input })
        }
      },
    },

    tfPTZ: {
      name: 'Tallyfox - PTZ camera',
      description: 'Move, zoom and focus run until the matching Stop (use Stop on the button release); presets and home',
      options: [
        inputOption(instance, 'Camera input', (i) => !!i.ptz),
        {
          type: 'dropdown',
          label: 'Command',
          id: 'command',
          default: 'MoveUp',
          choices: [
            ...['Up', 'Down', 'Left', 'Right', 'UpLeft', 'UpRight', 'DownLeft', 'DownRight'].map((d) => ({
              id: `Move${d}`,
              label: `Move ${d.replace(/([a-z])([A-Z])/, '$1 ').toLowerCase()}`,
            })),
            { id: 'MoveStop', label: 'Stop moving' },
            { id: 'ZoomIn', label: 'Zoom in' },
            { id: 'ZoomOut', label: 'Zoom out' },
            { id: 'ZoomStop', label: 'Stop zooming' },
            { id: 'FocusNear', label: 'Focus nearer' },
            { id: 'FocusFar', label: 'Focus further' },
            { id: 'FocusStop', label: 'Stop focusing' },
            { id: 'FocusAuto', label: 'Auto focus' },
            { id: 'FocusManual', label: 'Manual focus' },
            { id: 'Home', label: 'Home' },
            { id: 'RecallPreset', label: 'Go to preset' },
            { id: 'StorePreset', label: 'Save preset' },
          ],
        },
        {
          type: 'number',
          label: 'Speed (0-1)',
          id: 'speed',
          default: 0.5,
          min: 0,
          max: 1,
          step: 0.05,
          isVisibleExpression: `['MoveUp','MoveDown','MoveLeft','MoveRight','MoveUpLeft','MoveUpRight','MoveDownLeft','MoveDownRight','ZoomIn','ZoomOut','FocusNear','FocusFar'].includes($(options:command))`,
        },
        {
          type: 'number',
          label: 'Preset',
          id: 'preset',
          default: 1,
          min: 0,
          max: 255,
          isVisibleExpression: `['RecallPreset','StorePreset'].includes($(options:command))`,
        },
      ],
      callback: async (action) => {
        const c = action.options.command
        const value = c.endsWith('Preset') ? action.options.preset : /Stop|Auto|Manual|Home/.test(c) ? undefined : action.options.speed
        return tfSend(instance, `PTZ${c}`, { Input: action.options.input, Value: value })
      },
    },

    tfOverlayPlace: {
      name: 'Tallyfox - Overlay channel: position or effect',
      description: "Where an overlay channel's picture sits (fullscreen, a PIP box) or how it comes in",
      options: [
        { type: 'dropdown', label: 'Overlay channel', id: 'overlay', default: '1', choices: overlayChoices },
        {
          type: 'dropdown',
          label: 'Set',
          id: 'mode',
          default: 'position',
          choices: [
            { id: 'position', label: 'Position' },
            { id: 'effect', label: 'Effect' },
          ],
        },
        {
          type: 'dropdown',
          label: 'Position',
          id: 'position',
          default: 'Fullscreen',
          choices: pipChoices,
          allowCustom: true,
          tooltip: 'Or x,y,w,h in percent',
          isVisibleExpression: `$(options:mode) === 'position'`,
        },
        {
          type: 'dropdown',
          label: 'Effect',
          id: 'effect',
          default: effectChoices[0]?.id ?? 'Fade',
          choices: effectChoices.length ? effectChoices : [{ id: 'Fade', label: 'Fade' }],
          allowCustom: true,
          isVisibleExpression: `$(options:mode) === 'effect'`,
        },
        { type: 'number', label: 'Duration (ms)', id: 'duration', default: 500, min: 0, max: 10000, isVisibleExpression: `$(options:mode) === 'effect'` },
      ],
      callback: async (action) => {
        const ch = action.options.overlay
        if (action.options.mode === 'effect') return tfSend(instance, `SetOverlayEffect${ch}`, { Value: action.options.effect, Duration: action.options.duration })
        const pos = String(action.options.position)
        if (pos === 'Fullscreen') return tfSend(instance, `OverlayInput${ch}Fullscreen`)
        if (pos === 'PIP') return tfSend(instance, `OverlayInput${ch}PIP`)
        return tfSend(instance, `SetOverlayPosition${ch}`, { Value: pos })
      },
    },

    tfReplay: {
      name: 'Tallyfox - Instant replay',
      description: 'Show the last seconds again, play the last replay again, or change speed and length',
      options: [
        inputOption(instance, 'Replay input', (i) => !!i.replay),
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'replay',
          choices: [
            { id: 'replay', label: 'Replay (Value = seconds, empty = its own setting)' },
            { id: 'again', label: 'Play the last replay again' },
            { id: 'speed', label: 'Speed (Value = percent)' },
            { id: 'length', label: 'Length (Value = seconds)' },
          ],
        },
        { type: 'textinput', label: 'Value', id: 'value', default: '', useVariables: true, isVisibleExpression: `$(options:mode) !== 'again'` },
      ],
      callback: async (action) => {
        const fn = { replay: 'Replay', again: 'ReplayAgain', speed: 'ReplaySpeed', length: 'ReplayLength' }[action.options.mode] ?? 'Replay'
        return tfSend(instance, fn, { Input: action.options.input, Value: action.options.mode === 'again' ? undefined : action.options.value })
      },
    },

    tfHeadphones: {
      name: 'Tallyfox - Headphones',
      description: 'Listen to an input (pre-fader, even off air), a bus, or nothing',
      options: [
        {
          type: 'dropdown',
          label: 'Listen to',
          id: 'mode',
          default: 'input',
          choices: [
            { id: 'input', label: 'An input' },
            { id: 'bus', label: 'A bus' },
            { id: 'off', label: 'Nothing (off)' },
          ],
        },
        { ...inputOption(instance), isVisibleExpression: `$(options:mode) === 'input'` },
        {
          type: 'dropdown',
          label: 'Bus',
          id: 'bus',
          default: 'M',
          choices: ['M', 'A', 'B', 'C', 'D', 'E'].map((b) => ({ id: b, label: b === 'M' ? 'Master' : `Bus ${b}` })),
          isVisibleExpression: `$(options:mode) === 'bus'`,
        },
      ],
      callback: async (action) => {
        if (action.options.mode === 'off') return tfSend(instance, 'HeadphonesOff')
        if (action.options.mode === 'bus') return tfSend(instance, 'HeadphonesListen', { Value: action.options.bus })
        return tfSend(instance, 'HeadphonesListen', { Input: action.options.input })
      },
    },

    tfLayer: {
      name: 'Tallyfox - Layer on / off',
      description: "Show or hide one of an input's layers (1-10)",
      options: [
        inputOption(instance),
        { type: 'number', label: 'Layer', id: 'layer', default: 1, min: 1, max: 10 },
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'toggle',
          choices: [
            { id: 'toggle', label: 'Toggle' },
            { id: 'on', label: 'On' },
            { id: 'off', label: 'Off' },
          ],
        },
      ],
      callback: async (action) => {
        const fn = { toggle: 'LayerOnOff', on: 'LayerOn', off: 'LayerOff' }[action.options.mode] ?? 'LayerOnOff'
        return tfSend(instance, fn, { Input: action.options.input, Value: action.options.layer })
      },
    },

    tfListItem: {
      name: 'Tallyfox - List: tick or untick a clip',
      description: 'Unticked clips are skipped (also while the list is on air)',
      options: [
        inputOption(instance, 'List input', (i) => !!i.list),
        { type: 'number', label: 'Clip (from 1)', id: 'item', default: 1, min: 1, max: 9999 },
        {
          type: 'dropdown',
          label: 'Do',
          id: 'mode',
          default: 'toggle',
          choices: [
            { id: 'toggle', label: 'Toggle' },
            { id: 'on', label: 'Tick' },
            { id: 'off', label: 'Untick' },
          ],
        },
      ],
      callback: async (action) => {
        const fn = { toggle: 'ListItemToggle', on: 'ListItemOn', off: 'ListItemOff' }[action.options.mode] ?? 'ListItemToggle'
        return tfSend(instance, fn, { Input: action.options.input, Value: action.options.item })
      },
    },
  }
}
