import 'dart:async';
import 'dart:ffi';
import 'dart:io';

import 'package:ffi/ffi.dart' as ffi;

export 'msfa_plugin_bindings_generated.dart' show MSFA_MAX_PARTS;

import 'msfa_plugin_bindings_generated.dart';
import 'msfa_plugin_bindings_v2.dart';

export 'msfa_plugin_bindings_v2.dart'
    show MsfaMetersSnapshot, msfaMixerAbiVersionExpected;

const String _libName = 'msfa_plugin';

/// The FFI bindings to the v2 mixer/meter ABI.
MsfaMixerV2Bindings get _mixerBindings => MsfaMixerV2Bindings(_dylib);

/// The bindings to the native functions in [_dylib].
MsfaPluginBindings get _bindings => MsfaPluginBindings(_dylib);

/// The dynamic library in which the symbols for [MsfaPluginBindings] can be found.
final DynamicLibrary _dylib = () {
  if (Platform.isMacOS || Platform.isIOS) {
    return DynamicLibrary.open('$_libName.framework/$_libName');
  }
  if (Platform.isAndroid || Platform.isLinux) {
    return DynamicLibrary.open('lib$_libName.so');
  }
  if (Platform.isWindows) {
    return DynamicLibrary.open('$_libName.dll');
  }
  throw UnsupportedError('Unknown platform: ${Platform.operatingSystem}');
}();

/// Per-channel mixer controller.
///
/// Provides volume and mute controls for each of the 16 synth parts,
/// plus a global master volume control.
class Mixer {
  /// Set volume for a specific channel (0–127, default 100).
  void setChannelVolume(int channel, int volume) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return;
    MSFAPlugin.bindings.mixerSetChannelVolumeFFI(
      channel,
      volume.clamp(0, 127),
    );
  }

  /// Mute/unmute a specific channel.
  void setChannelMute(int channel, bool muted) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return;
    MSFAPlugin.bindings.mixerSetChannelMuteFFI(channel, muted);
  }

  /// Set master volume (0–127, default 127).
  void setMasterVolume(int volume) {
    MSFAPlugin.bindings.mixerSetMasterVolumeFFI(volume.clamp(0, 127));
  }

  /// Get current channel volume (returns 0–127).
  int getChannelVolume(int channel) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return 0;
    return MSFAPlugin.bindings.mixerGetChannelVolumeFFI(channel);
  }

  /// Get current channel mute state.
  bool getChannelMute(int channel) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return false;
    return MSFAPlugin.bindings.mixerGetChannelMuteFFI(channel) != 0;
  }

  /// Get current master volume (returns 0–127).
  int getMasterVolume() {
    return MSFAPlugin.bindings.mixerGetMasterVolumeFFI();
  }
}

/// Distinct engine result codes beyond those in the generated bindings.
class MsfaResult {
  static const int invalidArgs = -3;
  static const int alreadyRunning = -4;
  static const int startFailed = -5;
}

/// Mixer target readback (the values the engine will ramp toward, not the
/// ramped audio gain itself).
class MixerTargets {
  final int master;
  final List<int> volumes;
  final List<bool> mutes;

  MixerTargets(this.master, this.volumes, this.mutes);
}

/// Measured audio levels published by the engine.
class MsfaMeters {
  final int sampleRate;
  final List<double> partPeak;
  final double preMasterPeak;
  final double outputPeak;

  /// Max limiter gain observed in the interval (1.0 = no reduction).
  final double maxGain;
  final int saturationCount;
  final int faultCount;
  final int droppedMessages;
  final bool limiterActive;
  final List<int> cc7;
  final List<int> cc11;
  final int controlRevision;

  MsfaMeters({
    required this.sampleRate,
    required this.partPeak,
    required this.preMasterPeak,
    required this.outputPeak,
    required this.maxGain,
    required this.saturationCount,
    required this.faultCount,
    required this.droppedMessages,
    required this.limiterActive,
    required this.cc7,
    required this.cc11,
    required this.controlRevision,
  });

  factory MsfaMeters.fromSnapshot(MsfaMetersSnapshot s) {
    return MsfaMeters(
      sampleRate: s.sample_rate,
      partPeak: List<double>.generate(
          MSFA_MAX_PARTS, (i) => s.part_peak[i].toDouble()),
      preMasterPeak: s.pre_master_peak,
      outputPeak: s.output_peak,
      maxGain: s.max_reduction,
      saturationCount: s.saturation_count,
      faultCount: s.fault_count,
      droppedMessages: s.dropped_messages,
      limiterActive: s.limiter_active != 0,
      cc7: List<int>.generate(MSFA_MAX_PARTS, (i) => s.cc7[i]),
      cc11: List<int>.generate(MSFA_MAX_PARTS, (i) => s.cc11[i]),
      controlRevision: s.control_revision,
    );
  }
}

/// v2 mixer controller: atomic targets, optional squared taper, coherent
/// full-state publication, target readback and measured levels.
class MixerV2 {
  MixerV2._();

  static int abiVersion() => _mixerBindings.msfaMixerAbiVersion();

  /// Opt-in rendering configuration. Both default off in the native library
  /// (legacy behavior); Droid Synth MT enables both.
  void configure({bool squaredTaper = true, bool limiterEnabled = true}) {
    _mixerBindings.msfaMixerV2Configure(
        squaredTaper ? 1 : 0, limiterEnabled ? 1 : 0);
  }

  /// Publishes a complete mixer state as one coherent snapshot.
  /// [volumes] and [mutes] must have MSFA_MAX_PARTS entries.
  /// When [instant] is true the engine snaps instead of ramping (use for
  /// restoring saved levels before first playback).
  void apply({
    required int master,
    required List<int> volumes,
    required List<bool> mutes,
    bool instant = false,
  }) {
    if (volumes.length != MSFA_MAX_PARTS || mutes.length != MSFA_MAX_PARTS) {
      throw ArgumentError('volumes/mutes must have $MSFA_MAX_PARTS entries');
    }
    final volPtr = ffi.malloc.allocate<Uint8>(MSFA_MAX_PARTS);
    final mutePtr = ffi.malloc.allocate<Uint8>(MSFA_MAX_PARTS);
    try {
      for (int i = 0; i < MSFA_MAX_PARTS; i++) {
        volPtr[i] = volumes[i].clamp(0, 127);
        mutePtr[i] = mutes[i] ? 1 : 0;
      }
      final result = _mixerBindings.msfaMixerV2Apply(
          master.clamp(0, 127), volPtr, mutePtr, instant ? 1 : 0);
      if (result != 0) {
        throw StateError('msfaMixerV2Apply failed with code $result');
      }
    } finally {
      ffi.malloc.free(volPtr);
      ffi.malloc.free(mutePtr);
    }
  }

  void setChannelVolume(int channel, int volume) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return;
    _mixerBindings.msfaMixerV2SetChannelVolume(channel, volume.clamp(0, 127));
  }

  void setChannelMute(int channel, bool muted) {
    if (channel < 0 || channel >= MSFA_MAX_PARTS) return;
    _mixerBindings.msfaMixerV2SetChannelMute(channel, muted ? 1 : 0);
  }

  void setMasterVolume(int volume) {
    _mixerBindings.msfaMixerV2SetMasterVolume(volume.clamp(0, 127));
  }

  /// Reads back all 33 published targets.
  MixerTargets getTargets() {
    final masterPtr = ffi.malloc.allocate<Uint8>(1);
    final volPtr = ffi.malloc.allocate<Uint8>(MSFA_MAX_PARTS);
    final mutePtr = ffi.malloc.allocate<SignedChar>(MSFA_MAX_PARTS);
    try {
      final written =
          _mixerBindings.msfaMixerV2GetTargets(masterPtr, volPtr, mutePtr);
      if (written != 1 + 2 * MSFA_MAX_PARTS) {
        throw StateError('msfaMixerV2GetTargets wrote $written controls');
      }
      return MixerTargets(
        masterPtr[0],
        List<int>.generate(MSFA_MAX_PARTS, (i) => volPtr[i]),
        List<bool>.generate(MSFA_MAX_PARTS, (i) => mutePtr[i] != 0),
      );
    } finally {
      ffi.malloc.free(masterPtr);
      ffi.malloc.free(volPtr);
      ffi.malloc.free(mutePtr);
    }
  }

  /// Reads measured levels and resets the interval accumulators.
  MsfaMeters getMeters() {
    final ptr = ffi.malloc.allocate<MsfaMetersSnapshot>(1);
    try {
      ptr.ref.size = sizeOf<MsfaMetersSnapshot>();
      final result = _mixerBindings.msfaGetMeters(ptr);
      if (result != 0) {
        throw StateError('msfaGetMeters failed with code $result');
      }
      return MsfaMeters.fromSnapshot(ptr.ref);
    } finally {
      ffi.malloc.free(ptr);
    }
  }

  int get controlRevision => _mixerBindings.msfaMixerControlRevision();
}

class MSFAPlugin implements Finalizable {
  static final _finalizer = NativeFinalizer(_bindings.addresses.shutdownEngine.cast());

  /// The FFI bindings instance.
  static final bindings = _bindings;

  /// Used to prevent double close and usage after close.
  bool _shutdown = false;

  /// Per-channel mixer controller.
  late final Mixer mixer = Mixer();

  /// v2 mixer controller (atomic targets, squared taper, meters).
  late final MixerV2 mixerV2 = MixerV2._();

  Future<bool> init() async {
    final result = _bindings.initEngine();
    return result == msfa_result.MSFA_SUCCESS;
  }

  void createSynth() {
    _bindings.createSynth();
  }

  void sendMidi(List<int> list) {
    Pointer<Uint8> buf = ffi.malloc.allocate<Uint8>(list.length);
    for (int i = 0; i < list.length; i++) {
      buf[i] = list[i];
    }
    bindings.sendMidi(buf.cast(), list.length);
    ffi.malloc.free(buf);
  }

  void sendMidiToChannel(int channel, List<int> list) {
    Pointer<Uint8> buf = ffi.malloc.allocate<Uint8>(list.length);
    for (int i = 0; i < list.length; i++) {
      buf[i] = list[i];
    }
    bindings.sendMidiToChannel(channel, buf.cast(), list.length);
    ffi.malloc.free(buf);
  }

  void shutDown() {
    if (_shutdown) {
      return;
    }
    _shutdown = true;
    _finalizer.detach(this);
    _bindings.shutdownEngine();
  }

  void shutDownIsolate() {}
}
