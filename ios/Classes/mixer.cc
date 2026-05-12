/*
 * Copyright 2022 Maksim Lin.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "../include/libmsfa.h"

static const uint8_t DEFAULT_CHANNEL_VOLUME = 100;
static const uint8_t DEFAULT_MASTER_VOLUME = 127;

void mixerInit(MsfaMixer *mixer) {
    mixer->master_volume = DEFAULT_MASTER_VOLUME;
    for (uint8_t i = 0; i < MSFA_MAX_PARTS; i++) {
        mixer->channels[i].volume = DEFAULT_CHANNEL_VOLUME;
        mixer->channels[i].muted = false;
    }
}

void mixerSetChannelVolume(MsfaMixer *mixer, uint8_t channel, uint8_t volume) {
    if (channel < MSFA_MAX_PARTS) {
        mixer->channels[channel].volume = volume;
    }
}

void mixerSetChannelMute(MsfaMixer *mixer, uint8_t channel, bool muted) {
    if (channel < MSFA_MAX_PARTS) {
        mixer->channels[channel].muted = muted;
    }
}

void mixerSetMasterVolume(MsfaMixer *mixer, uint8_t volume) {
    mixer->master_volume = volume;
}

uint8_t mixerGetChannelVolume(const MsfaMixer *mixer, uint8_t channel) {
    if (channel < MSFA_MAX_PARTS) {
        return mixer->channels[channel].volume;
    }
    return 0;
}

bool mixerGetChannelMute(const MsfaMixer *mixer, uint8_t channel) {
    if (channel < MSFA_MAX_PARTS) {
        return mixer->channels[channel].muted;
    }
    return false;
}

uint8_t mixerGetMasterVolume(const MsfaMixer *mixer) {
    return mixer->master_volume;
}
