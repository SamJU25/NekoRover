import 'package:flutter/services.dart';
import 'package:http/http.dart' as http;
import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../core/neko_eye_painter.dart';
import '../../core/neko_theme.dart';
import 'expression_mirror_bar.dart';
import 'mjpeg_viewport.dart';
import 'virtual_joystick.dart';

class DriveScreen extends StatefulWidget {
  const DriveScreen({
    super.key,
    required this.repo,
    required this.onOpenPetTab,
  });

  final RobotRepository repo;
  final VoidCallback onOpenPetTab;

  @override
  State<DriveScreen> createState() => _DriveScreenState();
}

class _DriveScreenState extends State<DriveScreen> {
  double _speedCap = 0.75;
  double _joyX = 0.0;
  double _joyY = 0.0;
  bool _capturing = false;

  Future<void> _capturePhoto() async {
    final wifi = widget.repo.activeWifi;
    if (wifi == null || wifi.authToken == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Connect Wi-Fi or Direct Wi-Fi to capture photos'),
        ),
      );
      return;
    }
    setState(() => _capturing = true);
    try {
      final resp = await http
          .get(
            Uri.parse(wifi.captureUrl),
            headers: {'Authorization': 'Bearer ${wifi.authToken}'},
          )
          .timeout(const Duration(seconds: 6));
      if (!mounted) return;
      if (resp.statusCode == 200 && resp.bodyBytes.isNotEmpty) {
        await _showPhotoDialog(resp.bodyBytes);
      } else {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Snapshot failed (HTTP ${resp.statusCode})')),
        );
      }
    } catch (_) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          const SnackBar(content: Text('Snapshot request timed out')),
        );
      }
    } finally {
      if (mounted) setState(() => _capturing = false);
    }
  }

  Future<void> _showPhotoDialog(Uint8List bytes) async {
    await showDialog<void>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('NekoRover Snapshot'),
        content: ClipRRect(
          borderRadius: BorderRadius.circular(10),
          child: Image.memory(bytes, fit: BoxFit.contain),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(),
            child: const Text('Close'),
          ),
        ],
      ),
    );
  }

  void _openLandscapeFpv() {
    Navigator.of(context).push(
      MaterialPageRoute<void>(
        builder: (_) => _LandscapeFpvScreen(
          repo: widget.repo,
          speedCap: _speedCap,
          onCapture: _capturePhoto,
        ),
      ),
    );
  }

  String? _safetyWarning(Telemetry t) {
    if (t.isFlipped) return 'Rover flipped — right NekoRover to resume';
    if (t.cliffTriggered) return 'Table edge detected — cliff guard active';
    if (t.obstacleClose) return 'Obstacle close (${t.tofMm} mm)';
    if (t.lowBattery) return 'Low battery (${t.batteryPct}%) — plug in USB-C';
    return null;
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: widget.repo,
      builder: (context, _) {
        final tel = widget.repo.telemetry;
        final kind = widget.repo.transportKind;
        final warning = widget.repo.isConnected ? _safetyWarning(tel) : null;
        final wifi = widget.repo.activeWifi;
        final showMjpeg = widget.repo.fpvEnabled && wifi != null;

        return SafeArea(
          child: Padding(
            padding: const EdgeInsets.fromLTRB(14, 8, 14, 10),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                if (warning != null) ...[
                  Container(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 12,
                      vertical: 8,
                    ),
                    decoration: BoxDecoration(
                      color: NekoTheme.danger.withValues(alpha: 0.12),
                      borderRadius: BorderRadius.circular(10),
                      border: Border.all(
                        color: NekoTheme.danger.withValues(alpha: 0.35),
                      ),
                    ),
                    child: Row(
                      children: [
                        const Icon(
                          Icons.warning_amber_rounded,
                          size: 16,
                          color: NekoTheme.danger,
                        ),
                        const SizedBox(width: 8),
                        Expanded(
                          child: Text(
                            warning,
                            style: const TextStyle(
                              fontSize: 12,
                              fontWeight: FontWeight.w600,
                              color: NekoTheme.danger,
                            ),
                          ),
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 8),
                ],

                // Adaptive FPV Camera / Live Eye Viewport (zero overflow on any screen height!)
                Expanded(
                  child: ClipRRect(
                    borderRadius: BorderRadius.circular(16),
                    child: Stack(
                      fit: StackFit.expand,
                      children: [
                        if (showMjpeg)
                          MjpegViewport(streamUrl: wifi.fpvStreamUrl)
                        else
                          NekoEyeDisplay(
                            emotion: tel.emotion,
                            gazeX: _joyX,
                            gazeY: -_joyY,
                          ),
                        Positioned(
                          top: 10,
                          left: 10,
                          child: Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 8,
                              vertical: 4,
                            ),
                            decoration: BoxDecoration(
                              color: Colors.black.withValues(alpha: 0.56),
                              borderRadius: BorderRadius.circular(8),
                            ),
                            child: Row(
                              mainAxisSize: MainAxisSize.min,
                              children: [
                                Container(
                                  width: 7,
                                  height: 7,
                                  decoration: BoxDecoration(
                                    shape: BoxShape.circle,
                                    color: showMjpeg
                                        ? NekoTheme.danger
                                        : (widget.repo.isConnected
                                              ? NekoTheme.cyan
                                              : Colors.white38),
                                  ),
                                ),
                                const SizedBox(width: 6),
                                Text(
                                  showMjpeg
                                      ? 'FPV LIVE'
                                      : (widget.repo.isConnected
                                            ? 'FACE MIRROR'
                                            : 'OFFLINE'),
                                  style: NekoTheme.mono(
                                    context,
                                    size: 10,
                                    weight: FontWeight.w600,
                                    color: Colors.white,
                                  ),
                                ),
                              ],
                            ),
                          ),
                        ),
                        Positioned(
                          top: 8,
                          right: 8,
                          child: Row(
                            mainAxisSize: MainAxisSize.min,
                            children: [
                              _ViewportPillBtn(
                                icon: widget.repo.fpvEnabled
                                    ? Icons.videocam_rounded
                                    : Icons.videocam_off_outlined,
                                label: widget.repo.fpvEnabled ? 'FPV' : 'Cam',
                                active: widget.repo.fpvEnabled,
                                onTap: kind.supportsMedia
                                    ? () => widget.repo.setFpvEnabled(
                                        !widget.repo.fpvEnabled,
                                      )
                                    : null,
                              ),
                              const SizedBox(width: 6),
                              _ViewportPillBtn(
                                icon: _capturing
                                    ? Icons.hourglass_top_rounded
                                    : Icons.camera_alt_outlined,
                                label: 'Snap',
                                onTap: _capturing ? null : _capturePhoto,
                              ),
                              const SizedBox(width: 6),
                              _ViewportPillBtn(
                                icon: Icons.fullscreen_rounded,
                                label: '',
                                onTap: _openLandscapeFpv,
                              ),
                            ],
                          ),
                        ),
                      ],
                    ),
                  ),
                ),

                const SizedBox(height: 10),

                // Persistent Live Facial Expression Mirror Bar
                ExpressionMirrorBar(
                  telemetry: tel,
                  transportKind: kind,
                  gazeX: _joyX,
                  gazeY: -_joyY,
                  onTapEmotion: widget.onOpenPetTab,
                ),

                const SizedBox(height: 12),

                // Lower Control Deck: Mode + Speed + Stop (Left) | Virtual Joystick (Right)
                Row(
                  crossAxisAlignment: CrossAxisAlignment.center,
                  children: [
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Text(
                            'MODE',
                            style: NekoTheme.mono(
                              context,
                              size: 10,
                              weight: FontWeight.w600,
                              color: Theme.of(context).brightness ==
                                      Brightness.dark
                                  ? NekoTheme.darkMuted
                                  : NekoTheme.lightMuted,
                            ),
                          ),
                          const SizedBox(height: 6),
                          Wrap(
                            spacing: 6,
                            runSpacing: 6,
                            children: [
                              for (final m in const [
                                PetMode.auto,
                                PetMode.follow,
                                PetMode.manual,
                                PetMode.sleep,
                              ])
                                ChoiceChip(
                                  label: Text(
                                    m.label,
                                    style: const TextStyle(fontSize: 12),
                                  ),
                                  selected: tel.mode == m,
                                  visualDensity: VisualDensity.compact,
                                  onSelected: (_) => widget.repo.setMode(m),
                                ),
                            ],
                          ),
                          const SizedBox(height: 10),
                          Row(
                            mainAxisAlignment: MainAxisAlignment.spaceBetween,
                            children: [
                              Text(
                                'SPEED CAP',
                                style: NekoTheme.mono(
                                  context,
                                  size: 10,
                                  weight: FontWeight.w600,
                                ),
                              ),
                              Text(
                                '${(_speedCap * 100).round()}%',
                                style: NekoTheme.mono(
                                  context,
                                  size: 11,
                                  weight: FontWeight.w600,
                                ),
                              ),
                            ],
                          ),
                          SliderTheme(
                            data: SliderTheme.of(context).copyWith(
                              trackHeight: 3,
                              thumbShape: const RoundSliderThumbShape(
                                enabledThumbRadius: 7,
                              ),
                              overlayShape: const RoundSliderOverlayShape(
                                overlayRadius: 14,
                              ),
                            ),
                            child: Slider(
                              value: _speedCap,
                              min: 0.30,
                              max: 1.0,
                              onChanged: (v) => setState(() => _speedCap = v),
                            ),
                          ),
                          const SizedBox(height: 6),
                          FilledButton.icon(
                            style: FilledButton.styleFrom(
                              backgroundColor: NekoTheme.danger,
                              foregroundColor: Colors.white,
                              minimumSize: const Size.fromHeight(44),
                              shape: RoundedRectangleBorder(
                                borderRadius: BorderRadius.circular(12),
                              ),
                            ),
                            onPressed: () {
                              HapticFeedback.heavyImpact();
                              widget.repo.sendStop();
                            },
                            icon: const Icon(Icons.stop_circle_outlined, size: 18),
                            label: const Text(
                              'STOP',
                              style: TextStyle(fontWeight: FontWeight.w700),
                            ),
                          ),
                        ],
                      ),
                    ),
                    const SizedBox(width: 14),
                    VirtualJoystick(
                      size: 164,
                      onMove: (x, y) {
                        _joyX = x;
                        _joyY = y;
                        widget.repo.sendMove(x, y, _speedCap);
                      },
                      onRelease: () {
                        setState(() {
                          _joyX = 0.0;
                          _joyY = 0.0;
                        });
                      },
                    ),
                  ],
                ),
              ],
            ),
          ),
        );
      },
    );
  }
}

class _ViewportPillBtn extends StatelessWidget {
  const _ViewportPillBtn({
    required this.icon,
    required this.label,
    this.active = false,
    this.onTap,
  });

  final IconData icon;
  final String label;
  final bool active;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    return Material(
      color: active
          ? NekoTheme.cyan.withValues(alpha: 0.9)
          : Colors.black.withValues(alpha: 0.56),
      borderRadius: BorderRadius.circular(8),
      child: InkWell(
        onTap: onTap,
        borderRadius: BorderRadius.circular(8),
        child: Padding(
          padding: EdgeInsets.symmetric(
            horizontal: label.isEmpty ? 7 : 9,
            vertical: 6,
          ),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                icon,
                size: 15,
                color: active ? const Color(0xFF071014) : Colors.white,
              ),
              if (label.isNotEmpty) ...[
                const SizedBox(width: 4),
                Text(
                  label,
                  style: TextStyle(
                    fontSize: 11,
                    fontWeight: FontWeight.w600,
                    color: active ? const Color(0xFF071014) : Colors.white,
                  ),
                ),
              ],
            ],
          ),
        ),
      ),
    );
  }
}

class _LandscapeFpvScreen extends StatefulWidget {
  const _LandscapeFpvScreen({
    required this.repo,
    required this.speedCap,
    required this.onCapture,
  });

  final RobotRepository repo;
  final double speedCap;
  final VoidCallback onCapture;

  @override
  State<_LandscapeFpvScreen> createState() => _LandscapeFpvScreenState();
}

class _LandscapeFpvScreenState extends State<_LandscapeFpvScreen> {
  @override
  void initState() {
    super.initState();
    SystemChrome.setPreferredOrientations([
      DeviceOrientation.landscapeLeft,
      DeviceOrientation.landscapeRight,
    ]);
    SystemChrome.setEnabledSystemUIMode(SystemUiMode.immersiveSticky);
    if (widget.repo.transportKind.supportsMedia && !widget.repo.fpvEnabled) {
      widget.repo.setFpvEnabled(true);
    }
  }

  @override
  void dispose() {
    SystemChrome.setPreferredOrientations([DeviceOrientation.portraitUp]);
    SystemChrome.setEnabledSystemUIMode(SystemUiMode.edgeToEdge);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      backgroundColor: Colors.black,
      body: ListenableBuilder(
        listenable: widget.repo,
        builder: (context, _) {
          final tel = widget.repo.telemetry;
          final wifi = widget.repo.activeWifi;
          return Stack(
            fit: StackFit.expand,
            children: [
              if (wifi != null && widget.repo.fpvEnabled)
                MjpegViewport(streamUrl: wifi.fpvStreamUrl)
              else
                NekoEyeDisplay(emotion: tel.emotion),
              Positioned(
                top: 14,
                left: 14,
                child: Container(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 10,
                    vertical: 6,
                  ),
                  decoration: BoxDecoration(
                    color: Colors.black.withValues(alpha: 0.62),
                    borderRadius: BorderRadius.circular(12),
                  ),
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      SizedBox(
                        width: 40,
                        height: 30,
                        child: NekoEyeDisplay(
                          emotion: tel.emotion,
                          compact: true,
                        ),
                      ),
                      const SizedBox(width: 8),
                      Text(
                        '${tel.emotion.label} · ${tel.batteryPct}% · ${tel.tofMm > 0 ? '${tel.tofMm}mm' : 'Clear'}',
                        style: NekoTheme.mono(
                          context,
                          size: 11,
                          color: Colors.white,
                        ),
                      ),
                    ],
                  ),
                ),
              ),
              Positioned(
                top: 14,
                right: 14,
                child: _ViewportPillBtn(
                  icon: Icons.fullscreen_exit_rounded,
                  label: 'Exit',
                  onTap: () => Navigator.of(context).pop(),
                ),
              ),
              Positioned(
                left: 20,
                bottom: 20,
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    _ViewportPillBtn(
                      icon: Icons.camera_alt_outlined,
                      label: 'Snap',
                      onTap: widget.onCapture,
                    ),
                    const SizedBox(height: 10),
                    FilledButton(
                      style: FilledButton.styleFrom(
                        backgroundColor: NekoTheme.danger,
                        foregroundColor: Colors.white,
                      ),
                      onPressed: widget.repo.sendStop,
                      child: const Text('STOP'),
                    ),
                  ],
                ),
              ),
              Positioned(
                right: 24,
                bottom: 16,
                child: VirtualJoystick(
                  size: 156,
                  translucent: true,
                  onMove: (x, y) => widget.repo.sendMove(x, y, widget.speedCap),
                  onRelease: () {},
                ),
              ),
            ],
          );
        },
      ),
    );
  }
}
