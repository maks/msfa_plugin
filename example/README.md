# msfa_plugin Example

Demonstrates how to use the **msfa_plugin** with its full **Mixer API** for 16 multitimbral parts.

## What This Example Demonstrates

### 1. Engine Initialization & Multi-Part Setup

```dart
final plugin = MSFAPlugin();

// Initialize the native engine
final ready = await plugin.init();

// Create 16 synth parts (channel 0 is created by default)
for (int i = 1; i < 16; i++) {
  plugin.createSynth();
}
```

### 2. Per-Channel Mixer Controls

Each of the 16 parts has independent volume and mute:

```dart
// Set volume for channel 3 (0–127, MIDI-style)
plugin.mixer.setChannelVolume(3, 100);

// Mute/unmute channel 3
plugin.mixer.setChannelMute(3, true);   // mute
plugin.mixer.setChannelMute(3, false);  // unmute

// Read back current state
int volume = plugin.mixer.getChannelVolume(3);
bool muted = plugin.mixer.getChannelMute(3);
```

### 3. Master Volume

```dart
// Set global master volume (0–127, default 127)
plugin.mixer.setMasterVolume(115);

// Read back
int masterVol = plugin.mixer.getMasterVolume();
```

### 4. Sending MIDI to Specific Channels

```dart
// Send Note On to channel 5
plugin.sendMidiToChannel(5, [0x94, 60, 100]); // channel=5, note=C4, velocity=100

// Send Note Off to channel 5
plugin.sendMidiToChannel(5, [0x84, 60, 0]);
```

### 5. Common Volume/Mute Patterns

```dart
// Set up a "band" mix:
// Drums on CH 10 (full volume), Bass on CH 2 (70%),
// Lead on CH 1 (90%), Mute CH 7

plugin.mixer.setChannelVolume(9, 127);  // Drums: max
plugin.mixer.setChannelVolume(1, 89);   // Bass: ~70%
plugin.mixer.setChannelVolume(0, 115);  // Lead: ~90%
plugin.mixer.setChannelMute(6, true);   // Mute unused channel

plugin.mixer.setMasterVolume(110);      // Master safety margin
```

## Running the Example

```bash
cd ref/msfa_plugin/example
flutter run
```

The example app provides:
- **16 channel strips** showing volume level and mute state
- **Virtual piano** to play notes on the selected channel
- **Mixer panel** (tap the tune icon) for full per-channel volume sliders
- **Play/Stop** buttons to demo chords on each channel
