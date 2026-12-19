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

/*
 * Internal (C++) interface between the engine and the mixer runtime.
 * Not part of the public C ABI in libmsfa.h; do not expose to FFI.
 *
 * Threading contract: everything below except the msfaMixerRecord* and
 * msfaMixerAddFaults functions is called only from the audio callback.
 */

#ifndef MSFA_MIXER_RUNTIME_H_
#define MSFA_MIXER_RUNTIME_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Per-sample progress increment for ~5 ms ramps. */
float msfaMixerRampStepPerSample(void);

/* Progress at the start of the current render block. */
float msfaMixerPartProgress(int channel);
float msfaMixerCcProgress(int channel);
float msfaMixerMasterProgress(void);

/* Ramp endpoints for per-sample interpolation in the render loop. */
float msfaMixerPartGainFrom(int channel);
float msfaMixerPartGainTo(int channel);
float msfaMixerCcFrom(int channel);
float msfaMixerCcTo(int channel);
float msfaMixerMasterGainFrom(void);
float msfaMixerMasterGainTo(void);

/* Current (end-of-ramp) values; safe for tests and diagnostics. */
float msfaMixerPartGain(int channel);
float msfaMixerMasterGain(void);

/* Records the part's current CC7/CC11 and advances its gain ramp. */
void msfaMixerUpdateCc(int channel, uint8_t cc7, uint8_t cc11, int n_frames);

/* Meters / counters (thread-safe). */
void msfaMixerRecordPartPeak(int channel, float peak);
void msfaMixerRecordPreMasterPeak(float peak);
void msfaMixerRecordOutput(float peak, float gain);
void msfaMixerAddFaults(int count);
void msfaMixerRecordSaturation(int count);
void msfaMixerRecordDroppedMessages(int count);

int msfaMixerLimiterDelayFrames(void);
int msfaMixerLimiterEnabled(void);

/* Applies protection (when enabled) and converts a normalized float block
 * to signed 16-bit PCM. Returns the number of emergency clamped samples. */
int msfaMixerFinalizeBlock(const float *mix, int n, int16_t *out_pcm);

#ifdef __cplusplus
}
#endif

#endif  // MSFA_MIXER_RUNTIME_H_