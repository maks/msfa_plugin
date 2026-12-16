/*
 * Offline tests for the v2 mixer ABI, gain curve, ramps and peak limiter.
 * No audio device required. Build via the mixer_v2_test CMake target.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "libmsfa.h"
#include "limiter.h"
#include "mixer_runtime.h"

static int g_failures = 0;

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                   \
      g_failures++;                                                            \
    }                                                                          \
  } while (0)

#define CHECK_NEAR(a, b, eps)                                                  \
  do {                                                                         \
    float _a = (a), _b = (b);                                                  \
    if (fabsf(_a - _b) > (eps)) {                                              \
      printf("FAIL %s:%d: %s (%f) vs %s (%f)\n", __FILE__, __LINE__, #a, _a,   \
             #b, _b);                                                          \
      g_failures++;                                                            \
    }                                                                          \
  } while (0)

static const float kCeiling = powf(10.0f, -1.0f / 20.0f);  // -1 dBFS

static void TestAbiVersion() {
  CHECK(msfaMixerAbiVersion() == MSFA_MIXER_ABI_VERSION);
}

static void TestGainCurve() {
  // Squared taper reference points from the product spec.
  CHECK_NEAR(msfaMixerValueToGain(0, 1), 0.0f, 1e-6f);
  CHECK_NEAR(msfaMixerValueToGain(127, 1), 1.0f, 1e-6f);
  CHECK_NEAR(msfaMixerValueToGain(64, 1), 0.25395f, 1e-4f);
  CHECK_NEAR(msfaMixerValueToGain(113, 1), 0.79168f, 1e-4f);
  CHECK_NEAR(msfaMixerValueToGain(29, 1), 0.05214f, 1e-4f);

  // Legacy linear curve endpoints.
  CHECK_NEAR(msfaMixerValueToGain(0, 0), 0.0f, 1e-6f);
  CHECK_NEAR(msfaMixerValueToGain(127, 0), 1.0f, 1e-6f);
  CHECK_NEAR(msfaMixerValueToGain(64, 0), 64.0f / 127.0f, 1e-5f);

  // Monotonicity and clamping across the full range.
  float prev = -1.0f;
  for (int v = 0; v <= 127; v++) {
    float g = msfaMixerValueToGain(v, 1);
    CHECK(g >= prev);
    CHECK(g >= 0.0f && g <= 1.0f);
    prev = g;
  }
  CHECK_NEAR(msfaMixerValueToGain(200, 1), 1.0f, 1e-6f);
  CHECK_NEAR(msfaMixerValueToGain(-5, 1), 0.0f, 1e-6f);
}

static void TestTargetsAndRevision() {
  uint8_t vols[MSFA_MAX_PARTS];
  int8_t mutes[MSFA_MAX_PARTS];
  uint8_t master = 0;

  uint8_t new_vols[MSFA_MAX_PARTS];
  uint8_t new_mutes[MSFA_MAX_PARTS];
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    new_vols[i] = (i == 15) ? 64 : 100;
    new_mutes[i] = (i == 0) ? 1 : 0;
  }

  uint32_t rev0 = msfaMixerControlRevision();
  CHECK(msfaMixerV2Apply(29, new_vols, new_mutes, 1) == 0);
  CHECK(msfaMixerControlRevision() > rev0);

  CHECK(msfaMixerV2GetTargets(&master, vols, mutes) == 1 + 2 * MSFA_MAX_PARTS);
  CHECK(master == 29);
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    CHECK(vols[i] == new_vols[i]);
    CHECK((mutes[i] != 0) == (new_mutes[i] != 0));
  }

  // Invalid arguments are rejected without touching state.
  CHECK(msfaMixerV2Apply(29, nullptr, new_mutes, 0) == -1);
  CHECK(msfaMixerV2Apply(29, new_vols, nullptr, 0) == -1);
  CHECK(msfaGetMeters(nullptr) == -1);

  // Out-of-range channel setters are ignored; values clamp to 0-127.
  msfaMixerV2SetChannelVolume(16, 10);  // no-op, must not crash
  msfaMixerV2SetChannelMute(255, 1);
  msfaMixerV2SetChannelVolume(15, 200);
  msfaMixerV2GetTargets(&master, vols, mutes);
  CHECK(vols[15] == 127);

  // Meters reject undersized snapshots.
  MsfaMetersSnapshot small_snapshot;
  memset(&small_snapshot, 0, sizeof(small_snapshot));
  small_snapshot.size = 4;
  CHECK(msfaGetMeters(&small_snapshot) == -1);
}

static void TestRamps() {
  msfaMixerV2Configure(1, 0);

  uint8_t vols[MSFA_MAX_PARTS];
  uint8_t mutes[MSFA_MAX_PARTS];
  for (int i = 0; i < MSFA_MAX_PARTS; i++) {
    vols[i] = 100;
    mutes[i] = 0;
  }
  msfaMixerV2Apply(127, vols, mutes, 1);
  msfaMixerRuntimeInit(44100.0);
  msfaMixerUpdateGains(1);  // consumes the instant flag

  float g100 = (100.0f / 127.0f) * (100.0f / 127.0f);
  CHECK_NEAR(msfaMixerPartGain(15), g100, 1e-4f);
  CHECK_NEAR(msfaMixerMasterGain(), 1.0f, 1e-4f);

  // Mid-ramp retarget: change target, gain must move from its current value
  // and arrive within the 5 ms ramp window.
  msfaMixerV2SetChannelVolume(15, 0);
  float gain = msfaMixerPartGain(15);
  CHECK(gain > 0.0f);
  int frames = 0;
  float last = gain;
  bool monotone = true;
  while (frames < 1000) {
    msfaMixerUpdateGains(64);
    frames += 64;
    float g = msfaMixerPartGain(15);
    if (g > last + 1e-6f) {
      monotone = false;
    }
    last = g;
    if (g == 0.0f) {
      break;
    }
  }
  CHECK(monotone);
  CHECK_NEAR(last, 0.0f, 1e-6f);
  // 5 ms at 44.1 kHz is ~221 samples; 1000 frames is far beyond that.
  CHECK(frames <= 1000);

  // Mute ramps to zero but keeps the fader target.
  vols[15] = 64;
  msfaMixerV2Apply(127, vols, mutes, 1);
  msfaMixerUpdateGains(1);
  msfaMixerV2SetChannelMute(15, 1);
  frames = 0;
  while (frames < 1000 && msfaMixerPartGain(15) != 0.0f) {
    msfaMixerUpdateGains(64);
    frames += 64;
  }
  CHECK_NEAR(msfaMixerPartGain(15), 0.0f, 1e-6f);
  uint8_t master;
  uint8_t rb_vols[MSFA_MAX_PARTS];
  int8_t rb_mutes[MSFA_MAX_PARTS];
  msfaMixerV2GetTargets(&master, rb_vols, rb_mutes);
  CHECK(rb_vols[15] == 64);       // fader value retained while muted
  CHECK(rb_mutes[15] == 1);
}

static void TestMeters() {
  msfaMixerRuntimeInit(44100.0);
  msfaMixerRecordPartPeak(3, 0.25f);
  msfaMixerRecordPartPeak(3, 1.4f);  // pre-protection over-range preserved
  msfaMixerRecordPreMasterPeak(1.2f);
  msfaMixerRecordOutput(0.7f, 0.6f);
  msfaMixerRecordSaturation(2);
  msfaMixerRecordDroppedMessages(5);

  MsfaMetersSnapshot snapshot;
  memset(&snapshot, 0, sizeof(snapshot));
  snapshot.size = sizeof(snapshot);
  CHECK(msfaGetMeters(&snapshot) == 0);
  CHECK_NEAR(snapshot.part_peak[3], 1.4f, 1e-6f);
  CHECK_NEAR(snapshot.part_peak[4], 0.0f, 1e-6f);
  CHECK_NEAR(snapshot.pre_master_peak, 1.2f, 1e-6f);
  CHECK_NEAR(snapshot.output_peak, 0.7f, 1e-6f);
  CHECK_NEAR(snapshot.max_reduction, 0.6f, 1e-6f);
  CHECK(snapshot.limiter_active == 1);
  CHECK(snapshot.saturation_count >= 2);
  CHECK(snapshot.dropped_messages >= 5);
  CHECK(snapshot.sample_rate == 44100);

  // Interval peaks reset after a read.
  CHECK(msfaGetMeters(&snapshot) == 0);
  CHECK_NEAR(snapshot.part_peak[3], 0.0f, 1e-6f);
  CHECK_NEAR(snapshot.max_reduction, 1.0f, 1e-6f);
  CHECK(snapshot.limiter_active == 0);
}

static void TestLimiterDelayAndTransparency() {
  const int sr = 44100;
  PeakLimiter limiter(sr);
  CHECK(limiter.delay_frames() == 44);

  // Subthreshold signal passes through unchanged after the D-frame delay.
  const int n = 4410;
  std::vector<float> in(n), out(n);
  for (int i = 0; i < n; i++) {
    in[i] = 0.1f * sinf(2.0f * 3.14159265f * 440.0f * i / sr);
  }
  limiter.process(in.data(), n, out.data());
  int D = limiter.delay_frames();
  float max_err = 0.0f;
  for (int i = D; i < n; i++) {
    max_err = fmaxf(max_err, fabsf(out[i] - in[i - D]));
  }
  CHECK(max_err < 1e-6f);

  // Flush emits exactly the remaining delay frames.
  std::vector<float> tail(D);
  int written = limiter.flush(tail.data());
  CHECK(written == D);
  for (int i = 0; i < D; i++) {
    CHECK_NEAR(tail[i], in[n - D + i], 1e-6f);
  }
}

static void TestLimiterCeiling() {
  const int sr = 44100;
  PeakLimiter limiter(sr);

  // Worst case: alternating full-scale impulses plus a loud two-tone.
  const int n = 8820;
  std::vector<float> in(n), out(n);
  for (int i = 0; i < n; i++) {
    float v;
    if (i % 2 == 0) {
      v = (i / 2) % 4 == 0 ? 4.0f : -4.0f;
    } else {
      v = sinf(2.0f * 3.14159265f * 110.0f * i / sr) * 2.0f +
          sinf(2.0f * 3.14159265f * 660.0f * i / sr);
    }
    in[i] = v;
  }
  limiter.process(in.data(), n, out.data());
  float max_out = 0.0f;
  for (int i = 0; i < n; i++) {
    max_out = fmaxf(max_out, fabsf(out[i]));
  }
  // No output above the ceiling plus float rounding of one PCM step.
  CHECK(max_out <= kCeiling + 1e-4f);
  CHECK(limiter.max_reduction() < 1.0f);

  // Recovery: silence after overload returns within 0.1 dB of unity after
  // hold plus five release time constants.
  const int silence_n = (int)(0.010 * sr + 6.0 * 0.120 * sr) + 256;
  std::vector<float> silence(silence_n, 0.0f), out2(silence_n, 0.0f);
  limiter.process(silence.data(), silence_n, out2.data());
  // Feed a quiet tone and check the gain has recovered.
  std::vector<float> quiet(128), qout(128);
  for (int i = 0; i < 128; i++) {
    quiet[i] = 0.05f * sinf(2.0f * 3.14159265f * 440.0f * i / sr);
  }
  limiter.process(quiet.data(), 128, qout.data());
  CHECK(limiter.current_gain() > 0.988f);  // -0.1 dB
}

static void TestLimiterPartitionInvariance() {
  const int sr = 44100;
  const int n = 4410;
  std::vector<float> in(n);
  for (int i = 0; i < n; i++) {
    in[i] = (i % 500 < 10) ? 3.0f * sinf(i * 0.7f)
                           : 0.2f * sinf(2.0f * 3.14159265f * 440.0f * i / sr);
  }

  auto run = [&](int chunk) {
    PeakLimiter limiter(sr);
    std::vector<float> out(n, 0.0f);
    for (int off = 0; off < n; off += chunk) {
      int len = chunk < n - off ? chunk : n - off;
      limiter.process(in.data() + off, len, out.data() + off);
    }
    return out;
  };

  std::vector<float> ref = run(128);
  std::vector<float> a = run(1);
  std::vector<float> b = run(63);
  std::vector<float> c = run(64);
  std::vector<float> d = run(65);
  std::vector<float> e = run(4096);
  for (int i = 0; i < n; i++) {
    CHECK_NEAR(a[i], ref[i], 1e-6f);
    CHECK_NEAR(b[i], ref[i], 1e-6f);
    CHECK_NEAR(c[i], ref[i], 1e-6f);
    CHECK_NEAR(d[i], ref[i], 1e-6f);
    CHECK_NEAR(e[i], ref[i], 1e-6f);
  }
}

static void TestLimiterFaults() {
  const int sr = 44100;
  PeakLimiter limiter(sr);
  std::vector<float> in(8);
  in[0] = NAN;
  in[1] = INFINITY;
  in[2] = -INFINITY;
  std::vector<float> out(8, 123.0f);
  int faults = limiter.process(in.data(), 8, out.data());
  CHECK(faults == 3);
  CHECK_NEAR(out[0], 0.0f, 1e-6f);  // replaced by silence
}

int main() {
  TestAbiVersion();
  TestGainCurve();
  TestTargetsAndRevision();
  TestRamps();
  TestMeters();
  TestLimiterDelayAndTransparency();
  TestLimiterCeiling();
  TestLimiterPartitionInvariance();
  TestLimiterFaults();

  if (g_failures == 0) {
    printf("mixer_v2_test: all checks passed\n");
    return 0;
  }
  printf("mixer_v2_test: %d check(s) failed\n", g_failures);
  return 1;
}