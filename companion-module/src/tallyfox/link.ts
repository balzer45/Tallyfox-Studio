/*
 * Tallyfox Studio's own state, next to what the vMix-compatible TCP API gives.
 *
 * Tallyfox's Web API (default port 8088) has a Server-Sent Events stream, /events. With
 * ?lite=1 it sends the whole state as JSON when something changes and nothing else (no
 * meters or clocks), so following it costs Tallyfox next to nothing. /functions lists
 * every function, grouped, for the "Run any Tallyfox function" action.
 */
import http from 'node:http'
import { createModuleLogger } from '@companion-module/base'
import type VMixInstance from '../index.js'

const log = createModuleLogger('Tallyfox')

/** how an input is on air (bits of TfInput.air) */
export const AIR_PROGRAM = 1
export const AIR_OVERLAY = 2
export const AIR_LAYER = 4

export interface TfInput {
  n: number
  key: string
  title: string
  type: string
  tally: number
  air?: number
  ptz?: boolean
  layers?: number[]
  media?: boolean
  audio?: { solo?: boolean; muted?: boolean; audible?: boolean }
  jingles?: { pads: string[]; playing: number }
  score?: { team1: string; team2: string; score1: number; score2: number; period?: string; clock?: string; running?: boolean }
  replay?: { len: number; speed: number; on: boolean; status: string; air: boolean }
  call?: { guest: string; status: string; phone: boolean; armed: boolean }
  list?: { current: number; items: { name: string; on: boolean }[] }
}

export interface TfTrigger {
  n: number
  name: string
  enabled: boolean
  event: string
  input: number
}

export interface TfOutput {
  n: number
  name: string
  kind: string
  feed: string
  active: boolean
  recording: boolean
}

export interface TfState {
  version: string
  project: string
  program: number
  preview: number
  ftb: boolean
  inputs: TfInput[]
  overlays: number[]
  overlayInfo?: { last: number; effect: string; duration: number; pos: string }[]
  effects?: [string, string][]
  pipBoxes?: [string, string][]
  triggers: TfTrigger[]
  outputs: TfOutput[]
  recording: boolean
  recordOutput: string
  /** the same as an id: program, clean, preview, multiview, overlays, input:<key>, obs, output:<id> */
  recordFeed?: string
  multiCorder: boolean
  multiCorderInputs: number[]
  headphones?: { hearing: string; any: boolean }
}

export interface TfFunction {
  name: string
  section: string
  group: string
  usesInput: boolean
  valueHint: string
  description: string
}

export class TallyfoxLink {
  public state: TfState | null = null
  public functions: TfFunction[] = []
  public connected = false

  private readonly instance: VMixInstance
  private request: http.ClientRequest | null = null
  private retryTimer: ReturnType<typeof setTimeout> | null = null
  private stopped = true
  /** what the action, feedback and preset lists are built from: rebuild them when it changes */
  private shape = ''

  constructor(instance: VMixInstance) {
    this.instance = instance
  }

  public start(): void {
    this.stop()
    if (!this.instance.config.tallyfoxState || !this.instance.config.host) return
    this.stopped = false
    this.connect()
  }

  public stop(): void {
    this.stopped = true
    if (this.retryTimer) clearTimeout(this.retryTimer)
    this.retryTimer = null
    if (this.request) this.request.destroy()
    this.request = null
    this.connected = false
  }

  private retry(): void {
    if (this.connected) {
      this.connected = false
      this.instance.tallyfoxStateChanged() /* the "following Tallyfox" feedback and tf_connected */
    }
    if (this.stopped || this.retryTimer) return
    this.retryTimer = setTimeout(() => {
      this.retryTimer = null
      if (!this.stopped) this.connect()
    }, 2000)
  }

  private connect(): void {
    const host = this.instance.config.host
    const port = this.instance.config.httpPort || 8088
    const req = http.get({ host, port, path: '/events?lite=1', headers: { Accept: 'text/event-stream' } }, (res) => {
      if (res.statusCode !== 200) {
        log.debug(`Web API answered ${res.statusCode} for /events (Tallyfox features off until it does)`)
        res.resume()
        this.retry()
        return
      }
      this.connected = true
      log.info(`Following Tallyfox's state on ${host}:${port}`)
      void this.loadFunctions()
      res.setEncoding('utf8')
      let buffer = ''
      res.on('data', (chunk: string) => {
        buffer += chunk
        let end: number
        while ((end = buffer.indexOf('\n\n')) >= 0) {
          const block = buffer.slice(0, end)
          buffer = buffer.slice(end + 2)
          let event = 'message'
          const data: string[] = []
          for (const line of block.split('\n')) {
            if (line.startsWith('event:')) event = line.slice(6).trim()
            else if (line.startsWith('data:')) data.push(line.slice(5).replace(/^ /, ''))
          }
          if (event === 'state' && data.length) {
            try {
              this.onState(JSON.parse(data.join('\n')) as TfState)
            } catch (e) {
              log.debug(`Bad state from Tallyfox: ${(e as Error).message}`)
            }
          }
        }
      })
      res.on('end', () => this.retry())
      res.on('close', () => this.retry())
    })
    req.on('error', (err) => {
      log.debug(`Web API: ${err.message}`)
      this.retry()
    })
    this.request = req
  }

  /** the function list, with Tallyfox's sections and groups */
  private async loadFunctions(): Promise<void> {
    const host = this.instance.config.host
    const port = this.instance.config.httpPort || 8088
    const text = await new Promise<string>((resolve) => {
      http
        .get({ host, port, path: '/functions' }, (res) => {
          let body = ''
          res.setEncoding('utf8')
          res.on('data', (c: string) => (body += c))
          res.on('end', () => resolve(res.statusCode === 200 ? body : ''))
        })
        .on('error', () => resolve(''))
    })
    if (!text) return
    const list: TfFunction[] = []
    let section = ''
    let group = ''
    const line = /^(\S+)( \[Input\])?(?: \[Value: (.*?)\])? - (.*)$/
    for (const l of text.split(/\r?\n/)) {
      if (l.startsWith('## ')) {
        section = l.slice(3).trim()
        group = section
      } else if (l.startsWith('### ')) {
        group = l.slice(4).trim()
      } else {
        const m = line.exec(l)
        if (m) list.push({ name: m[1], section, group, usesInput: !!m[2], valueHint: m[3] ?? '', description: m[4] })
      }
    }
    const changed = JSON.stringify(list.map((f) => f.name)) !== JSON.stringify(this.functions.map((f) => f.name))
    this.functions = list
    if (changed) this.instance.tallyfoxDefinitionsChanged()
  }

  private onState(state: TfState): void {
    this.state = state
    /* names and kinds of things the lists offer; values (scores, tally…) don't count */
    const shape = JSON.stringify({
      t: state.triggers.map((t) => t.name),
      i: state.inputs.map((i) => [i.title, i.type, !!i.ptz, i.jingles?.pads ?? null, !!i.score, !!i.replay, !!i.call, i.list?.items.length ?? -1]),
      o: state.outputs.map((o) => o.name),
      p: state.pipBoxes ?? [],
      e: state.effects ?? [],
    })
    if (shape !== this.shape) {
      this.shape = shape
      this.instance.tallyfoxDefinitionsChanged()
    }
    this.instance.tallyfoxStateChanged()
  }

  /* ---- lookups ---- */

  /** an input by number, title or key, as Tallyfox's own API accepts */
  public input(ref: string | number | undefined): TfInput | undefined {
    if (!this.state || ref === undefined || ref === null) return undefined
    const r = String(ref).trim()
    if (r === '') return undefined
    const n = Number(r)
    if (Number.isInteger(n) && n > 0) return this.state.inputs[n - 1]
    const low = r.toLowerCase()
    return this.state.inputs.find((i) => i.key === r) ?? this.state.inputs.find((i) => i.title.toLowerCase() === low)
  }

  public trigger(ref: string | number | undefined): TfTrigger | undefined {
    if (!this.state || ref === undefined) return undefined
    const r = String(ref).trim()
    const n = Number(r)
    if (Number.isInteger(n) && n > 0 && String(n) === r) return this.state.triggers[n - 1]
    const low = r.toLowerCase()
    return this.state.triggers.find((t) => t.name.toLowerCase() === low)
  }

  /** "Program + Layer", "" when off air */
  public static airText(air: number | undefined): string {
    const ways: string[] = []
    if ((air ?? 0) & AIR_PROGRAM) ways.push('Program')
    if ((air ?? 0) & AIR_OVERLAY) ways.push('Overlay')
    if ((air ?? 0) & AIR_LAYER) ways.push('Layer')
    return ways.join(' + ')
  }
}
