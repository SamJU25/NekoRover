import 'package:file_picker/file_picker.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../../data/services/audio_cast_service.dart';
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
            'Connect Home Wi-Fi or offline Direct Wi-Fi in System tab for live audio',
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
        title: const Text('Reset Personality Memory?'),
        content: const Text(
          'This resets Bond tier, Playful/Cuddly/Bold traits, and pet counters back to neutral defaults.',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            style: FilledButton.styleFrom(backgroundColor: NekoTheme.danger),
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('Reset'),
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
    return ListenableBuilder(
      listenable: Listenable.merge([widget.repo, widget.audioCast]),
      builder: (context, _) {
        final tel = widget.repo.telemetry;
        final mem = widget.repo.memory;
        final isDark = Theme.of(context).brightness == Brightness.dark;
        final muted = isDark ? NekoTheme.darkMuted : NekoTheme.lightMuted;

        return SafeArea(
          child: ListView(
            padding: const EdgeInsets.fromLTRB(14, 10, 14, 24),
            children: [
              // 1. Quick Pet Commands
              _SectionTitle(label: 'COMMANDS'),
              const SizedBox(height: 8),
              Wrap(
                spacing: 8,
                runSpacing: 8,
                children: [
                  _CmdButton(
                    icon: Icons.explore_outlined,
                    label: 'Auto Roam',
                    active: tel.mode == PetMode.auto,
                    onTap: () => widget.repo.setMode(PetMode.auto),
                  ),
                  _CmdButton(
                    icon: Icons.person_search_outlined,
                    label: 'Follow Me',
                    active: tel.mode == PetMode.follow,
                    onTap: () => widget.repo.setMode(PetMode.follow),
                  ),
                  _CmdButton(
                    icon: Icons.music_note_outlined,
                    label: 'Dance',
                    active: tel.mode == PetMode.dance,
                    onTap: () => widget.repo.setMode(PetMode.dance),
                  ),
                  _CmdButton(
                    icon: Icons.bedtime_outlined,
                    label: 'Sleep',
                    active: tel.mode == PetMode.sleep,
                    onTap: () => widget.repo.setMode(PetMode.sleep),
                  ),
                  _CmdButton(
                    icon: Icons.favorite_border_rounded,
                    label: 'Good Kitty',
                    onTap: () => widget.repo.triggerEmotion(NekoEmotion.loving),
                  ),
                ],
              ),

              const SizedBox(height: 18),

              // 2. 16 Facial Expressions
              Row(
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: [
                  const _SectionTitle(label: 'EXPRESSIONS (16)'),
                  Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Text(
                        'SFX',
                        style: NekoTheme.mono(context, size: 11, color: muted),
                      ),
                      const SizedBox(width: 4),
                      SizedBox(
                        height: 28,
                        child: Switch(
                          value: _emoSfx,
                          onChanged: (v) => setState(() => _emoSfx = v),
                        ),
                      ),
                    ],
                  ),
                ],
              ),
              const SizedBox(height: 8),
              GridView.builder(
                shrinkWrap: true,
                physics: const NeverScrollableScrollPhysics(),
                itemCount: NekoEmotion.values.length,
                gridDelegate: const SliverGridDelegateWithFixedCrossAxisCount(
                  crossAxisCount: 4,
                  mainAxisSpacing: 8,
                  crossAxisSpacing: 8,
                  childAspectRatio: 2.0,
                ),
                itemBuilder: (context, i) {
                  final emo = NekoEmotion.values[i];
                  final selected = tel.emotion == emo;
                  return Material(
                    color: selected
                        ? NekoTheme.cyan.withValues(alpha: isDark ? 0.22 : 0.16)
                        : Theme.of(context).colorScheme.surface,
                    shape: RoundedRectangleBorder(
                      borderRadius: BorderRadius.circular(10),
                      side: BorderSide(
                        color: selected
                            ? NekoTheme.cyanDim
                            : Theme.of(context).dividerColor,
                        width: selected ? 1.4 : 1.0,
                      ),
                    ),
                    child: InkWell(
                      borderRadius: BorderRadius.circular(10),
                      onTap: () {
                        HapticFeedback.selectionClick();
                        widget.repo.triggerEmotion(emo, sfx: _emoSfx);
                      },
                      child: Center(
                        child: Text(
                          emo.label,
                          style: TextStyle(
                            fontSize: 12,
                            fontWeight: selected
                                ? FontWeight.w700
                                : FontWeight.w500,
                          ),
                          overflow: TextOverflow.ellipsis,
                        ),
                      ),
                    ),
                  );
                },
              ),

              const SizedBox(height: 18),

              // 3. Soundbox (Live Phone Audio Cast + Local Stream + SFX + Volume)
              const _SectionTitle(label: 'SOUNDBOX & LIVE AUDIO'),
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Expanded(
                            child: FilledButton.icon(
                              style: FilledButton.styleFrom(
                                backgroundColor: widget.audioCast.isCasting
                                    ? NekoTheme.danger
                                    : null,
                                minimumSize: const Size.fromHeight(44),
                                shape: RoundedRectangleBorder(
                                  borderRadius: BorderRadius.circular(10),
                                ),
                              ),
                              onPressed: _toggleLiveCast,
                              icon: Icon(
                                widget.audioCast.isCasting
                                    ? Icons.stop_rounded
                                    : Icons.cast_rounded,
                                size: 18,
                              ),
                              label: Text(
                                widget.audioCast.isCasting
                                    ? 'Stop Cast'
                                    : 'Cast Phone Audio',
                                style: const TextStyle(fontSize: 13),
                              ),
                            ),
                          ),
                          const SizedBox(width: 8),
                          OutlinedButton.icon(
                            style: OutlinedButton.styleFrom(
                              minimumSize: const Size(0, 44),
                              shape: RoundedRectangleBorder(
                                borderRadius: BorderRadius.circular(10),
                              ),
                            ),
                            onPressed: widget.audioCast.isStreamingFile
                                ? widget.audioCast.stop
                                : _pickAndStreamAudio,
                            icon: Icon(
                              widget.audioCast.isStreamingFile
                                  ? Icons.stop_rounded
                                  : Icons.audio_file_outlined,
                              size: 18,
                            ),
                            label: Text(
                              widget.audioCast.isStreamingFile
                                  ? 'Stop'
                                  : 'WAV',
                            ),
                          ),
                        ],
                      ),
                      if (widget.audioCast.status != null) ...[
                        const SizedBox(height: 6),
                        Text(
                          widget.audioCast.status!,
                          style: NekoTheme.mono(
                            context,
                            size: 11,
                            color: muted,
                          ),
                        ),
                      ] else if (!widget.repo.transportKind.supportsMedia) ...[
                        const SizedBox(height: 6),
                        Text(
                          'Audio cast uses Wi-Fi or offline Direct Wi-Fi (BLE runs SFX only)',
                          style: NekoTheme.mono(
                            context,
                            size: 11,
                            color: muted,
                          ),
                        ),
                      ],
                      const SizedBox(height: 12),
                      Row(
                        children: [
                          IconButton(
                            visualDensity: VisualDensity.compact,
                            onPressed: () =>
                                widget.repo.setVolume(mute: !widget.repo.muted),
                            icon: Icon(
                              widget.repo.muted
                                  ? Icons.volume_off_rounded
                                  : Icons.volume_up_rounded,
                              size: 20,
                            ),
                          ),
                          Expanded(
                            child: Slider(
                              value: widget.repo.volume.toDouble(),
                              min: 0,
                              max: 100,
                              onChanged: (v) =>
                                  widget.repo.setVolume(vol: v.round()),
                            ),
                          ),
                          SizedBox(
                            width: 36,
                            child: Text(
                              '${widget.repo.volume}%',
                              textAlign: TextAlign.end,
                              style: NekoTheme.mono(context, size: 11),
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 6),
                      Wrap(
                        spacing: 6,
                        runSpacing: 6,
                        children: [
                          for (final (id, label) in _sfxList)
                            ActionChip(
                              label: Text(
                                label,
                                style: const TextStyle(fontSize: 12),
                              ),
                              visualDensity: VisualDensity.compact,
                              onPressed: () => widget.repo.playSfx(id),
                            ),
                        ],
                      ),
                    ],
                  ),
                ),
              ),

              const SizedBox(height: 18),

              // 4. Top WS2812B Mood LED Bar
              const _SectionTitle(label: 'MOOD LED BAR'),
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Wrap(
                        spacing: 6,
                        children: [
                          for (final pat in const [
                            'off',
                            'solid',
                            'breath',
                            'chase',
                          ])
                            ChoiceChip(
                              label: Text(
                                pat[0].toUpperCase() + pat.substring(1),
                                style: const TextStyle(fontSize: 12),
                              ),
                              selected: _ledPattern == pat,
                              visualDensity: VisualDensity.compact,
                              onSelected: (_) {
                                setState(() => _ledPattern = pat);
                                widget.repo.setLed(
                                  pattern: _ledPattern,
                                  rgb: _ledRgb,
                                  brightness: _ledBri,
                                );
                              },
                            ),
                        ],
                      ),
                      const SizedBox(height: 10),
                      Row(
                        children: [
                          for (final (_, rgb, color) in _ledPresets) ...[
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
                                width: 28,
                                height: 28,
                                margin: const EdgeInsets.only(right: 10),
                                decoration: BoxDecoration(
                                  shape: BoxShape.circle,
                                  color: color,
                                  border: Border.all(
                                    color: _ledRgb == rgb
                                        ? Theme.of(context).colorScheme.onSurface
                                        : Theme.of(context).dividerColor,
                                    width: _ledRgb == rgb ? 2.2 : 1.0,
                                  ),
                                ),
                              ),
                            ),
                          ],
                          Expanded(
                            child: Slider(
                              value: _ledBri.toDouble(),
                              min: 8,
                              max: 96,
                              onChanged: (v) {
                                setState(() => _ledBri = v.round());
                              },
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
              ),

              const SizedBox(height: 18),

              // 5. Personality & Long-Term Memory
              Row(
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: [
                  const _SectionTitle(label: 'PERSONALITY & MEMORY'),
                  TextButton(
                    onPressed: widget.repo.fetchMemory,
                    child: const Text('Refresh', style: TextStyle(fontSize: 12)),
                  ),
                ],
              ),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Row(
                            children: [
                              const Text(
                                'Bond Tier',
                                style: TextStyle(
                                  fontSize: 13,
                                  fontWeight: FontWeight.w600,
                                ),
                              ),
                              const SizedBox(width: 8),
                              Container(
                                padding: const EdgeInsets.symmetric(
                                  horizontal: 8,
                                  vertical: 3,
                                ),
                                decoration: BoxDecoration(
                                  color: NekoTheme.cyan.withValues(alpha: 0.16),
                                  borderRadius: BorderRadius.circular(6),
                                ),
                                child: Text(
                                  mem.bondLabel.toUpperCase(),
                                  style: NekoTheme.mono(
                                    context,
                                    size: 11,
                                    weight: FontWeight.w700,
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
                              color: muted,
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 12),
                      _TraitBar(label: 'Affection', value: mem.affection),
                      const SizedBox(height: 8),
                      _TraitBar(label: 'Playful', value: mem.playful),
                      const SizedBox(height: 8),
                      _TraitBar(label: 'Cuddly', value: mem.cuddly),
                      const SizedBox(height: 8),
                      _TraitBar(label: 'Bold', value: mem.bold),
                      const SizedBox(height: 12),
                      Align(
                        alignment: Alignment.centerRight,
                        child: TextButton.icon(
                          style: TextButton.styleFrom(
                            foregroundColor: NekoTheme.danger,
                          ),
                          onPressed: _confirmResetMemory,
                          icon: const Icon(Icons.restart_alt_rounded, size: 16),
                          label: const Text('Reset Memory'),
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ],
          ),
        );
      },
    );
  }
}

class _SectionTitle extends StatelessWidget {
  const _SectionTitle({required this.label});
  final String label;

  @override
  Widget build(BuildContext context) {
    final isDark = Theme.of(context).brightness == Brightness.dark;
    return Text(
      label,
      style: NekoTheme.mono(
        context,
        size: 11,
        weight: FontWeight.w600,
        color: isDark ? NekoTheme.darkMuted : NekoTheme.lightMuted,
      ),
    );
  }
}

class _CmdButton extends StatelessWidget {
  const _CmdButton({
    required this.icon,
    required this.label,
    this.active = false,
    required this.onTap,
  });

  final IconData icon;
  final String label;
  final bool active;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return FilterChip(
      avatar: Icon(icon, size: 16),
      label: Text(label, style: const TextStyle(fontSize: 12)),
      selected: active,
      showCheckmark: false,
      onSelected: (_) {
        HapticFeedback.selectionClick();
        onTap();
      },
    );
  }
}

class _TraitBar extends StatelessWidget {
  const _TraitBar({required this.label, required this.value});
  final String label;
  final int value;

  @override
  Widget build(BuildContext context) {
    return Row(
      children: [
        SizedBox(
          width: 72,
          child: Text(label, style: const TextStyle(fontSize: 12)),
        ),
        Expanded(
          child: ClipRRect(
            borderRadius: BorderRadius.circular(4),
            child: LinearProgressIndicator(
              value: (value.clamp(0, 100)) / 100.0,
              minHeight: 7,
              backgroundColor: Theme.of(context).dividerColor,
              valueColor: const AlwaysStoppedAnimation<Color>(NekoTheme.cyanDim),
            ),
          ),
        ),
        const SizedBox(width: 10),
        SizedBox(
          width: 34,
          child: Text(
            '$value%',
            textAlign: TextAlign.end,
            style: NekoTheme.mono(context, size: 11),
          ),
        ),
      ],
    );
  }
}
