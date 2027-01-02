import 'package:material_ui/material_ui.dart';

import '../../../data/models/robot_models.dart';
import '../../core/neko_controls.dart';
import '../../core/neko_eye_painter.dart';
import '../../core/neko_theme.dart';

/// Persistent live facial expression mirror bar matching the architectural website.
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
    final p = NekoTheme.of(context);
    final batColor = telemetry.charging
        ? p.accent
        : telemetry.lowBattery
        ? p.crit
        : p.ok;

    return GestureDetector(
      onTap: onTapEmotion,
      child: NekoPanel(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 8),
        child: Row(
          children: [
            SizedBox(
              width: 56,
              height: 44,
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
                        style: TextStyle(
                          fontSize: 13.5,
                          fontWeight: FontWeight.w600,
                          color: p.text,
                        ),
                      ),
                      const SizedBox(width: 8),
                      Text(
                        telemetry.mode.label,
                        style: NekoTheme.mono(
                          context,
                          size: 11,
                          color: p.text3,
                        ),
                      ),
                    ],
                  ),
                  const SizedBox(height: 2),
                  Text(
                    '${transportKind.label} · ToF ${telemetry.tofMm > 0 ? '${telemetry.tofMm} mm' : 'Clear'}',
                    style: NekoTheme.mono(context, size: 11, color: p.text2),
                    overflow: TextOverflow.ellipsis,
                  ),
                ],
              ),
            ),
            Column(
              crossAxisAlignment: CrossAxisAlignment.end,
              mainAxisSize: MainAxisSize.min,
              children: [
                Text(
                  '${telemetry.batteryPct}%',
                  style: NekoTheme.mono(
                    context,
                    size: 12.5,
                    weight: FontWeight.w500,
                    color: batColor,
                  ),
                ),
                Text(
                  '${telemetry.vbat.toStringAsFixed(2)}V',
                  style: NekoTheme.mono(context, size: 10.5, color: p.text3),
                ),
              ],
            ),
          ],
        ),
      ),
    );
  }
}
