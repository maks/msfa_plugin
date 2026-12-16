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
} msfa_result;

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

    msfa_result initEngine();
    void createSynth();
    void sendMidi(const uint8_t *bytes, int size);
    void sendMidiToChannel(uint8_t channel, const uint8_t *bytes, int size);
    void shutdownEngine();

#ifdef __cplusplus
}
#endif

#endif  // __LIBMSFA_H
