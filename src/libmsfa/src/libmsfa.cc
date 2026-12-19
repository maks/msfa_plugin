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

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "synth.h"
#include "synth_unit.h"
#include "module.h"
#include "freqlut.h"
#include "sin.h"
#include "sawtooth.h"
#include "mixer_runtime.h"

#include "../include/libmsfa.h"

//for initial onlytesting
#include "patch.h"

#define MINIAUDIO_IMPLEMENTATION
#include "../include/miniaudio.h"

double sample_rate = 44100.0;

RingBuffer *ring_buffer[MSFA_MAX_PARTS] = {nullptr};
SynthUnit *synth_unit[MSFA_MAX_PARTS] = {nullptr};
uint16_t engine_id_count = 0;

ma_device *device = nullptr;

// Preallocated render scratch for the audio callback. Sized generously for
// miniaudio period sizes; oversized callbacks are processed in chunks.
static const int kMaxChunkFrames = 2048;
static float *g_part_scratch = nullptr;
static float *g_mix_scratch = nullptr;

static void EnsureScratch() {
  if (g_part_scratch == nullptr) {
    g_part_scratch = (float *)malloc(kMaxChunkFrames * sizeof(float));
    g_mix_scratch = (float *)calloc(kMaxChunkFrames, sizeof(float));
  }
}

void data_callback(ma_device *pDevice, void *pOutput, const void *pInput,
                   ma_uint32 frameCount) {
  (void)pInput;
  (void)pDevice;
  EnsureScratch();

  int16_t *out = (int16_t *)pOutput;
  unsigned int offset = 0;

  const float step = msfaMixerRampStepPerSample();

  while (offset < frameCount) {
    int n = (int)(frameCount - offset);
    if (n > kMaxChunkFrames) {
      n = kMaxChunkFrames;
    }

    // Advance each ramp for this chunk, retaining its starting progress.
    msfaMixerUpdateGains(n);
    memset(g_mix_scratch, 0, n * sizeof(float));

    const float m_from = msfaMixerMasterGainFrom();
    const float m_to = msfaMixerMasterGainTo();
    const float m_progress = msfaMixerMasterProgress();

    for (int channel = 0; channel < (int)engine_id_count; channel++) {
      // Always render every part, including muted ones: GetSamples is also
      // where queued MIDI (note-offs, sustain, sysex) is consumed.
      synth_unit[channel]->GetSamplesFloat(n, g_part_scratch);

      msfaMixerUpdateCc(channel, synth_unit[channel]->cc7(),
                        synth_unit[channel]->cc11(), n);

      const float g_from = msfaMixerPartGainFrom(channel);
      const float g_to = msfaMixerPartGainTo(channel);
      const float cc_from = msfaMixerCcFrom(channel);
      const float cc_to = msfaMixerCcTo(channel);
      const float g_progress = msfaMixerPartProgress(channel);
      const float cc_progress = msfaMixerCcProgress(channel);

      float peak = 0.0f;
      for (int i = 0; i < n; i++) {
        const float advance = (float)i * step;
        const float g_t = fminf(1.0f, g_progress + advance);
        const float cc_t = fminf(1.0f, cc_progress + advance);
        float gain = (g_from + (g_to - g_from) * g_t) *
                     (cc_from + (cc_to - cc_from) * cc_t);
        float s = g_part_scratch[i] * gain;
        g_mix_scratch[i] += s;
        float a = fabsf(s);
        if (a > peak) {
          peak = a;
        }
      }
      msfaMixerRecordPartPeak(channel, peak);
    }

    // Apply the smoothed master once after summation and meter the
    // pre-protection peak.
    float pre_master_peak = 0.0f;
    for (int i = 0; i < n; i++) {
      float t = fminf(1.0f, m_progress + (float)i * step);
      float master = m_from + (m_to - m_from) * t;
      float s = g_mix_scratch[i] * master;
      g_mix_scratch[i] = s;
      float a = fabsf(s);
      if (a > pre_master_peak) {
        pre_master_peak = a;
      }
    }
    msfaMixerRecordPreMasterPeak(pre_master_peak);

    // Protection + measurement + single conversion to int16.
    int clamped = msfaMixerFinalizeBlock(g_mix_scratch, n, out + offset);
    msfaMixerRecordSaturation(clamped);

    offset += (unsigned int)n;
  }
}

msfa_result initEngine() {
  if (device != nullptr) {
    // Repeated startup: already running.
    return MSFA_ERROR_ALREADY_RUNNING;
  }

  // Shared lookup tables once per sample rate, then construct the fixed set
  // of parts before any audio starts.
  SynthUnit::Init(sample_rate);
  EnsureScratch();

  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    if (ring_buffer[i] == nullptr) {
      ring_buffer[i] = new RingBuffer();
    }
    if (synth_unit[i] == nullptr) {
      synth_unit[i] = new SynthUnit(ring_buffer[i]);
    }
  }
  engine_id_count = MSFA_MAX_PARTS;

  // Initialize mixer with default values; the app replays its saved snapshot
  // immediately after this call, before any MIDI can be sent.
  mixerInit(&g_mixer);
  msfaMixerRuntimeInit(sample_rate);

  ma_device_config deviceConfig;
  device = new (std::nothrow) ma_device();
  if (device == nullptr) {
    return MSFA_ERROR;
  }
  deviceConfig = ma_device_config_init(ma_device_type_playback);
  deviceConfig.playback.format = ma_format_s16;
  deviceConfig.playback.channels = 1;
  deviceConfig.sampleRate = ma_standard_sample_rate_44100;
  deviceConfig.dataCallback = data_callback;

  ma_result result = ma_device_init(NULL, &deviceConfig, device);
  if (result != MA_SUCCESS) {
    delete device;
    device = nullptr;
    return MSFA_AUDIO_OPEN_FAILED;
  }

  result = ma_device_start(device);
  if (result != MA_SUCCESS) {
    ma_device_uninit(device);
    delete device;
    device = nullptr;
    return MSFA_AUDIO_START_FAILED_V2;
  }
  return MSFA_SUCCESS;
}

void createSynth() {
  // The engine now constructs all parts during initEngine. Keep this entry
  // point for compatibility: bounded, idempotent, and never re-initializing
  // shared tables while audio is running.
  if (engine_id_count >= MSFA_MAX_PARTS) {
    return;
  }
  SynthUnit::Init(sample_rate);
  if (ring_buffer[engine_id_count] == nullptr) {
    ring_buffer[engine_id_count] = new RingBuffer();
  }
  synth_unit[engine_id_count] = new SynthUnit(ring_buffer[engine_id_count]);
  engine_id_count++;
}

static void SendMidiInternal(uint8_t channel, const uint8_t *bytes, int size) {
  if (channel >= engine_id_count || ring_buffer[channel] == nullptr ||
      bytes == nullptr || size <= 0) {
    msfaMixerRecordDroppedMessages(1);
    return;
  }
  // Bounded whole-message admission: never blocks the calling (UI) thread.
  if (!ring_buffer[channel]->TryWrite(bytes, size)) {
    msfaMixerRecordDroppedMessages(1);
  }
}

void sendMidi(const uint8_t *bytes, int size) {
  if (bytes == nullptr || size <= 0) {
    return;
  }
  uint8_t midiCommand = bytes[0] & 0xF0;  // mask off all but top 4 bits
  if (midiCommand >= 0x80 && midiCommand <= 0xE0) {
    // it's a voice message; find the channel from the low nibble
    SendMidiInternal(bytes[0] & 0x0F, bytes, size);
  } else {
    // System messages go to the first engine.
    SendMidiInternal(0, bytes, size);
  }
}

void sendMidiToChannel(uint8_t channel, const uint8_t *bytes, int size) {
  SendMidiInternal(channel, bytes, size);
}

void shutdownEngine() {
  // Stop and join callback activity first.
  if (device != nullptr) {
    ma_device_uninit(device);
    delete device;
    device = nullptr;
  }

  // Release per-note allocations, units and rings, then clear state so a
  // restart or a repeated shutdown is safe.
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    delete synth_unit[i];
    synth_unit[i] = nullptr;
    delete ring_buffer[i];
    ring_buffer[i] = nullptr;
  }
  engine_id_count = 0;

  msfaMixerRuntimeReset();
}