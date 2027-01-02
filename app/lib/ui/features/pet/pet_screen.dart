import 'package:file_picker/file_picker.dart';
import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../../data/services/audio_cast_service.dart';
import '../../core/neko_controls.dart';
import '../../core/neko_theme.dart';

class PetScreen extends StatefulWidget {
  const PetScreen({
    super.key,
    required this.repo,
    required this.audioCast,
  });

  final RobotRepository repo;
  final AudioCastService audioCast;

  @override
  State<PetScreen> createState() => _PetScreenState();
}

class _PetScreenState extends State<PetScreen> {
  bool _emoSfx = true;
  String _ledPattern = 'breath';
  int _ledBri = 72;
  List<int> _ledRgb = const [0, 229, 255];

  static const _ledPresets = <(String, List<int>, Color)>[
    ('Cyan', [0, 229, 255], Color(0xFF00E5FF)),
    ('Warm', [255, 196, 120], Color(0xFFFFC478)),
    ('Mint', [0, 255, 160], Color(0xFF00FFA0)),
    ('Rose', [255, 92, 148], Color(0xFFFF5C94)),
    ('White', [235, 244, 255], Color(0xFFEBF4FF)),
  ];

  static const _sfxList = <(String, String)>[
    ('chirp', 'Chirp'),
    ('purr', 'Purr'),
    ('excited', 'Excited'),
    ('gasp', 'Gasp'),
    ('grumpy', 'Grumpy'),
    ('yawn', 'Yawn'),
  ];

  Future<void> _toggleLiveCast() async {
    if (widget.audioCast.isCasting) {
      await widget.audioCast.stop();
      return;
    }
    final wifi = widget.repo.activeWifi;
    if (wifi == null) {
      if (!mounted) return;
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text(
            'Connect Home Wi-Fi or offline Direct Wi-Fi in System for live audio',
          ),
        ),
      );
      return;
    }
    await widget.audioCast.startPhoneAudioCast(wifi.audioWsUrl);
  }

  Future<void> _pickAndStreamAudio() async {
    final wifi = widget.repo.activeWifi;
    if (wifi == null) {
      if (!mounted) return;
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Connect Wi-Fi or Direct Wi-Fi to stream local audio'),
        ),
      );
      return;
    }
    final files = await FilePicker.pickFiles(
      type: FileType.custom,
      allowedExtensions: const ['wav', 'pcm'],
    );
    if (files.isEmpty) return;
    final path = files.first.path;
    if (path == null) return;
    await widget.audioCast.streamLocalWavFile(wifi.audioWsUrl, path);
  }

  Future<void> _confirmResetMemory() async {
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('Reset personality memory?'),
        content: const Text(
          'Resets bond tier, Playful/Cuddly/Bold traits, and pet counters back to neutral defaults.',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('Cancel'),
          ),
          NekoButton(
            label: 'Reset',
            variant: NekoButtonVariant.danger,
            height: 34,
            onTap: () => Navigator.of(ctx).pop(true),
          ),
        ],
      ),
    );
    if (ok == true) {
      await widget.repo.resetMemory();
    }
  }

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return ListenableBuilder(
      listenable: Listenable.merge([widget.repo, widget.audioCast]),
      builder: (context, _) {
        final tel = widget.repo.telemetry;
        final mem = widget.repo.memory;

        return SafeArea(
          child: Container(
            color: p.canvas,
            child: ListView(
              padding: const EdgeInsets.fromLTRB(12, 12, 12, 24),
              children: [
                // 1. Commands
                const NekoSectionHeader(title: 'Commands'),
                NekoPanel(
                  padding: const EdgeInsets.all(8),
                  child: Column(
                    children: [
                      NekoSegmented<PetMode>(
                        items: const [
                          (PetMode.auto, 'Auto'),
                          (PetMode.follow, 'Follow'),
                          (PetMode.dance, 'Dance'),
                          (PetMode.sleep, 'Sleep'),
                        ],
                        selected: tel.mode == PetMode.manual ? null : tel.mode,
                        onChanged: widget.repo.setMode,
                      ),
                      const SizedBox(height: 8),
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: 'Good kitty',
                              height: 34,
                              expand: true,
                              onTap: () =>
                                  widget.repo.triggerEmotion(NekoEmotion.loving),
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: NekoButton(
                              label: 'Be cool',
                              height: 34,
                              expand: true,
                              onTap: () =>
                                  widget.repo.triggerEmotion(NekoEmotion.cool),
                            ),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 2. 16 Expressions
                NekoSectionHeader(
                  title: 'Expressions',
                  trailing: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Text(
                        'Sound',
                        style: NekoTheme.mono(context, size: 11, color: p.text2),
                      ),
                      const SizedBox(width: 6),
                      SizedBox(
                        height: 24,
                        child: Switch(
                          value: _emoSfx,
                          onChanged: (v) => setState(() => _emoSfx = v),
                        ),
                      ),
                    ],
                  ),
                ),
                NekoPanel(
                  padding: const EdgeInsets.all(8),
                  child: GridView.builder(
                    shrinkWrap: true,
                    physics: const NeverScrollableScrollPhysics(),
                    itemCount: NekoEmotion.values.length,
                    gridDelegate:
                        const SliverGridDelegateWithFixedCrossAxisCount(
                          crossAxisCount: 4,
                          mainAxisSpacing: 6,
                          crossAxisSpacing: 6,
                          childAspectRatio: 2.15,
                        ),
                    itemBuilder: (context, i) {
                      final emo = NekoEmotion.values[i];
                      return NekoKey(
                        label: emo.label,
                        active: tel.emotion == emo,
                        onTap: () =>
                            widget.repo.triggerEmotion(emo, sfx: _emoSfx),
                      );
                    },
                  ),
                ),

                const SizedBox(height: 16),

                // 3. Soundbox & Live Audio
                const NekoSectionHeader(title: 'Soundbox'),
                NekoPanel(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: widget.audioCast.isCasting
                                  ? 'Stop audio cast'
                                  : 'Cast phone audio',
                              icon: widget.audioCast.isCasting
                                  ? Icons.stop_rounded
                                  : Icons.cast_rounded,
                              variant: widget.audioCast.isCasting
                                  ? NekoButtonVariant.danger
                                  : NekoButtonVariant.primary,
                              height: 38,
                              expand: true,
                              onTap: _toggleLiveCast,
                            ),
                          ),
                          const SizedBox(width: 8),
                          NekoButton(
                            label: widget.audioCast.isStreamingFile
                                ? 'Stop'
                                : 'WAV',
                            icon: Icons.audio_file_outlined,
                            height: 38,
                            onTap: widget.audioCast.isStreamingFile
                                ? widget.audioCast.stop
                                : _pickAndStreamAudio,
                          ),
                        ],
                      ),
                      if (widget.audioCast.status != null ||
                          !widget.repo.transportKind.supportsMedia) ...[
                        const SizedBox(height: 6),
                        Text(
                          widget.audioCast.status ??
                              'Live audio requires Wi-Fi or offline Direct Wi-Fi (BLE runs SFX)',
                          style: NekoTheme.mono(
                            context,
                            size: 10.5,
                            color: p.text3,
                          ),
                        ),
                      ],
                      const SizedBox(height: 10),
                      Row(
                        children: [
                          GestureDetector(
                            onTap: () =>
                                widget.repo.setVolume(mute: !widget.repo.muted),
                            child: Icon(
                              widget.repo.muted
                                  ? Icons.volume_off_rounded
                                  : Icons.volume_up_rounded,
                              size: 18,
                              color: p.text2,
                            ),
                          ),
                          Expanded(
                            child: Slider(
                              value: widget.repo.volume.toDouble(),
                              min: 0,
                              max: 100,
                              onChanged: (v) => widget.repo.setVolume(
                                vol: v.round(),
                                commit: false,
                              ),
                              onChangeEnd: (v) => widget.repo.setVolume(
                                vol: v.round(),
                                commit: true,
                              ),
                            ),
                          ),
                          SizedBox(
                            width: 34,
                            child: Text(
                              '${widget.repo.volume}%',
                              textAlign: TextAlign.end,
                              style: NekoTheme.mono(
                                context,
                                size: 11,
                                color: p.text2,
                              ),
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 6),
                      GridView.count(
                        shrinkWrap: true,
                        physics: const NeverScrollableScrollPhysics(),
                        crossAxisCount: 3,
                        mainAxisSpacing: 6,
                        crossAxisSpacing: 6,
                        childAspectRatio: 2.8,
                        children: [
                          for (final (id, label) in _sfxList)
                            NekoKey(
                              label: label,
                              onTap: () => widget.repo.playSfx(id),
                            ),
                        ],
                      ),
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 4. Mood LED Bar
                const NekoSectionHeader(title: 'Mood LED bar'),
                NekoPanel(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      NekoSegmented<String>(
                        items: const [
                          ('off', 'Off'),
                          ('solid', 'Solid'),
                          ('breath', 'Breath'),
                          ('chase', 'Chase'),
                        ],
                        selected: _ledPattern,
                        onChanged: (pat) {
                          setState(() => _ledPattern = pat);
                          widget.repo.setLed(
                            pattern: _ledPattern,
                            rgb: _ledRgb,
                            brightness: _ledBri,
                          );
                        },
                      ),
                      const SizedBox(height: 10),
                      Row(
                        children: [
                          for (final (_, rgb, color) in _ledPresets)
                            GestureDetector(
                              onTap: () {
                                setState(() => _ledRgb = rgb);
                                widget.repo.setLed(
                                  pattern: _ledPattern,
                                  rgb: _ledRgb,
                                  brightness: _ledBri,
                                );
                              },
                              child: Container(
                                width: 24,
                                height: 24,
                                margin: const EdgeInsets.only(right: 8),
                                decoration: BoxDecoration(
                                  color: color,
                                  borderRadius: BorderRadius.circular(4),
                                  border: Border.all(
                                    color: _ledRgb == rgb
                                        ? p.activeBg
                                        : p.hairlineStrong,
                                    width: _ledRgb == rgb ? 2.0 : 1.0,
                                  ),
                                ),
                              ),
                            ),
                          Expanded(
                            child: Slider(
                              value: _ledBri.toDouble(),
                              min: 8,
                              max: 96,
                              onChanged: (v) =>
                                  setState(() => _ledBri = v.round()),
                              onChangeEnd: (_) => widget.repo.setLed(
                                pattern: _ledPattern,
                                rgb: _ledRgb,
                                brightness: _ledBri,
                              ),
                            ),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 5. Personality & Memory
                NekoSectionHeader(
                  title: 'Personality & memory',
                  trailing: GestureDetector(
                    onTap: widget.repo.fetchMemory,
                    child: Text(
                      'Refresh',
                      style: TextStyle(
                        fontSize: 12,
                        fontWeight: FontWeight.w500,
                        color: p.accent,
                      ),
                    ),
                  ),
                ),
                NekoPanel(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Row(
                            children: [
                              Text(
                                'Bond',
                                style: TextStyle(
                                  fontSize: 12.5,
                                  color: p.text2,
                                ),
                              ),
                              const SizedBox(width: 8),
                              Container(
                                padding: const EdgeInsets.symmetric(
                                  horizontal: 7,
                                  vertical: 2,
                                ),
                                decoration: BoxDecoration(
                                  color: p.panelSub,
                                  borderRadius: BorderRadius.circular(4),
                                  border: Border.all(color: p.hairlineStrong),
                                ),
                                child: Text(
                                  mem.bondLabel,
                                  style: NekoTheme.mono(
                                    context,
                                    size: 11,
                                    weight: FontWeight.w500,
                                  ),
                                ),
                              ),
                            ],
                          ),
                          Text(
                            '${mem.petCount} pets · ${mem.voiceCount} voice',
                            style: NekoTheme.mono(
                              context,
                              size: 11,
                              color: p.text3,
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 12),
                      _TraitRow(label: 'Affection', value: mem.affection),
                      const SizedBox(height: 8),
                      _TraitRow(label: 'Playful', value: mem.playful),
                      const SizedBox(height: 8),
                      _TraitRow(label: 'Cuddly', value: mem.cuddly),
                      const SizedBox(height: 8),
                      _TraitRow(label: 'Bold', value: mem.bold),
                      const SizedBox(height: 12),
                      Align(
                        alignment: Alignment.centerRight,
                        child: NekoButton(
                          label: 'Reset memory',
                          height: 32,
                          onTap: _confirmResetMemory,
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
        );
      },
    );
  }
}

class _TraitRow extends StatelessWidget {
  const _TraitRow({required this.label, required this.value});
  final String label;
  final int value;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Row(
      children: [
        SizedBox(
          width: 68,
          child: Text(label, style: TextStyle(fontSize: 12, color: p.text2)),
        ),
        Expanded(
          child: Container(
            height: 6,
            decoration: BoxDecoration(
              color: p.panelSub,
              borderRadius: BorderRadius.circular(2),
            ),
            alignment: Alignment.centerLeft,
            child: FractionallySizedBox(
              widthFactor: (value.clamp(0, 100)) / 100.0,
              child: Container(
                decoration: BoxDecoration(
                  color: p.activeBg,
                  borderRadius: BorderRadius.circular(2),
                ),
              ),
            ),
          ),
        ),
        const SizedBox(width: 10),
        SizedBox(
          width: 34,
          child: Text(
            '$value%',
            textAlign: TextAlign.end,
            style: NekoTheme.mono(context, size: 11, color: p.text2),
          ),
        ),
      ],
    );
  }
}
