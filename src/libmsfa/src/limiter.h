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

#ifndef MSFA_LIMITER_H_
#define MSFA_LIMITER_H_

#include <stdint.h>
#include <vector>

/*
 * Mono feed-forward peak limiter with lookahead.
 *
 * The input is delayed D = round(sample_rate * lookahead_ms / 1000) frames.
 * For each incoming sample x, the required gain r = min(1, C / |x|) is
 * scheduled as a linear descent from the currently emitted gain to r over
 * the next D output frames. Overlapping proposals are combined by minimum
 * in a circular array of D+1 gain slots, so the constraint for a peak is in
 * force by the time the peak reaches the output. The emitted gain follows
 * the constraint downward immediately, holds for hold_ms, then releases
 * toward unity with the given release time constant, never above the
 * current constraint.
 *
 * Guarantees:
 *  - Output never exceeds C * |input| beyond the scheduled constraint, i.e.
 *    sustained peaks are held at or below C (minus float rounding).
 *  - Subthreshold audio passes through unchanged after the fixed D-frame
 *    delay, from a fresh state.
 *  - Non-finite input samples are replaced by silence and counted.
 *
 * All state lives in this object; it is safe to keep across callback
 * boundaries and to reset between renders.
 */
class PeakLimiter {
 public:
  PeakLimiter(int sample_rate,
              double ceiling_db = -1.0,
              double lookahead_ms = 1.0,
              double hold_ms = 10.0,
              double release_ms = 120.0);

  // Number of delay frames D.
  int delay_frames() const { return delay_frames_; }

  // Resets delay line and gain state to a fresh engine (gain = unity).
  void reset();

  // Processes n interleaved-free mono samples. out must have room for n
  // samples. Returns the number of non-finite input samples replaced.
  int process(const float *in, int n, float *out);

  // Emits the remaining D delay-line frames as silence-constrained output
  // (flush tail for offline renders). Writes up to delay_frames() samples
  // and returns how many were written.
  int flush(float *out);

  // Current gain (1.0 = unity). Reduction = 1 - gain.
  float current_gain() const { return gain_; }

  // Largest reduction observed since the last reset (linear, 1.0 = none).
  float max_reduction() const { return max_reduction_; }

 private:
  int sample_rate_;
  int delay_frames_;
  int hold_frames_;
  float release_coef_;
  float ceiling_;

  std::vector<float> delay_;   // circular input delay line, D frames
  std::vector<float> slots_;   // D+1 gain-constraint slots, init 1.0

  int dwrite_ = 0;   // next input position in delay_
  int dread_ = 0;    // oldest input position in delay_
  int fill_ = 0;     // valid samples in delay_ (<= D)
  uint32_t frame_ = 0;

  float gain_ = 1.0f;          // gain applied to the sample being emitted
  int hold_left_ = 0;
  float max_reduction_ = 0.0f;
  uint64_t fault_count_ = 0;
};

#endif  // MSFA_LIMITER_H_