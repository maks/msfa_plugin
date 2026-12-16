// Hand-synced bindings for the v2 mixer/meter ABI declared in
// src/libmsfa/include/libmsfa.h. Kept in a separate file so the ffigen-
// generated msfa_plugin_bindings_generated.dart stays pristine; merge or
// regenerate together when the ffigen toolchain is available.
//
// ignore_for_file: always_specify_types
// ignore_for_file: camel_case_types
// ignore_for_file: non_constant_identifier_names
import 'dart:ffi' as ffi;

/// Mirror of MsfaMetersSnapshot in libmsfa.h. All fields are 4 bytes wide,
/// so the C and Dart layouts match without padding.
class MsfaMetersSnapshot extends ffi.Struct {
  /// in: caller-provided struct size (sizeof of this struct).
  @ffi.Uint32()
  external int size;

  @ffi.Uint32()
  external int sample_rate;

  /// Per-part peak after fader, CC and mute (linear amplitude).
  @ffi.Array.multi([16])
  external ffi.Array<ffi.Float> part_peak;

  /// Mix peak after master, before protection.
  @ffi.Float()
  external double pre_master_peak;

  /// Final output peak after protection.
  @ffi.Float()
  external double output_peak;

  /// Max limiter gain observed (1.0 = no reduction).
  @ffi.Float()
  external double max_reduction;

  @ffi.Uint32()
  external int saturation_count;

  @ffi.Uint32()
  external int fault_count;

  @ffi.Uint32()
  external int dropped_messages;

  @ffi.Uint32()
  external int limiter_active;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Uint32> cc7;

  @ffi.Array.multi([16])
  external ffi.Array<ffi.Uint32> cc11;

  @ffi.Uint32()
  external int control_revision;
}

/// Bindings for the v2 mixer C ABI (msfaMixerAbiVersion, msfaMixerV2*,
/// msfaGetMeters).
class MsfaMixerV2Bindings {
  final ffi.Pointer<T> Function<T extends ffi.NativeType>(String symbolName)
      _lookup;

  MsfaMixerV2Bindings(ffi.DynamicLibrary dynamicLibrary)
      : _lookup = dynamicLibrary.lookup;

  /// Returns MSFA_MIXER_ABI_VERSION (2).
  int msfaMixerAbiVersion() {
    return _msfaMixerAbiVersion();
  }

  late final _msfaMixerAbiVersionPtr =
      _lookup<ffi.NativeFunction<ffi.Int32 Function()>>('msfaMixerAbiVersion');
  late final _msfaMixerAbiVersion =
      _msfaMixerAbiVersionPtr.asFunction<int Function()>();

  void msfaMixerV2Configure(int squaredTaper, int limiterEnabled) {
    return _msfaMixerV2Configure(squaredTaper, limiterEnabled);
  }

  late final _msfaMixerV2ConfigurePtr = _lookup<
      ffi.NativeFunction<
          ffi.Void Function(ffi.Int32, ffi.Int32)>>('msfaMixerV2Configure');
  late final _msfaMixerV2Configure =
      _msfaMixerV2ConfigurePtr.asFunction<void Function(int, int)>();

  /// Publishes a complete mixer state. Returns 0 on success.
  int msfaMixerV2Apply(
    int master,
    ffi.Pointer<ffi.Uint8> channelVolumes,
    ffi.Pointer<ffi.Uint8> channelMutes,
    int instant,
  ) {
    return _msfaMixerV2Apply(master, channelVolumes, channelMutes, instant);
  }

  late final _msfaMixerV2ApplyPtr = _lookup<
      ffi.NativeFunction<
          ffi.Int32 Function(ffi.Uint8, ffi.Pointer<ffi.Uint8>,
              ffi.Pointer<ffi.Uint8>, ffi.Int32)>>('msfaMixerV2Apply');
  late final _msfaMixerV2Apply = _msfaMixerV2ApplyPtr.asFunction<
      int Function(int, ffi.Pointer<ffi.Uint8>, ffi.Pointer<ffi.Uint8>,
          int)>();

  void msfaMixerV2SetChannelVolume(int channel, int volume) {
    return _msfaMixerV2SetChannelVolume(channel, volume);
  }

  late final _msfaMixerV2SetChannelVolumePtr = _lookup<
      ffi.NativeFunction<
          ffi.Void Function(ffi.Uint8, ffi.Uint8)>>('msfaMixerV2SetChannelVolume');
  late final _msfaMixerV2SetChannelVolume = _msfaMixerV2SetChannelVolumePtr
      .asFunction<void Function(int, int)>();

  void msfaMixerV2SetChannelMute(int channel, int muted) {
    return _msfaMixerV2SetChannelMute(channel, muted);
  }

  late final _msfaMixerV2SetChannelMutePtr = _lookup<
      ffi.NativeFunction<ffi.Void Function(ffi.Uint8, ffi.Int32)>>(
      'msfaMixerV2SetChannelMute');
  late final _msfaMixerV2SetChannelMute = _msfaMixerV2SetChannelMutePtr
      .asFunction<void Function(int, int)>();

  void msfaMixerV2SetMasterVolume(int volume) {
    return _msfaMixerV2SetMasterVolume(volume);
  }

  late final _msfaMixerV2SetMasterVolumePtr =
      _lookup<ffi.NativeFunction<ffi.Void Function(ffi.Uint8)>>(
          'msfaMixerV2SetMasterVolume');
  late final _msfaMixerV2SetMasterVolume =
      _msfaMixerV2SetMasterVolumePtr.asFunction<void Function(int)>();

  /// Target readback. Any pointer may be NULL. Returns controls written.
  int msfaMixerV2GetTargets(
    ffi.Pointer<ffi.Uint8> master,
    ffi.Pointer<ffi.Uint8> channelVolumes,
    ffi.Pointer<ffi.SignedChar> channelMutes,
  ) {
    return _msfaMixerV2GetTargets(master, channelVolumes, channelMutes);
  }

  late final _msfaMixerV2GetTargetsPtr = _lookup<
      ffi.NativeFunction<
          ffi.Int32 Function(ffi.Pointer<ffi.Uint8>,
              ffi.Pointer<ffi.Uint8>, ffi.Pointer<ffi.SignedChar>)>>(
      'msfaMixerV2GetTargets');
  late final _msfaMixerV2GetTargets = _msfaMixerV2GetTargetsPtr.asFunction<
      int Function(ffi.Pointer<ffi.Uint8>, ffi.Pointer<ffi.Uint8>,
          ffi.Pointer<ffi.SignedChar>)>();

  int msfaMixerControlRevision() {
    return _msfaMixerControlRevision();
  }

  late final _msfaMixerControlRevisionPtr =
      _lookup<ffi.NativeFunction<ffi.Uint32 Function()>>(
          'msfaMixerControlRevision');
  late final _msfaMixerControlRevision =
      _msfaMixerControlRevisionPtr.asFunction<int Function()>();

  /// Copies measured levels into [snapshot] (size must be set) and resets
  /// interval accumulators. Returns 0 on success.
  int msfaGetMeters(ffi.Pointer<MsfaMetersSnapshot> snapshot) {
    return _msfaGetMeters(snapshot);
  }

  late final _msfaGetMetersPtr = _lookup<
      ffi.NativeFunction<
          ffi.Int32 Function(ffi.Pointer<MsfaMetersSnapshot>)>>(
      'msfaGetMeters');
  late final _msfaGetMeters = _msfaGetMetersPtr.asFunction<
      int Function(ffi.Pointer<MsfaMetersSnapshot>)>();
}

/// Value of MSFA_MIXER_ABI_VERSION in libmsfa.h.
const int msfaMixerAbiVersionExpected = 2;