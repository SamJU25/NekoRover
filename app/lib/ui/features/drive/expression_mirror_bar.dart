import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../core/neko_eye_painter.dart';
import '../../core/neko_theme.dart';

/// Persistent compact live facial expression mirror bar so the user always
/// sees NekoRover's real-time eye expression even when facing away or in FPV.
class ExpressionMirrorBar extends StatelessWidget {
  const ExpressionMirrorBar({
    super.key,
    required this.telemetry,
    required this.transportKind,
    this.gazeX = 0.0,
    this.gazeY = 0.0,
    this.onTapEmotion,
  });

  final Telemetry telemetry;
  final TransportKind transportKind;
  final double gazeX;
  final double gazeY;
  final VoidCallback? onTapEmotion;

  @override
  Widget build(BuildContext context) {
    final isDark = Theme.of(context).brightness == Brightness.dark;
    final muted = isDark ? NekoTheme.darkMuted : NekoTheme.lightMuted;
    final batColor = telemetry.charging
        ? NekoTheme.cyanDim
        : telemetry.lowBattery
        ? NekoTheme.danger
        : NekoTheme.ok;

    return Card(
      child: InkWell(
        onTap: onTapEmotion,
        borderRadius: BorderRadius.circular(14),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 8),
          child: Row(
            children: [
              SizedBox(
                width: 58,
                height: 46,
                child: NekoEyeDisplay(
                  emotion: telemetry.emotion,
                  gazeX: gazeX,
                  gazeY: gazeY,
                  compact: true,
                ),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    Row(
                      children: [
                        Text(
                          telemetry.emotion.label,
                          style: const TextStyle(
                            fontSize: 14,
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                        const SizedBox(width: 6),
                        Container(
                          padding: const EdgeInsets.symmetric(
                            horizontal: 6,
                            vertical: 2,
                          ),
                          decoration: BoxDecoration(
                            color: Theme.of(
                              context,
                            ).colorScheme.primary.withValues(alpha: 0.08),
                            borderRadius: BorderRadius.circular(6),
                          ),
                          child: Text(
                            telemetry.mode.label.toUpperCase(),
                            style: NekoTheme.mono(
                              context,
                              size: 10,
                              weight: FontWeight.w600,
                            ),
                          ),
                        ),
                      ],
                    ),
                    const SizedBox(height: 2),
                    Text(
                      '${transportKind.label} · ToF ${telemetry.tofMm > 0 ? '${telemetry.tofMm} mm' : 'Clear'}',
                      style: NekoTheme.mono(context, size: 11, color: muted),
                      overflow: TextOverflow.ellipsis,
                    ),
                  ],
                ),
              ),
              Column(
                crossAxisAlignment: CrossAxisAlignment.end,
                mainAxisSize: MainAxisSize.min,
                children: [
                  Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Icon(
                        telemetry.charging
                            ? Icons.bolt_rounded
                            : Icons.battery_std_rounded,
                        size: 15,
                        color: batColor,
                      ),
                      Text(
                        '${telemetry.batteryPct}%',
                        style: NekoTheme.mono(
                          context,
                          size: 12,
                          weight: FontWeight.w600,
                          color: batColor,
                        ),
                      ),
                    ],
                  ),
                  Text(
                    '${telemetry.vbat.toStringAsFixed(2)}V',
                    style: NekoTheme.mono(context, size: 10, color: muted),
                  ),
                ],
              ),
            ],
          ),
        ),
      ),
    );
  }
}
