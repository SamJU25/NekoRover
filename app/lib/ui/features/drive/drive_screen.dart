import 'package:flutter/services.dart';
import 'package:http/http.dart' as http;
import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../core/neko_controls.dart';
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
  final _gaze = ValueNotifier<Offset>(Offset.zero);
  bool _capturing = false;

  @override
  void dispose() {
    _gaze.dispose();
    super.dispose();
  }

  Future<void> _capturePhoto(BuildContext targetCtx) async {
    final wifi = widget.repo.activeWifi;
    if (wifi == null || wifi.authToken == null) {
      if (targetCtx.mounted) {
        ScaffoldMessenger.of(targetCtx).showSnackBar(
          const SnackBar(
            content: Text('Connect Wi-Fi or Direct Wi-Fi to capture photos'),
          ),
        );
      }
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
      if (!targetCtx.mounted) return;
      if (resp.statusCode == 200 && resp.bodyBytes.isNotEmpty) {
        await showDialog<void>(
          context: targetCtx,
          builder: (ctx) => AlertDialog(
            title: const Text('Snapshot'),
            content: ClipRRect(
              borderRadius: BorderRadius.circular(4),
              child: Image.memory(resp.bodyBytes, fit: BoxFit.contain),
            ),
            actions: [
              TextButton(
                onPressed: () => Navigator.of(ctx).pop(),
                child: const Text('Close'),
              ),
            ],
          ),
        );
      } else {
        ScaffoldMessenger.of(targetCtx).showSnackBar(
          SnackBar(content: Text('Snapshot failed (HTTP ${resp.statusCode})')),
        );
      }
    } catch (_) {
      if (targetCtx.mounted) {
        ScaffoldMessenger.of(targetCtx).showSnackBar(
          const SnackBar(content: Text('Snapshot request timed out')),
        );
      }
    } finally {
      if (mounted) setState(() => _capturing = false);
    }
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
    if (t.isFlipped) return 'Rover flipped — set upright to resume';
    if (t.cliffTriggered) return 'Table edge detected — cliff guard active';
    if (t.obstacleClose) return 'Obstacle close (${t.tofMm} mm)';
    if (t.lowBattery) return 'Low battery (${t.batteryPct}%) — connect USB-C';
    return null;
  }

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return ListenableBuilder(
      listenable: widget.repo,
      builder: (context, _) {
        final tel = widget.repo.telemetry;
        final kind = widget.repo.transportKind;
        final warning = widget.repo.isConnected ? _safetyWarning(tel) : null;
        final wifi = widget.repo.activeWifi;
        final showMjpeg = widget.repo.fpvEnabled && wifi != null;

        return SafeArea(
          child: Container(
            color: p.canvas,
            padding: const EdgeInsets.fromLTRB(12, 10, 12, 12),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                if (warning != null) ...[
                  Container(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 10,
                      vertical: 8,
                    ),
                    decoration: BoxDecoration(
                      color: p.surface,
                      borderRadius: BorderRadius.circular(4),
                      border: Border.all(color: p.crit, width: 1),
                    ),
                    child: Row(
                      children: [
                        Container(
                          width: 7,
                          height: 7,
                          decoration: BoxDecoration(
                            shape: BoxShape.circle,
                            color: p.crit,
                          ),
                        ),
                        const SizedBox(width: 8),
                        Expanded(
                          child: Text(
                            warning,
                            style: TextStyle(
                              fontSize: 12,
                              fontWeight: FontWeight.w500,
                              color: p.crit,
                            ),
                          ),
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 8),
                ],

                // Framed 1.69" IPS / FPV Camera Viewport (the one rich visual moment)
                Expanded(
                  child: Container(
                    decoration: BoxDecoration(
                      color: NekoTheme.ipsBlack,
                      borderRadius: BorderRadius.circular(6),
                      border: Border.all(color: p.hairlineStrong, width: 1),
                    ),
                    clipBehavior: Clip.antiAlias,
                    child: Stack(
                      fit: StackFit.expand,
                      children: [
                        if (showMjpeg)
                          MjpegViewport(streamUrl: wifi.fpvStreamUrl)
                        else
                          ValueListenableBuilder<Offset>(
                            valueListenable: _gaze,
                            builder: (_, g, _) => NekoEyeDisplay(
                              emotion: tel.emotion,
                              gazeX: g.dx,
                              gazeY: g.dy,
                            ),
                          ),
                        Positioned(
                          top: 8,
                          left: 8,
                          child: Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 8,
                              vertical: 4,
                            ),
                            decoration: BoxDecoration(
                              color: Colors.black.withValues(alpha: 0.65),
                              borderRadius: BorderRadius.circular(4),
                              border: Border.all(
                                color: Colors.white.withValues(alpha: 0.14),
                              ),
                            ),
                            child: Row(
                              mainAxisSize: MainAxisSize.min,
                              children: [
                                Container(
                                  width: 6,
                                  height: 6,
                                  decoration: BoxDecoration(
                                    shape: BoxShape.circle,
                                    color: showMjpeg
                                        ? p.crit
                                        : (widget.repo.isConnected
                                              ? NekoTheme.ipsCyan
                                              : Colors.white38),
                                  ),
                                ),
                                const SizedBox(width: 6),
                                Text(
                                  showMjpeg
                                      ? 'FPV Live'
                                      : (widget.repo.isConnected
                                            ? 'Face Mirror'
                                            : 'Offline'),
                                  style: NekoTheme.mono(
                                    context,
                                    size: 10.5,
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
                              _ViewportBtn(
                                icon: widget.repo.fpvEnabled
                                    ? Icons.videocam_rounded
                                    : Icons.videocam_off_outlined,
                                label: 'FPV',
                                active: widget.repo.fpvEnabled,
                                onTap: kind.supportsMedia
                                    ? () => widget.repo.setFpvEnabled(
                                        !widget.repo.fpvEnabled,
                                      )
                                    : null,
                              ),
                              const SizedBox(width: 6),
                              _ViewportBtn(
                                icon: _capturing
                                    ? Icons.hourglass_top_rounded
                                    : Icons.camera_alt_outlined,
                                label: 'Snap',
                                onTap: _capturing
                                    ? null
                                    : () => _capturePhoto(context),
                              ),
                              const SizedBox(width: 6),
                              _ViewportBtn(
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
                ValueListenableBuilder<Offset>(
                  valueListenable: _gaze,
                  builder: (_, g, _) => ExpressionMirrorBar(
                    telemetry: tel,
                    transportKind: kind,
                    gazeX: g.dx,
                    gazeY: g.dy,
                    onTapEmotion: widget.onOpenPetTab,
                  ),
                ),

                const SizedBox(height: 10),

                // Lower Control Deck Panel (full-width mode switch -> zero cramping on 360dp phones!)
                NekoPanel(
                  padding: const EdgeInsets.all(12),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      NekoSegmented<PetMode>(
                        items: const [
                          (PetMode.auto, 'Auto'),
                          (PetMode.follow, 'Follow'),
                          (PetMode.manual, 'Drive'),
                        ],
                        selected: (tel.mode == PetMode.auto ||
                                tel.mode == PetMode.follow ||
                                tel.mode == PetMode.manual)
                            ? tel.mode
                            : null,
                        onChanged: widget.repo.setMode,
                      ),
                      const SizedBox(height: 12),
                      Row(
                        crossAxisAlignment: CrossAxisAlignment.center,
                        children: [
                          Expanded(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.stretch,
                              mainAxisSize: MainAxisSize.min,
                              children: [
                                Row(
                                  mainAxisAlignment:
                                      MainAxisAlignment.spaceBetween,
                                  children: [
                                    Text(
                                      'Speed cap',
                                      style: TextStyle(
                                        fontSize: 12,
                                        color: p.text2,
                                      ),
                                    ),
                                    Text(
                                      '${(_speedCap * 100).round()}%',
                                      style: NekoTheme.mono(
                                        context,
                                        size: 11.5,
                                        weight: FontWeight.w500,
                                      ),
                                    ),
                                  ],
                                ),
                                Slider(
                                  value: _speedCap,
                                  min: 0.30,
                                  max: 1.0,
                                  onChanged: (v) =>
                                      setState(() => _speedCap = v),
                                ),
                                const SizedBox(height: 6),
                                NekoButton(
                                  label: 'STOP',
                                  icon: Icons.stop_rounded,
                                  variant: NekoButtonVariant.danger,
                                  height: 42,
                                  expand: true,
                                  onTap: () {
                                    HapticFeedback.heavyImpact();
                                    widget.repo.sendStop();
                                  },
                                ),
                              ],
                            ),
                          ),
                          const SizedBox(width: 14),
                          VirtualJoystick(
                            size: 144,
                            onMove: (x, y) {
                              _gaze.value = Offset(x, -y);
                              widget.repo.sendMove(x, y, _speedCap);
                            },
                            onRelease: () => _gaze.value = Offset.zero,
                          ),
                        ],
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

class _ViewportBtn extends StatelessWidget {
  const _ViewportBtn({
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
      color: active ? Colors.white : Colors.black.withValues(alpha: 0.62),
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(4),
        side: BorderSide(
          color: active
              ? Colors.white
              : Colors.white.withValues(alpha: 0.16),
        ),
      ),
      child: InkWell(
        onTap: onTap,
        borderRadius: BorderRadius.circular(4),
        child: Padding(
          padding: EdgeInsets.symmetric(
            horizontal: label.isEmpty ? 7 : 9,
            vertical: 5,
          ),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(
                icon,
                size: 14,
                color: active ? const Color(0xFF14161A) : Colors.white,
              ),
              if (label.isNotEmpty) ...[
                const SizedBox(width: 4),
                Text(
                  label,
                  style: TextStyle(
                    fontSize: 11.5,
                    fontWeight: FontWeight.w500,
                    color: active ? const Color(0xFF14161A) : Colors.white,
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
  final Future<void> Function(BuildContext) onCapture;

  @override
  State<_LandscapeFpvScreen> createState() => _LandscapeFpvScreenState();
}

class _LandscapeFpvScreenState extends State<_LandscapeFpvScreen> {
  bool _autoEnabledFpv = false;

  @override
  void initState() {
    super.initState();
    SystemChrome.setPreferredOrientations([
      DeviceOrientation.landscapeLeft,
      DeviceOrientation.landscapeRight,
    ]);
    SystemChrome.setEnabledSystemUIMode(SystemUiMode.immersiveSticky);
    if (widget.repo.transportKind.supportsMedia && !widget.repo.fpvEnabled) {
      _autoEnabledFpv = true;
      widget.repo.setFpvEnabled(true);
    }
  }

  @override
  void dispose() {
    if (_autoEnabledFpv && widget.repo.fpvEnabled) {
      widget.repo.setFpvEnabled(false);
    }
    SystemChrome.setPreferredOrientations([]);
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
                top: 12,
                left: 12,
                child: Container(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 8,
                    vertical: 6,
                  ),
                  decoration: BoxDecoration(
                    color: Colors.black.withValues(alpha: 0.68),
                    borderRadius: BorderRadius.circular(4),
                    border: Border.all(
                      color: Colors.white.withValues(alpha: 0.16),
                    ),
                  ),
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      SizedBox(
                        width: 38,
                        height: 28,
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
                top: 12,
                right: 12,
                child: _ViewportBtn(
                  icon: Icons.fullscreen_exit_rounded,
                  label: 'Exit',
                  onTap: () => Navigator.of(context).pop(),
                ),
              ),
              Positioned(
                left: 18,
                bottom: 18,
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    _ViewportBtn(
                      icon: Icons.camera_alt_outlined,
                      label: 'Snap',
                      onTap: () => widget.onCapture(context),
                    ),
                    const SizedBox(height: 8),
                    NekoButton(
                      label: 'STOP',
                      variant: NekoButtonVariant.danger,
                      onTap: widget.repo.sendStop,
                    ),
                  ],
                ),
              ),
              Positioned(
                right: 22,
                bottom: 14,
                child: VirtualJoystick(
                  size: 148,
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
