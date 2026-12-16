#ifndef __LIBMSFA_H
#define __LIBMSFA_H

#include <stdint.h>
#include <stdbool.h>

#define MSFA_MAX_PARTS 16

typedef enum
{
    MSFA_SUCCESS  =  0,
    MSFA_ERROR    = -1,  /* A generic error. */
    MSFA_AUDIO_OPEN_FAILED = -2,
    MSFA_AUDIO_START_FAILED = -2,
    MSFA_ERROR_INVALID_ARGS = -3,
    MSFA_ERROR_ALREADY_RUNNING = -4,
    MSFA_AUDIO_START_FAILED_V2 = -5,
} msfa_result;

/* Version of the v2 mixer/meter C ABI exposed below. Bump when the layout
 * or semantics of the v2 entry points change. Clients must query this before
 * initializing audio. */
#define MSFA_MIXER_ABI_VERSION 2

/* Snapshot of measured audio levels, published by the audio thread and read
 * from the UI thread. All peaks are linear amplitude (1.0 = full scale);
 * peaks above 1.0 indicate an over-range input before protection.
 * Interval maxima accumulate between reads and are cleared by msfaGetMeters.
 * The caller must set `size` to sizeof(MsfaMetersSnapshot) before the call;
 * a larger caller-provided struct is forward compatible. */
typedef struct {
    uint32_t size;                  /* in: caller-provided struct size */
    uint32_t sample_rate;
    float part_peak[MSFA_MAX_PARTS];   /* per-part peak after fader, CC and mute */
    float pre_master_peak;          /* mix peak after master, before protection */
    float output_peak;              /* final output peak after protection */
    float max_reduction;            /* max limiter gain (1.0 = no reduction) */
    uint32_t saturation_count;      /* final int16 clamp events (unexpected) */
    uint32_t fault_count;           /* non-finite samples replaced by silence */
    uint32_t dropped_messages;      /* MIDI messages rejected (queue full) */
    uint32_t limiter_active;        /* reduction observed in this interval */
    uint32_t cc7[MSFA_MAX_PARTS];   /* current channel volume controller per part */
    uint32_t cc11[MSFA_MAX_PARTS];  /* current expression controller per part */
    uint32_t control_revision;      /* increments on every published control edit */
} MsfaMetersSnapshot;

typedef struct {
    volatile uint8_t volume;       // 0-127, default 100
    volatile bool    muted;        // false = unmuted, default false
} MsfaMixerChannel;

typedef struct {
    volatile uint8_t master_volume; // 0-127, default 127
    MsfaMixerChannel channels[MSFA_MAX_PARTS];
} MsfaMixer;

#ifdef __cplusplus
extern "C" {
#endif

extern MsfaMixer g_mixer;
extern uint16_t engine_id_count;

// Mixer initialization
void mixerInit(MsfaMixer *mixer);

// Per-channel volume: value 0-127
void mixerSetChannelVolume(MsfaMixer *mixer, uint8_t channel, uint8_t volume);

// Per-channel mute: true = muted
void mixerSetChannelMute(MsfaMixer *mixer, uint8_t channel, bool muted);

// Master volume: value 0-127
void mixerSetMasterVolume(MsfaMixer *mixer, uint8_t volume);

// Get current channel volume (for Flutter UI sync)
uint8_t mixerGetChannelVolume(const MsfaMixer *mixer, uint8_t channel);

// Get current channel mute state
bool mixerGetChannelMute(const MsfaMixer *mixer, uint8_t channel);

// Get current master volume
uint8_t mixerGetMasterVolume(const MsfaMixer *mixer);

// FFI-exposed mixer setters (no mixer pointer needed — uses global)
void mixerSetChannelVolumeFFI(uint8_t channel, uint8_t volume);
void mixerSetChannelMuteFFI(uint8_t channel, bool muted);
void mixerSetMasterVolumeFFI(uint8_t volume);

// FFI-exposed mixer getters (no mixer pointer needed — uses global)
uint8_t mixerGetChannelVolumeFFI(uint8_t channel);
int mixerGetChannelMuteFFI(uint8_t channel);
uint8_t mixerGetMasterVolumeFFI();

/* ------------------------------------------------------------------ */
/* v2 mixer ABI: atomic targets, optional squared taper, ramps,        */
/* peak limiter and measured levels. Legacy entry points above keep    */
/* their linear behavior for existing clients.                          */
/* ------------------------------------------------------------------ */

/* Returns MSFA_MIXER_ABI_VERSION. Query before opening audio. */
int msfaMixerAbiVersion(void);

/* Opt-in configuration for this library's rendering path.
 * squared_taper: apply gain = (value/127)^2 instead of value/127.
 * limiter_enabled: run the -1 dBFS feed-forward peak limiter after master.
 * Both default to off (legacy behavior) until a client opts in. */
void msfaMixerV2Configure(int squared_taper, int limiter_enabled);

/* Publish a complete mixer state as one coherent snapshot. `mutes` is a
 * 16-element array of 0/1. When `instant` is nonzero, current gains snap to
 * the new targets (used to restore saved levels before first playback);
 * otherwise targets ramp over ~5 ms. Returns 0 on success, -1 on invalid
 * arguments. */
int msfaMixerV2Apply(uint8_t master,
                     const uint8_t *channel_volumes,
                     const uint8_t *channel_mutes,
                     int instant);

/* Individual setters; values are validated and clamped to 0-127. */
void msfaMixerV2SetChannelVolume(uint8_t channel, uint8_t volume);
void msfaMixerV2SetChannelMute(uint8_t channel, int muted);
void msfaMixerV2SetMasterVolume(uint8_t volume);

/* Target readback (not the ramped audio gain). Any output pointer may be
 * NULL. Returns the number of controls written. */
int msfaMixerV2GetTargets(uint8_t *master,
                          uint8_t *channel_volumes,
                          int8_t *channel_mutes);

/* Monotonic counter, incremented once per published control edit. */
uint32_t msfaMixerControlRevision(void);

/* Maps a 0-127 fader value to linear amplitude gain using the selected
 * curve: squared taper (value/127)^2 when `squared`, else linear value/127.
 * Exposed for tests and UI label math. */
float msfaMixerValueToGain(int value, int squared);

/* Delay frames (D) configured on the output limiter, or 0 when no limiter
 * runtime has been initialized. Exposed for offline render tests. */
int msfaMixerLimiterDelayFrames(void);

/* Copies current measured levels into `snapshot` (caller sets `size`) and
 * resets the interval accumulators. Returns 0 on success, -1 on invalid
 * arguments. Safe to call from any thread. */
int msfaGetMeters(MsfaMetersSnapshot *snapshot);

/* ---- audio-thread runtime (used internally by the engine) ---- */
void msfaMixerRuntimeInit(double sample_rate);
void msfaMixerRuntimeReset(void);
/* Ramps per-part and master gains toward targets for one callback. */
void msfaMixerUpdateGains(int n_frames);
/* Current smoothed amplitude gain for a part (fader * taper * mute). */
float msfaMixerPartGain(int channel);
/* Current smoothed master amplitude gain. */
float msfaMixerMasterGain(void);
/* Records per-part / pre-master / output interval maxima. */
void msfaMixerRecordPartPeak(int channel, float peak);
void msfaMixerRecordPreMasterPeak(float peak);
void msfaMixerRecordOutput(float peak, float gain);
void msfaMixerRecordSaturation(int count);
void msfaMixerRecordDroppedMessages(int count);

    msfa_result initEngine();
    void createSynth();
    void sendMidi(const uint8_t *bytes, int size);
    void sendMidiToChannel(uint8_t channel, const uint8_t *bytes, int size);
    void shutdownEngine();

#ifdef __cplusplus
}
#endif

#endif  // __LIBMSFA_H