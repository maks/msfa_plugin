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

#include "limiter.h"

#include <cmath>
#include <cstring>

PeakLimiter::PeakLimiter(int sample_rate,
                         double ceiling_db,
                         double lookahead_ms,
                         double hold_ms,
                         double release_ms)
    : sample_rate_(sample_rate > 0 ? sample_rate : 44100),
      delay_frames_((int)llround(sample_rate * lookahead_ms / 1000.0)),
      hold_frames_((int)llround(sample_rate * hold_ms / 1000.0)),
      release_coef_((float)exp(-1.0 / (sample_rate * release_ms / 1000.0))),
      ceiling_((float)pow(10.0, ceiling_db / 20.0)) {
  if (delay_frames_ < 0) {
    delay_frames_ = 0;
  }
  delay_.assign(delay_frames_ > 0 ? delay_frames_ : 1, 0.0f);
  slots_.assign(delay_frames_ + 1, 1.0f);
}

void PeakLimiter::reset() {
  std::fill(delay_.begin(), delay_.end(), 0.0f);
  std::fill(slots_.begin(), slots_.end(), 1.0f);
  dwrite_ = 0;
  dread_ = 0;
  fill_ = 0;
  frame_ = 0;
  gain_ = 1.0f;
  hold_left_ = 0;
  max_reduction_ = 0.0f;
  fault_count_ = 0;
}

int PeakLimiter::process(const float *in, int n, float *out) {
  const int D = delay_frames_;
  const int S = D + 1;  // number of gain slots
  const float inv_D = D > 0 ? 1.0f / (float)D : 0.0f;
  int faults = 0;

  for (int i = 0; i < n; i++) {
    float x = in[i];
    if (!std::isfinite(x)) {
      x = 0.0f;
      faults++;
      fault_count_++;
    }

    // Constraint required by the incoming sample.
    float r = 1.0f;
    if (x != 0.0f) {
      float cand = ceiling_ / fabsf(x);
      if (cand < r) {
        r = cand;
      }
    }

    // Gain of the frame being emitted now: start of any scheduled descent.
    const float g_start = gain_;

    // Accumulated constraint for this output frame; consume and reset it.
    const int slot = (int)(frame_ % (uint32_t)S);
    float a = slots_[slot];
    slots_[slot] = 1.0f;
    if (D == 0 && r < a) {
      a = r;  // no lookahead: apply the constraint directly
    }

    // Follow the constraint downward immediately; hold, then release toward
    // unity, never above the current constraint.
    if (a < gain_) {
      gain_ = a;
      hold_left_ = hold_frames_;
    } else if (hold_left_ > 0) {
      hold_left_--;
    } else {
      gain_ += (1.0f - gain_) * release_coef_;
      if (gain_ > a) {
        gain_ = a;
      }
    }
    if (gain_ > 1.0f) {
      gain_ = 1.0f;
    }
    const float reduction = 1.0f - gain_;
    if (reduction > max_reduction_) {
      max_reduction_ = reduction;
    }

    // Emit the delayed sample. With D == 0 the frame is emitted directly.
    // While priming (fill_ < D) the output is silent so the delay is exact.
    float xd;
    if (D == 0) {
      xd = x;
    } else {
      xd = (fill_ == D) ? delay_[dread_] : 0.0f;
    }
    out[i] = xd * gain_;

    // Schedule this sample's constraint over the next D output frames.
    // The endpoint slot (the frame where this sample is emitted) must always
    // receive the exact constraint r; the linear descent proposals between
    // now and then smooth the transition when the gain must come down.
    if (D > 0 && r < 1.0f) {
      const int p_end = (slot + D) % S;
      if (r < slots_[p_end]) {
        slots_[p_end] = r;
      }
      if (r < g_start) {
        const float delta = (r - g_start) * inv_D;
        float prop = g_start;
        for (int k = 1; k <= D; k++) {
          prop += delta;
          const int p = (slot + k) % S;
          if (prop < slots_[p]) {
            slots_[p] = prop;
          }
        }
      }
    }

    // Advance the delay line.
    if (D > 0) {
      delay_[dwrite_] = x;
      dwrite_++;
      if (dwrite_ == D) {
        dwrite_ = 0;
      }
      if (fill_ < D) {
        fill_++;
        dread_ = 0;
      } else {
        dread_++;
        if (dread_ == D) {
          dread_ = 0;
        }
      }
    }

    frame_++;
  }
  return faults;
}

int PeakLimiter::flush(float *out) {
  int written = 0;
  while (fill_ > 0) {
    const float xd = delay_[dread_];
    float r = 1.0f;
    if (xd != 0.0f) {
      float cand = ceiling_ / fabsf(xd);
      if (cand < r) {
        r = cand;
      }
    }
    float g = gain_ < r ? gain_ : r;
    out[written++] = xd * g;
    dread_++;
    if (dread_ == delay_frames_) {
      dread_ = 0;
    }
    fill_--;
  }
  return written;
}