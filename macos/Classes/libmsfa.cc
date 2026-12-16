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
 * See the specific language governing permissions and
 * limitations under the License.
 */

#include <iostream>
#include <fstream>
#include <cstdlib>

#include "synth.h"
#include "synth_unit.h"
#include "module.h"
#include "freqlut.h"
#include "sin.h"
#include "sawtooth.h"

#include "../include/libmsfa.h"

//for initial onlytesting
#include "patch.h"

#define MINIAUDIO_IMPLEMENTATION
#include "../include/miniaudio.h"

#include "mixer.cc"

#define MAX_ENGINES 16

double sample_rate = 44100.0;

RingBuffer *ring_buffer[MAX_ENGINES];
SynthUnit *synth_unit[MAX_ENGINES];
uint16_t engine_id_count = 0;

ma_device *device;

// Global mixer instance
MsfaMixer g_mixer;

// FFI wrapper implementations
void mixerSetChannelVolumeFFI(uint8_t channel, uint8_t volume) {
    mixerSetChannelVolume(&g_mixer, channel, volume);
}

void mixerSetChannelMuteFFI(uint8_t channel, bool muted) {
    mixerSetChannelMute(&g_mixer, channel, muted);
}

void mixerSetMasterVolumeFFI(uint8_t volume) {
    mixerSetMasterVolume(&g_mixer, volume);
}

// FFI getter wrappers
uint8_t mixerGetChannelVolumeFFI(uint8_t channel) {
    return mixerGetChannelVolume(&g_mixer, channel);
}

int mixerGetChannelMuteFFI(uint8_t channel) {
    return mixerGetChannelMute(&g_mixer, channel) ? 1 : 0;
}

uint8_t mixerGetMasterVolumeFFI() {
    return mixerGetMasterVolume(&g_mixer);
}

void data_callback(ma_device *pDevice, void *pOutput, const void *pInput, ma_uint32 frameCount) {
  // Two-pass mixing: accumulate into float buffer, then quantize to int16
  float *floatBuffer = (float *)malloc(frameCount * sizeof(float));
  float *mixBuffer  = (float *)calloc(frameCount, sizeof(float));

  float master_gain = g_mixer.master_volume / 127.0f;

  for (int channel = 0; channel < engine_id_count; channel++) {
    if (g_mixer.channels[channel].muted) continue;

    float ch_gain = g_mixer.channels[channel].volume / 127.0f;

    synth_unit[channel]->GetSamples(frameCount, (int16_t *)floatBuffer);

    for (int iSample = 0; iSample < frameCount; iSample++) {
      mixBuffer[iSample] += ((int16_t *)floatBuffer)[iSample] * ch_gain;
    }
  }

  // Quantize mix buffer to int16 with master gain and hard clipping
  for (int iSample = 0; iSample < frameCount; iSample++) {
    float sample = mixBuffer[iSample] * master_gain;
    if (sample > 32767.0f) sample = 32767.0f;
    if (sample < -32768.0f) sample = -32768.0f;
    ((int16_t *)pOutput)[iSample] = (int16_t)sample;
  }

  free(floatBuffer);
  free(mixBuffer);

  (void)pInput;
  (void)pDevice;
}

msfa_result initEngine() {
  ma_result result;
  ma_device_config deviceConfig;

  // Init MSFA engine
  createSynth();

  // Initialize mixer with default values
  mixerInit(&g_mixer);

  if (device == nullptr) {
    device = (ma_device *)malloc(sizeof(ma_device));
    deviceConfig = ma_device_config_init(ma_device_type_playback);
    deviceConfig.playback.format = ma_format_s16;
    deviceConfig.playback.channels = 1;
    deviceConfig.sampleRate = ma_standard_sample_rate_44100;
    deviceConfig.dataCallback = data_callback;

    if (ma_device_init(NULL, &deviceConfig, device) != MA_SUCCESS) {
      // printf("Failed to open playback device.\n");
      return MSFA_AUDIO_OPEN_FAILED;
    }

    if (ma_device_start(device) != MA_SUCCESS) {
      // printf("Failed to start playback device.\n");
      ma_device_uninit(device);
      return MSFA_AUDIO_START_FAILED;
    }
  }
  return MSFA_SUCCESS;
}

void createSynth() {
  SynthUnit::Init(sample_rate);
  auto rb = ring_buffer[engine_id_count] = new RingBuffer();
  synth_unit[engine_id_count] = new SynthUnit(rb);
  printf("MSFA synth engine %d initialized\n", engine_id_count);
  engine_id_count++;
}

void sendMidi(const uint8_t *bytes, int size) {
  short channel = 0;
  uint8_t midiCommand = bytes[0] & 0xF0; // mask off all but top 4 bits
  if (midiCommand >= 0x80 && midiCommand <= 0xE0) {
    // it's a voice message
    // find the channel by masking off all but the low 4 bits
    uint8_t midiChannel = bytes[0] & 0x0F;
    channel = midiChannel;
  }

  if (channel < engine_id_count) {
    printf("[%d] send to channel: %X,%X\n", channel, bytes[0], bytes[1]);
    ring_buffer[channel]->Write(bytes, size);
  } else {
    printf("Channel %d not found\n", channel);
  }
}

void sendMidiToChannel(uint8_t channel, const uint8_t *bytes, int size) {
  if (channel < engine_id_count) {
    printf("[%d] send to channel: %X,%X\n", channel, bytes[0], bytes[1]);
    ring_buffer[channel]->Write(bytes, size);
  } else {
    printf("Channel %d not found\n", channel);
  }
}

uint8_t parseChannelFromMessage(const uint8_t midiStatus) {
  uint8_t midiCommand = midiStatus & 0xF0; // mask off all but top 4 bits

  if (midiCommand >= 0x80 && midiCommand <= 0xE0) {
    // it's a voice message
    // find the channel by masking off all but the low 4 bits
    uint8_t midiChannel = midiStatus & 0x0F;
    return midiChannel;
  } else {
    return 0;
  }
}

void shutdownEngine() {
  ma_device_uninit(device);
  free(device);
}
