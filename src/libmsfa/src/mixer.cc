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
#include <cstddef>
#include <cstring>
#include <vector>

#include "../include/libmsfa.h"
#include "limiter.h"
#include "mixer_runtime.h"

static const uint8_t DEFAULT_CHANNEL_VOLUME = 100;
static const uint8_t DEFAULT_MASTER_VOLUME = 127;

// Ramp time constant for volume/mute/master/CC changes (~5 ms).
static const float kRampSeconds = 0.005f;

namespace {

// ---- control plane (written from the UI thread, read by audio) ----
std::atomic<uint8_t> t_volume[MSFA_MAX_PARTS];
std::atomic<uint8_t> t_muted[MSFA_MAX_PARTS];  // 0/1
std::atomic<uint8_t> t_master{DEFAULT_MASTER_VOLUME};
std::atomic<int> squared_taper{0};
std::atomic<int> limiter_enabled{0};
std::atomic<uint32_t> revision{0};
std::atomic<int> instant_pending{1};  // snap gains on next audio block

// ---- audio-thread-only state (touched only from the audio callback) ----
struct Ramp {
  float from = 0.0f;
  float to = 0.0f;
  float block_progress = 1.0f;
  float progress = 1.0f;  // 0..1 within the ramp time constant

  float value() const { return from + (to - from) * progress; }

  void advance(float amount) {
    block_progress = progress;
    progress = fminf(1.0f, progress + amount);
  }

};

Ramp part_ramp[MSFA_MAX_PARTS];
Ramp master_ramp;
Ramp cc_ramp[MSFA_MAX_PARTS];
float ramp_step_per_sample = 0.0f;  // progress per sample
uint8_t cc_seen7[MSFA_MAX_PARTS] = {127};
uint8_t cc_seen11[MSFA_MAX_PARTS] = {127};

// ---- meters (single producer: audio thread; consumer: UI thread) ----
std::atomic<float> m_part_peak[MSFA_MAX_PARTS];
std::atomic<float> m_pre_master{0.0f};
std::atomic<float> m_output_peak{0.0f};
std::atomic<float> m_max_gain{1.0f};  // minimum gain observed (1.0 = none)
std::atomic<uint32_t> m_saturation{0};
std::atomic<uint32_t> m_faults{0};
std::atomic<uint32_t> m_dropped{0};

PeakLimiter *limiter = nullptr;
std::vector<float> limiter_scratch;  // preallocated staging, audio thread
double runtime_sample_rate = 44100.0;

inline float TargetGain(int channel) {
  if (t_muted[channel].load(std::memory_order_relaxed)) {
    return 0.0f;
  }
  return msfaMixerValueToGain(
      t_volume[channel].load(std::memory_order_relaxed),
      squared_taper.load(std::memory_order_relaxed));
}

inline float TargetMaster() {
  return msfaMixerValueToGain(t_master.load(std::memory_order_relaxed),
                              squared_taper.load(std::memory_order_relaxed));
}

inline void RecordMax(std::atomic<float> &slot, float value) {
  float old = slot.load(std::memory_order_relaxed);
  while (value > old &&
         !slot.compare_exchange_weak(old, value, std::memory_order_relaxed)) {
  }
}

inline void RecordMin(std::atomic<float> &slot, float value) {
  float old = slot.load(std::memory_order_relaxed);
  while (value < old &&
         !slot.compare_exchange_weak(old, value, std::memory_order_relaxed)) {
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Gain curve
// ---------------------------------------------------------------------------

float msfaMixerValueToGain(int value, int squared) {
  if (value <= 0) {
    return 0.0f;
  }
  if (value > 127) {
    value = 127;
  }
  float g = value / 127.0f;
  return squared ? g * g : g;
}

// ---------------------------------------------------------------------------
// Legacy linear mixer API. Kept for existing clients; state is mirrored into
// the v2 targets so both APIs drive the same render path.
// ---------------------------------------------------------------------------

// Global mixer instance (legacy struct storage; v2 targets are authoritative).
MsfaMixer g_mixer;

void mixerInit(MsfaMixer *mixer) {
  mixer->master_volume = DEFAULT_MASTER_VOLUME;
  for (uint8_t i = 0; i < MSFA_MAX_PARTS; i++) {
    mixer->channels[i].volume = DEFAULT_CHANNEL_VOLUME;
    mixer->channels[i].muted = false;
    msfaMixerV2SetChannelVolume(i, DEFAULT_CHANNEL_VOLUME);
    msfaMixerV2SetChannelMute(i, 0);
  }
  msfaMixerV2SetMasterVolume(DEFAULT_MASTER_VOLUME);
  revision.fetch_add(1, std::memory_order_relaxed);
}

void mixerSetChannelVolume(MsfaMixer *mixer, uint8_t channel, uint8_t volume) {
  if (channel < MSFA_MAX_PARTS) {
    mixer->channels[channel].volume = volume;
  }
  msfaMixerV2SetChannelVolume(channel, volume);
}

void mixerSetChannelMute(MsfaMixer *mixer, uint8_t channel, bool muted) {
  if (channel < MSFA_MAX_PARTS) {
    mixer->channels[channel].muted = muted;
  }
  msfaMixerV2SetChannelMute(channel, muted ? 1 : 0);
}

void mixerSetMasterVolume(MsfaMixer *mixer, uint8_t volume) {
  mixer->master_volume = volume;
  msfaMixerV2SetMasterVolume(volume);
}

uint8_t mixerGetChannelVolume(const MsfaMixer *mixer, uint8_t channel) {
  (void)mixer;
  if (channel < MSFA_MAX_PARTS) {
    return t_volume[channel].load(std::memory_order_relaxed);
  }
  return 0;
}

bool mixerGetChannelMute(const MsfaMixer *mixer, uint8_t channel) {
  (void)mixer;
  if (channel < MSFA_MAX_PARTS) {
    return t_muted[channel].load(std::memory_order_relaxed) != 0;
  }
  return false;
}

uint8_t mixerGetMasterVolume(const MsfaMixer *mixer) {
  (void)mixer;
  return t_master.load(std::memory_order_relaxed);
}

// FFI wrapper implementations (legacy)
void mixerSetChannelVolumeFFI(uint8_t channel, uint8_t volume) {
  msfaMixerV2SetChannelVolume(channel, volume);
}

void mixerSetChannelMuteFFI(uint8_t channel, bool muted) {
  msfaMixerV2SetChannelMute(channel, muted ? 1 : 0);
}

void mixerSetMasterVolumeFFI(uint8_t volume) {
  msfaMixerV2SetMasterVolume(volume);
}

uint8_t mixerGetChannelVolumeFFI(uint8_t channel) {
  return mixerGetChannelVolume(&g_mixer, channel);
}

int mixerGetChannelMuteFFI(uint8_t channel) {
  return mixerGetChannelMute(&g_mixer, channel) ? 1 : 0;
}

uint8_t mixerGetMasterVolumeFFI() {
  return mixerGetMasterVolume(&g_mixer);
}

// ---------------------------------------------------------------------------
// v2 mixer ABI
// ---------------------------------------------------------------------------

int msfaMixerAbiVersion(void) {
  return MSFA_MIXER_ABI_VERSION;
}

void msfaMixerV2Configure(int squared, int limiter_on) {
  squared_taper.store(squared ? 1 : 0, std::memory_order_relaxed);
  limiter_enabled.store(limiter_on ? 1 : 0, std::memory_order_relaxed);
}

int msfaMixerV2Apply(uint8_t master,
                     const uint8_t *channel_volumes,
                     const uint8_t *channel_mutes,
                     int instant) {
  if (channel_volumes == nullptr || channel_mutes == nullptr) {
    return -1;
  }
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    uint8_t v = channel_volumes[i];
    if (v > 127) {
      v = 127;
    }
    t_volume[i].store(v, std::memory_order_relaxed);
    t_muted[i].store(channel_mutes[i] ? 1 : 0, std::memory_order_relaxed);
    g_mixer.channels[i].volume = v;
    g_mixer.channels[i].muted = channel_mutes[i] != 0;
  }
  uint8_t m = master > 127 ? 127 : master;
  t_master.store(m, std::memory_order_relaxed);
  g_mixer.master_volume = m;
  if (instant) {
    instant_pending.store(1, std::memory_order_relaxed);
  }
  revision.fetch_add(1, std::memory_order_relaxed);
  return 0;
}

void msfaMixerV2SetChannelVolume(uint8_t channel, uint8_t volume) {
  if (channel >= MSFA_MAX_PARTS) {
    return;
  }
  if (volume > 127) {
    volume = 127;
  }
  t_volume[channel].store(volume, std::memory_order_relaxed);
  g_mixer.channels[channel].volume = volume;
  revision.fetch_add(1, std::memory_order_relaxed);
}

void msfaMixerV2SetChannelMute(uint8_t channel, int muted) {
  if (channel >= MSFA_MAX_PARTS) {
    return;
  }
  t_muted[channel].store(muted ? 1 : 0, std::memory_order_relaxed);
  g_mixer.channels[channel].muted = muted != 0;
  revision.fetch_add(1, std::memory_order_relaxed);
}

void msfaMixerV2SetMasterVolume(uint8_t volume) {
  if (volume > 127) {
    volume = 127;
  }
  t_master.store(volume, std::memory_order_relaxed);
  g_mixer.master_volume = volume;
  revision.fetch_add(1, std::memory_order_relaxed);
}

int msfaMixerV2GetTargets(uint8_t *master,
                          uint8_t *channel_volumes,
                          int8_t *channel_mutes) {
  int written = 0;
  if (master != nullptr) {
    *master = t_master.load(std::memory_order_relaxed);
    written++;
  }
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    if (channel_volumes != nullptr) {
      channel_volumes[i] = t_volume[i].load(std::memory_order_relaxed);
      written++;
    }
    if (channel_mutes != nullptr) {
      channel_mutes[i] =
          t_muted[i].load(std::memory_order_relaxed) ? 1 : (int8_t)0;
      written++;
    }
  }
  return written;
}

uint32_t msfaMixerControlRevision(void) {
  return revision.load(std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Meters
// ---------------------------------------------------------------------------

int msfaGetMeters(MsfaMetersSnapshot *snapshot) {
  if (snapshot == nullptr) {
    return -1;
  }
  const uint32_t needed =
      (uint32_t)offsetof(MsfaMetersSnapshot, control_revision) +
      (uint32_t)sizeof(snapshot->control_revision);
  if (snapshot->size < needed) {
    return -1;
  }
  snapshot->sample_rate = (uint32_t)runtime_sample_rate;
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    snapshot->part_peak[i] =
        m_part_peak[i].exchange(0.0f, std::memory_order_relaxed);
    snapshot->cc7[i] = cc_seen7[i];
    snapshot->cc11[i] = cc_seen11[i];
  }
  snapshot->pre_master_peak =
      m_pre_master.exchange(0.0f, std::memory_order_relaxed);
  snapshot->output_peak =
      m_output_peak.exchange(0.0f, std::memory_order_relaxed);
  const float min_gain = m_max_gain.exchange(1.0f, std::memory_order_relaxed);
  snapshot->max_reduction = min_gain;
  snapshot->limiter_active = min_gain < 1.0f ? 1u : 0u;
  snapshot->saturation_count = m_saturation.load(std::memory_order_relaxed);
  snapshot->fault_count = m_faults.load(std::memory_order_relaxed);
  snapshot->dropped_messages = m_dropped.load(std::memory_order_relaxed);
  snapshot->control_revision = revision.load(std::memory_order_relaxed);
  return 0;
}

// ---------------------------------------------------------------------------
// Audio-thread runtime
// ---------------------------------------------------------------------------

void msfaMixerRuntimeInit(double sample_rate) {
  runtime_sample_rate = sample_rate;
  ramp_step_per_sample = 1.0f / (float)(kRampSeconds * sample_rate);
  if (limiter == nullptr) {
    limiter = new PeakLimiter((int)sample_rate);
  } else {
    limiter->reset();
  }
  limiter_scratch.assign(8192, 0.0f);
  instant_pending.store(1, std::memory_order_relaxed);
}

void msfaMixerRuntimeReset(void) {
  if (limiter != nullptr) {
    limiter->reset();
  }
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    float target = TargetGain(i);
    part_ramp[i].from = part_ramp[i].to = target;
    part_ramp[i].block_progress = part_ramp[i].progress = 1.0f;
    cc_ramp[i].from = cc_ramp[i].to = 1.0f;
    cc_ramp[i].block_progress = cc_ramp[i].progress = 1.0f;
    cc_seen7[i] = 127;
    cc_seen11[i] = 127;
  }
  master_ramp.from = master_ramp.to = TargetMaster();
  master_ramp.block_progress = master_ramp.progress = 1.0f;
  instant_pending.store(0, std::memory_order_relaxed);
}

// Retargets and advances every ramp by one callback of n_frames samples.
void msfaMixerUpdateGains(int n_frames) {
  const float advance = (float)n_frames * ramp_step_per_sample;
  if (instant_pending.exchange(0, std::memory_order_relaxed)) {
    for (int i = 0; i < MSFA_MAX_PARTS; i++) {
      float target = TargetGain(i);
      part_ramp[i].from = part_ramp[i].to = target;
      part_ramp[i].block_progress = part_ramp[i].progress = 1.0f;
      cc_ramp[i].from = cc_ramp[i].to = 1.0f;
      cc_ramp[i].block_progress = cc_ramp[i].progress = 1.0f;
    }
    master_ramp.from = master_ramp.to = TargetMaster();
    master_ramp.block_progress = master_ramp.progress = 1.0f;
    return;
  }
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    Ramp &ramp = part_ramp[i];
    float target = TargetGain(i);
    if (target != ramp.to) {
      ramp.from = ramp.value();
      ramp.to = target;
      ramp.progress = 0.0f;
    }
    ramp.advance(advance);
  }
  float mtarget = TargetMaster();
  if (mtarget != master_ramp.to) {
    master_ramp.from = master_ramp.value();
    master_ramp.to = mtarget;
    master_ramp.progress = 0.0f;
  }
  master_ramp.advance(advance);
}

// Begins/advances the CC factor ramp for one part after its MIDI has been
// processed for this block.
void msfaMixerUpdateCc(int channel, uint8_t cc7, uint8_t cc11, int n_frames) {
  if (channel < 0 || channel >= MSFA_MAX_PARTS) {
    return;
  }
  cc_seen7[channel] = cc7;
  cc_seen11[channel] = cc11;
  float target = (cc7 / 127.0f) * (cc11 / 127.0f);
  Ramp &ramp = cc_ramp[channel];
  if (target != ramp.to) {
    ramp.from = ramp.value();
    ramp.to = target;
    ramp.progress = 0.0f;
  }
  ramp.advance((float)n_frames * ramp_step_per_sample);
}

float msfaMixerRampStepPerSample(void) {
  return ramp_step_per_sample;
}

float msfaMixerPartProgress(int channel) {
  return part_ramp[channel].block_progress;
}

float msfaMixerCcProgress(int channel) {
  return cc_ramp[channel].block_progress;
}

float msfaMixerMasterProgress(void) {
  return master_ramp.block_progress;
}

float msfaMixerPartGainFrom(int channel) {
  return part_ramp[channel].from;
}

float msfaMixerPartGainTo(int channel) {
  return part_ramp[channel].to;
}

float msfaMixerPartGain(int channel) {
  if (channel < 0 || channel >= MSFA_MAX_PARTS) {
    return 0.0f;
  }
  return part_ramp[channel].value();
}

float msfaMixerCcFrom(int channel) {
  return cc_ramp[channel].from;
}

float msfaMixerCcTo(int channel) {
  return cc_ramp[channel].to;
}

float msfaMixerMasterGainFrom(void) {
  return master_ramp.from;
}

float msfaMixerMasterGainTo(void) {
  return master_ramp.to;
}

float msfaMixerMasterGain(void) {
  return master_ramp.value();
}

void msfaMixerRecordPartPeak(int channel, float peak) {
  if (channel < 0 || channel >= MSFA_MAX_PARTS) {
    return;
  }
  RecordMax(m_part_peak[channel], peak);
}

void msfaMixerRecordPreMasterPeak(float peak) {
  RecordMax(m_pre_master, peak);
}

void msfaMixerRecordOutput(float peak, float gain) {
  RecordMax(m_output_peak, peak);
  RecordMin(m_max_gain, gain);
}

void msfaMixerAddFaults(int count) {
  if (count > 0) {
    m_faults.fetch_add((uint32_t)count, std::memory_order_relaxed);
  }
}

void msfaMixerRecordSaturation(int count) {
  if (count > 0) {
    m_saturation.fetch_add((uint32_t)count, std::memory_order_relaxed);
  }
}

void msfaMixerRecordDroppedMessages(int count) {
  if (count > 0) {
    m_dropped.fetch_add((uint32_t)count, std::memory_order_relaxed);
  }
}

int msfaMixerLimiterDelayFrames(void) {
  return limiter != nullptr ? limiter->delay_frames() : 0;
}

int msfaMixerLimiterEnabled(void) {
  return limiter_enabled.load(std::memory_order_relaxed);
}

// Processes one rendered block after master gain has been applied in
// normalized float. Runs the limiter when enabled, measures the output
// peak, converts to int16 with a final safety clamp, and returns the number
// of clamped samples.
int msfaMixerFinalizeBlock(const float *mix, int n, int16_t *out_pcm) {
  const bool limited =
      limiter != nullptr && limiter_enabled.load(std::memory_order_relaxed);
  int clamped = 0;

  if (limited) {
    if ((int)limiter_scratch.size() < n) {
      limiter_scratch.resize(n);
    }
    int faults = limiter->process(mix, n, limiter_scratch.data());
    msfaMixerAddFaults(faults);
    float out_peak = 0.0f;
    for (int i = 0; i < n; i++) {
      float s = limiter_scratch[i];
      float a = fabsf(s);
      if (a > out_peak) {
        out_peak = a;
      }
      if (s > 1.0f) s = 1.0f;
      if (s < -1.0f) s = -1.0f;
      float q = s * 32767.0f;
      if (q > 32767.0f) {
        q = 32767.0f;
        clamped++;
      }
      if (q < -32768.0f) {
        q = -32768.0f;
        clamped++;
      }
      out_pcm[i] = (int16_t)q;
    }
    msfaMixerRecordOutput(out_peak, limiter->current_gain());
  } else {
    float out_peak = 0.0f;
    for (int i = 0; i < n; i++) {
      float s = mix[i];
      float a = fabsf(s);
      if (a > out_peak) {
        out_peak = a;
      }
      if (s > 1.0f) {
        s = 1.0f;
        clamped++;
      }
      if (s < -1.0f) {
        s = -1.0f;
        clamped++;
      }
      out_pcm[i] = (int16_t)(s * 32767.0f);
    }
    msfaMixerRecordOutput(out_peak, 1.0f);
  }
  return clamped;
}
