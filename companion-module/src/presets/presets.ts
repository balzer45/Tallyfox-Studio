import type { CompanionPresetDefinitions, CompanionPresetSection } from '@companion-module/base'
import type VMixInstance from '../index.js'
import { type VMixInstanceTypes } from '../utils.js'
import { getAudioDefinitions, getAudioStructure } from './audioPresets.js'
import { getAudioPresetDefinitions, getAudioPresetStructure } from './audioPresetPresets.js'
import { getCallDefinitions, getCallStructure } from './callPresets.js'
import { getGeneralDefinitions, getGeneralStructure } from './generalPresets.js'
import { getLayerPanZoomDefinitions, getLayerPanZoomStructure } from './layerPanZoomPresets.js'
import { getListDefinitions, getListStructure } from './listPresets.js'
import { getMixDefinitions, getMixStructure } from './mixPresets.js'
import { getMultiviewLayersDefinitions, getMultiviewLayerStructure } from './multiviewLayerPresets.js'
import { getOutputDefinitions, getOutputStructure } from './outputPresets.js'
import { getOverlayDefinitions, getOverlayStructure } from './overlayPresets.js'
import { getPlayListDefinitions, getPlaylistStructure } from './playListPresets.js'
import { getReplayDefinitions, getReplayStructure } from './replayPresets.js'
import { getTitleGraphicsDefinitions, getTitleStructure } from './titleGraphicsPresets.js'
import { getTransitionDefinitions, getTransitionStructure } from './transitionPresets.js'
import { getVideoPlaybackDefinitions, getVideoPlaybackStructure } from './videoPlaybackPresets.js'
import { getFunctionDefinitions, getVMixFunctionsStructure } from './vMixFunctionsPresets.js'
import { getTallyfoxPresets } from '../tallyfox/presets.js'

export function getPresetDefinitions(instance: VMixInstance): CompanionPresetDefinitions<VMixInstanceTypes> {
  const presets: CompanionPresetDefinitions<VMixInstanceTypes> = {
    ...getAudioDefinitions(),
    ...getAudioPresetDefinitions(),
    ...getCallDefinitions(),
    ...getGeneralDefinitions(),
    ...getLayerPanZoomDefinitions(),
    ...getListDefinitions(),
    ...getMixDefinitions(),
    ...getMultiviewLayersDefinitions(),
    ...getOutputDefinitions(),
    ...getOverlayDefinitions(),
    ...getPlayListDefinitions(),
    ...getReplayDefinitions(),
    ...getTitleGraphicsDefinitions(),
    ...getTransitionDefinitions(),
    ...getVideoPlaybackDefinitions(),
    ...getFunctionDefinitions(),
    ...getTallyfoxPresets(instance).definitions,
  }

  return presets
}

export const getPresetStructure = (instance: VMixInstance): CompanionPresetSection<VMixInstanceTypes>[] => [
  ...getTallyfoxPresets(instance).structure,
  ...getAudioStructure(),
  ...getAudioPresetStructure(),
  ...getCallStructure(),
  ...getGeneralStructure(),
  ...getLayerPanZoomStructure(),
  ...getListStructure(),
  ...getMixStructure(),
  ...getMultiviewLayerStructure(),
  ...getOutputStructure(),
  ...getOverlayStructure(),
  ...getPlaylistStructure(),
  ...getReplayStructure(),
  ...getTitleStructure(),
  ...getTransitionStructure(),
  ...getVideoPlaybackStructure(),
  ...getVMixFunctionsStructure(),
]
