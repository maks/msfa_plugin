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
#include "mixer.cc"

//for initial onlytesting
#include "patch.h"

#define MINIAUDIO_IMPLEMENTATION
#include "../include/miniaudio.h"

double sample_rate = 44100.0;

RingBuffer *ring_buffer;
SynthUnit *synth_unit;
ma_device device;

// Global mixer instance (macOS uses single-engine mode)
static MsfaMixer g_mixer;

void data_callback(ma_device *pDevice, void *pOutput, const void *pInput, ma_uint32 frameCount) {
  // Two-pass mixing: accumulate into float buffer, then quantize to int16
  float *floatBuffer = (float *)malloc(frameCount * sizeof(float));
  float *mixBuffer   = (float *)calloc(frameCount, sizeof(float));

  float master_gain = g_mixer.master_volume / 127.0f;

  if (!g_mixer.channels[0].muted) {
    float ch_gain = g_mixer.channels[0].volume / 127.0f;
    synth_unit->GetSamples(frameCount, (int16_t *)floatBuffer);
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
  SynthUnit::Init(sample_rate);
  ring_buffer = new RingBuffer();
  synth_unit = new SynthUnit(ring_buffer);

  // Initialize mixer with default values
  mixerInit(&g_mixer);

  deviceConfig = ma_device_config_init(ma_device_type_playback);
  deviceConfig.playback.format = ma_format_s16;
  deviceConfig.playback.channels = 1;
  deviceConfig.sampleRate = ma_standard_sample_rate_44100;
  deviceConfig.dataCallback = data_callback;

  if (ma_device_init(NULL, &deviceConfig, &device) != MA_SUCCESS) {
    //printf("Failed to open playback device.\n");
    return MSFA_AUDIO_OPEN_FAILED;
  }

  if (ma_device_start(&device) != MA_SUCCESS) {
    //printf("Failed to start playback device.\n");
    ma_device_uninit(&device);
    return MSFA_AUDIO_START_FAILED;
  }
  return MSFA_SUCCESS;
}

void sendMidi(const uint8_t *bytes, int size) {
  ring_buffer->Write(bytes, size);
}

void shutdownEngine() {
  ma_device_uninit(&device);
}