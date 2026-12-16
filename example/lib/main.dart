// ignore_for_file: avoid_print

import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_virtual_piano/flutter_virtual_piano.dart';
import 'package:msfa_plugin/msfa_plugin.dart';


void main() {
  runApp(const MSFAExampleApp());
}

/// Demonstrates the msfa_plugin Mixer API with 16 multitimbral parts.
class MSFAExampleApp extends StatefulWidget {
  const MSFAExampleApp({super.key});

  @override
  State<MSFAExampleApp> createState() => _MSFAExampleAppState();
}

class _MSFAExampleAppState extends State<MSFAExampleApp> {
  late MSFAPlugin _plugin;
  late Future<bool> _initFuture;

  int _selectedChannel = 0;
  final Map<int, Set<int>> _activeNotes = {};

  Timer? _loopTimer;
  bool _isLoopPlaying = false;

  /// Loop plays ALL 16 channels simultaneously so you can hear every channel
  /// and test each volume slider.
  static final List<int> _loopChannels = List.generate(16, (i) => i);
  final Map<int, int> _loopNotes = {}; // channel → root note

  void _startLoop() {
    if (_isLoopPlaying || _loopTimer != null) return;
    _stopLoop();
    _isLoopPlaying = true;
    _playLoopChord();
  }

  void _playLoopChord() {
    if (!_isLoopPlaying) return;
    // Play a chord on every channel simultaneously
    for (int ch = 0; ch < 16; ch++) {
      final root = 48 + (ch * 3) % 24;
      _sendNoteOn(ch, root, 70);
      _sendNoteOn(ch, root + 4, 70);
      _sendNoteOn(ch, root + 7, 70);
      _loopNotes[ch] = root;
    }
    // Schedule note-off after 2 seconds
    Future.delayed(Duration(milliseconds: 2000), () {
      if (!_isLoopPlaying) return;
      for (final entry in _loopNotes.entries) {
        final ch = entry.key;
        final root = entry.value;
        _sendNoteOff(ch, root);
        _sendNoteOff(ch, root + 4);
        _sendNoteOff(ch, root + 7);
      }
      _loopNotes.clear();
    });
    // Repeat
    _loopTimer = Timer(Duration(milliseconds: 2500), () {
      if (_isLoopPlaying) _playLoopChord();
    });
  }

  void _stopLoop() {
    _isLoopPlaying = false;
    _loopTimer?.cancel();
    _loopTimer = null;
    // Turn off any notes currently playing from the loop
    for (final entry in _loopNotes.entries) {
      final ch = entry.key;
      final root = entry.value;
      _sendNoteOff(ch, root);
      _sendNoteOff(ch, root + 4);
      _sendNoteOff(ch, root + 7);
    }
    _loopNotes.clear();
    if (mounted) setState(() {});
  }

  static const List<Color> _channelColors = [
    Colors.lightBlueAccent,   Colors.redAccent,         Colors.greenAccent,       Colors.orangeAccent,
    Colors.purpleAccent,      Colors.tealAccent,        Colors.pinkAccent,        Colors.amberAccent,
    Colors.indigoAccent,      Colors.deepOrangeAccent,  Colors.lightGreenAccent,  Colors.cyanAccent,
    Colors.limeAccent,        Colors.yellowAccent,      Colors.deepPurpleAccent,  Colors.blueGrey,
  ];

  @override
  void initState() {
    super.initState();
    _plugin = MSFAPlugin();
    _initFuture = _plugin.init();
    SystemChrome.setPreferredOrientations([DeviceOrientation.landscapeLeft, DeviceOrientation.landscapeRight]);
  }

  @override
  void dispose() {
    _plugin.shutDown();
    super.dispose();
  }

  @override
  void reassemble() {
    super.reassemble();
    _plugin.shutDown();
    setState(() {
      _plugin = MSFAPlugin();
      _initFuture = _plugin.init();
    });
  }

  void _sendNoteOn(int channel, int note, int velocity) {
    print('[DEMO] NoteOn: ch=$channel note=$note vel=$velocity');
    _plugin.sendMidi([0x90 | channel, note, velocity]);
    setState(() {
      _activeNotes.putIfAbsent(channel, () => {}).add(note);
    });
  }

  void _sendNoteOff(int channel, int note) {
    print('[DEMO] NoteOff: ch=$channel note=$note');
    _plugin.sendMidi([0x80 | channel, note, 0]);
    setState(() {
      _activeNotes[channel]?.remove(note);
      _activeNotes.removeWhere((k, v) => v.isEmpty);
    });
  }

  void _stopAll() {
    for (final ch in _activeNotes.keys.toList()) {
      final root = 48 + (ch * 3) % 24;
      _sendNoteOff(ch, root);
      _sendNoteOff(ch, root + 4);
      _sendNoteOff(ch, root + 7);
    }
  }

  @override
  Widget build(BuildContext context) {
    final isLandscape = MediaQuery.of(context).orientation == Orientation.landscape;
    return MaterialApp(
      title: 'MSFA Mixer Demo',
      debugShowCheckedModeBanner: false,
      theme: ThemeData.dark(useMaterial3: true),
      home: Scaffold(
        appBar: AppBar(
          title: const Text('MSFA Mixer'),
          actions: [
            IconButton(icon: const Icon(Icons.tune), onPressed: () => _showMixerPanel(context)),
          ],
        ),
        body: FutureBuilder<bool>(
          future: _initFuture,
          builder: (context, snapshot) {
            final isReady = snapshot.data == true;
            return Column(
              children: [
                _buildInitStatusRow(isReady, snapshot.hasError, snapshot.error?.toString()),
                Expanded(
                  child: isReady
                      ? _buildChannelGrid(isLandscape)
                      : const Center(child: Text('Initializing engine…', style: TextStyle(color: Colors.white54))),
                ),
                if (isReady) _buildPiano(),
              ],
            );
          },
        ),
      ),
    );
  }

  Widget _buildInitStatusRow(bool isReady, bool hasError, String? errorMessage) {
    final color = isReady ? Colors.green : hasError ? Colors.red : Colors.orange;
    final status = isReady ? 'Engine ready' : hasError ? 'Error: $errorMessage' : 'Initializing…';
    return Container(
      color: const Color(0xFF1A1A2E),
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 8),
      child: Row(
        children: [
          Icon(Icons.circle, size: 10, color: color),
          const SizedBox(width: 8),
          Text(status, style: const TextStyle(color: Colors.white70, fontWeight: FontWeight.w600)),
          if (isReady) ...[
            const Spacer(),
            FilledButton.tonalIcon(onPressed: _createAllSynths, icon: const Icon(Icons.add, size: 16), label: const Text('Create 16 Parts')),
            const SizedBox(width: 8),
            OutlinedButton.icon(onPressed: _stopAll, icon: const Icon(Icons.stop, size: 16), label: const Text('Stop All')),
          ],
        ],
      ),
    );
  }

  void _createAllSynths() {
    for (int i = 1; i < 16; i++) { _plugin.createSynth(); }
    _plugin.mixer.setMasterVolume(115);
    for (int ch = 0; ch < 16; ch++) {
      _plugin.mixer.setChannelVolume(ch, 100);
      _plugin.mixer.setChannelMute(ch, false);
    }
    if (context.mounted) {
      ScaffoldMessenger.of(context).showSnackBar(const SnackBar(content: Text('16 parts created! Tap a channel number to select it.')));
    }
    setState(() {});
  }

  Widget _buildChannelGrid(bool isLandscape) {
    return Container(
      color: const Color(0xFF0F0F1A),
      child: GridView.builder(
        physics: const NeverScrollableScrollPhysics(),
        padding: const EdgeInsets.symmetric(horizontal: 4, vertical: 4),
        gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
          crossAxisCount: isLandscape ? 8 : 4,
          mainAxisSpacing: 2,
          crossAxisSpacing: 2,
          childAspectRatio: isLandscape ? 1.5 : 0.8,
        ),
        itemCount: 16,
        itemBuilder: (context, index) => _ChannelStrip(
          index: index,
          plugin: _plugin,
          isLandscape: isLandscape,
          isSelected: index == _selectedChannel,
          isActive: _activeNotes.containsKey(index),
          color: _channelColors[index],
          onSelect: () => setState(() => _selectedChannel = index),
        ),
      ),
    );
  }

  Widget _buildPiano() {
    return Container(
      color: const Color(0xFF1A1A2E),
      padding: const EdgeInsets.all(8),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          Row(
            mainAxisAlignment: MainAxisAlignment.center,
            children: [
              Icon(Icons.music_note, color: _channelColors[_selectedChannel], size: 20),
              const SizedBox(width: 8),
              Text('CH ${_selectedChannel + 1}', style: TextStyle(color: _channelColors[_selectedChannel], fontWeight: FontWeight.bold, fontSize: 16)),
              const SizedBox(width: 16),
              FilledButton.tonalIcon(onPressed: _isLoopPlaying ? null : _startLoop, icon: const Icon(Icons.play_arrow, size: 16), label: const Text('Play Loop')),
              const SizedBox(width: 8),
              OutlinedButton.icon(onPressed: _isLoopPlaying ? _stopLoop : null, icon: const Icon(Icons.stop, size: 16), label: const Text('Stop Loop')),
            ],
          ),
          const SizedBox(height: 8),
          ConstrainedBox(
            constraints: const BoxConstraints(maxHeight: 120),
            child: VirtualPiano(
              noteRange: const RangeValues(52, 71),
              highlightedNoteSets: _activeNotes.entries.map((e) {
                Set<int> folded = {};
                for (var n in e.value) {
                  int v = n;
                  while (v < 52) v += 12;
                  while (v > 71) v -= 12;
                  if (v >= 52 && v <= 71) folded.add(v);
                }
                return HighlightedNoteSet(folded, _channelColors[e.key]);
              }).toList(),
              onNotePressed: (note, _) => _sendNoteOn(_selectedChannel, note, 87),
              onNoteReleased: (note) => _sendNoteOff(_selectedChannel, note),
            ),
          ),
        ],
      ),
    );
  }

  void _showMixerPanel(BuildContext context) {
    showDialog(context: context, builder: (context) => _MixerPanel(plugin: _plugin));
  }
}

class _ChannelStrip extends StatefulWidget {
  final int index;
  final MSFAPlugin plugin;
  final bool isLandscape;
  final bool isSelected;
  final bool isActive;
  final Color color;
  final VoidCallback onSelect;

  const _ChannelStrip({
    required this.index,
    required this.plugin,
    required this.isLandscape,
    required this.isSelected,
    required this.isActive,
    required this.color,
    required this.onSelect,
  });

  @override
  State<_ChannelStrip> createState() => _ChannelStripState();
}

class _ChannelStripState extends State<_ChannelStrip> {
  @override
  Widget build(BuildContext context) {
    final muted = widget.plugin.mixer.getChannelMute(widget.index);
    final vol = widget.plugin.mixer.getChannelVolume(widget.index);

    return Container(
      decoration: BoxDecoration(
        color: widget.isSelected ? widget.color.withValues(alpha: 0.2) : muted ? Colors.grey.shade900 : Colors.grey.shade900.withValues(alpha: 0.5),
        borderRadius: BorderRadius.circular(8),
        border: Border.all(color: widget.isActive ? widget.color : widget.isSelected ? widget.color.withValues(alpha: 0.7) : Colors.grey.shade700, width: widget.isActive ? 2 : 1),
      ),
      child: widget.isLandscape
          ? Row(
              children: [
                InkWell(onTap: widget.onSelect, child: Padding(padding: const EdgeInsets.symmetric(horizontal: 6), child: Text('${widget.index + 1}', style: const TextStyle(fontWeight: FontWeight.w900, fontSize: 14)))),
                Expanded(child: _MixerSlider(
                  value: vol / 127.0,
                  color: widget.color,
                  enabled: !muted,
                  onChanged: (v) {
                    widget.plugin.mixer.setChannelVolume(widget.index, (v * 127).toInt());
                    setState(() {});
                  },
                )),
                IconButton(
                  icon: Icon(muted ? Icons.volume_off : Icons.volume_up, size: 18, color: muted ? Colors.grey : widget.color),
                  onPressed: () {
                    widget.plugin.mixer.setChannelMute(widget.index, !muted);
                    setState(() {});
                  },
                ),
              ],
            )
          : Column(
              children: [
                InkWell(onTap: widget.onSelect, child: Text('${widget.index + 1}', style: const TextStyle(fontWeight: FontWeight.w900, fontSize: 16))),
                Expanded(child: RotatedBox(quarterTurns: 3, child: _MixerSlider(
                  value: vol / 127.0,
                  color: widget.color,
                  enabled: !muted,
                  onChanged: (v) {
                    widget.plugin.mixer.setChannelVolume(widget.index, (v * 127).toInt());
                    setState(() {});
                  },
                ))),
                IconButton(
                  icon: Icon(muted ? Icons.volume_off : Icons.volume_up, size: 18, color: muted ? Colors.grey : widget.color),
                  onPressed: () {
                    widget.plugin.mixer.setChannelMute(widget.index, !muted);
                    setState(() {});
                  },
                ),
              ],
            ),
    );
  }
}

class _MixerSlider extends StatefulWidget {
  final double value;
  final Color color;
  final bool enabled;
  final ValueChanged<double> onChanged;

  const _MixerSlider({required this.value, required this.color, required this.enabled, required this.onChanged});

  @override
  State<_MixerSlider> createState() => _MixerSliderState();
}

class _MixerSliderState extends State<_MixerSlider> {
  double? _dragValue;

  @override
  Widget build(BuildContext context) {
    return SliderTheme(
      data: SliderThemeData(
        trackHeight: 4,
        thumbShape: const RoundSliderThumbShape(enabledThumbRadius: 6),
        overlayShape: const RoundSliderOverlayShape(overlayRadius: 10),
        activeTrackColor: widget.enabled ? widget.color : Colors.grey,
        inactiveTrackColor: Colors.grey.shade800,
        thumbColor: Colors.white,
      ),
      child: Slider(
        value: (_dragValue ?? widget.value).clamp(0.0, 1.0),
        onChanged: widget.enabled ? (v) {
          setState(() => _dragValue = v);
          widget.onChanged(v);
        } : null,
        onChangeEnd: (v) {
          setState(() => _dragValue = null);
        },
      ),
    );
  }
}

class _MixerPanel extends StatelessWidget {
  final MSFAPlugin plugin;
  const _MixerPanel({required this.plugin});
  @override
  Widget build(BuildContext context) {
    return Dialog.fullscreen(child: Scaffold(
      appBar: AppBar(title: const Text('Mixer'), leading: IconButton(icon: const Icon(Icons.close), onPressed: () => Navigator.pop(context))),
      body: _MixerPanelBody(plugin: plugin),
    ));
  }
}

class _MixerPanelBody extends StatefulWidget {
  final MSFAPlugin plugin;
  const _MixerPanelBody({required this.plugin});
  @override
  State<_MixerPanelBody> createState() => _MixerPanelBodyState();
}

class _MixerPanelBodyState extends State<_MixerPanelBody> {
  static const List<Color> _channelColors = [
    Colors.lightBlueAccent, Colors.redAccent, Colors.greenAccent, Colors.orangeAccent,
    Colors.purpleAccent, Colors.tealAccent, Colors.pinkAccent, Colors.amberAccent,
    Colors.indigoAccent, Colors.deepOrangeAccent, Colors.lightGreenAccent, Colors.cyanAccent,
    Colors.limeAccent, Colors.yellowAccent, Colors.deepPurpleAccent, Colors.blueGrey,
  ];

  @override
  Widget build(BuildContext context) {
    final masterVol = widget.plugin.mixer.getMasterVolume();
    return Column(
      children: [
        ListTile(
          title: const Text('MASTER', style: TextStyle(fontWeight: FontWeight.bold)),
          trailing: SizedBox(width: 200, child: _MixerSlider(
            value: masterVol / 127.0,
            color: Colors.white,
            enabled: true,
            onChanged: (v) {
              widget.plugin.mixer.setMasterVolume((v * 127).toInt());
              setState(() {});
            },
          )),
        ),
        const Divider(),
        Expanded(child: ListView.builder(
          itemCount: 16,
          itemBuilder: (context, i) {
            final muted = widget.plugin.mixer.getChannelMute(i);
            final vol = widget.plugin.mixer.getChannelVolume(i);
            return ListTile(
              leading: CircleAvatar(backgroundColor: muted ? Colors.grey : _channelColors[i], radius: 12, child: Text('${i+1}', style: const TextStyle(fontSize: 10))),
              title: Text('Channel ${i+1}'),
              trailing: SizedBox(width: 150, child: Row(
                children: [
                  IconButton(icon: Icon(muted ? Icons.volume_off : Icons.volume_up, size: 20), onPressed: () { widget.plugin.mixer.setChannelMute(i, !muted); setState(() {}); }),
                  Expanded(child: _MixerSlider(
                    value: vol / 127.0,
                    color: _channelColors[i],
                    enabled: !muted,
                    onChanged: (v) {
                      widget.plugin.mixer.setChannelVolume(i, (v * 127).toInt());
                      setState(() {});
                    },
                  )),
                ],
              )),
            );
          },
        )),
      ],
    );
  }
}
