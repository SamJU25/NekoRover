import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../../data/models/robot_models.dart';
import 'neko_theme.dart';

/// Live 60 fps cyan `#00E5FF` eye mirror matching NekoRover's 1.69" IPS display.
class NekoEyeDisplay extends StatefulWidget {
  const NekoEyeDisplay({
    super.key,
    required this.emotion,
    this.gazeX = 0.0,
    this.gazeY = 0.0,
    this.compact = false,
  });

  final NekoEmotion emotion;
  final double gazeX;
  final double gazeY;
  final bool compact;

  @override
  State<NekoEyeDisplay> createState() => _NekoEyeDisplayState();
}

class _NekoEyeDisplayState extends State<NekoEyeDisplay>
    with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl;

  @override
  void initState() {
    super.initState();
    _ctrl = AnimationController(
      vsync: this,
      duration: const Duration(seconds: 4),
    )..repeat();
  }

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return ClipRRect(
      borderRadius: BorderRadius.circular(widget.compact ? 10 : 16),
      child: Container(
        color: const Color(0xFF07090B),
        child: AnimatedBuilder(
          animation: _ctrl,
          builder: (context, _) {
            return CustomPaint(
              painter: _NekoEyePainter(
                emotion: widget.emotion,
                phase: _ctrl.value,
                gazeX: widget.gazeX,
                gazeY: widget.gazeY,
              ),
              size: Size.infinite,
            );
          },
        ),
      ),
    );
  }
}

class _NekoEyePainter extends CustomPainter {
  _NekoEyePainter({
    required this.emotion,
    required this.phase,
    required this.gazeX,
    required this.gazeY,
  });

  final NekoEmotion emotion;
  final double phase;
  final double gazeX;
  final double gazeY;

  @override
  void paint(Canvas canvas, Size size) {
    final w = size.width;
    final h = size.height;
    final cx = w * 0.5;
    final cy = h * 0.5;

    final eyeW = w * 0.24;
    final eyeH = h * 0.52;
    final gap = w * 0.20;

    // Periodic natural blink near end of 4s cycle
    final blinkWindow = (phase > 0.92 && phase < 0.97)
        ? math.sin(((phase - 0.92) / 0.05) * math.pi)
        : 0.0;
    final breath = math.sin(phase * math.pi * 2) * h * 0.02;

    final gx = gazeX.clamp(-1.0, 1.0) * w * 0.06;
    final gy = gazeY.clamp(-1.0, 1.0) * h * 0.06;

    final fill = Paint()
      ..color = NekoTheme.cyan
      ..style = PaintingStyle.fill
      ..isAntiAlias = true;

    final stroke = Paint()
      ..color = NekoTheme.cyan
      ..style = PaintingStyle.stroke
      ..strokeWidth = math.max(2.5, h * 0.085)
      ..strokeCap = StrokeCap.round
      ..isAntiAlias = true;

    final leftCenter = Offset(cx - gap + gx, cy + gy + breath);
    final rightCenter = Offset(cx + gap + gx, cy + gy + breath);

    switch (emotion) {
      case NekoEmotion.happy:
      case NekoEmotion.laughing:
        _drawHappyArc(canvas, leftCenter, eyeW, eyeH * 0.55, stroke);
        _drawHappyArc(canvas, rightCenter, eyeW, eyeH * 0.55, stroke);
        break;

      case NekoEmotion.loving:
      case NekoEmotion.kissy:
        _drawHeart(canvas, leftCenter, eyeW * 0.58, fill);
        _drawHeart(canvas, rightCenter, eyeW * 0.58, fill);
        break;

      case NekoEmotion.sleepy:
      case NekoEmotion.relaxed:
        final sleepH = emotion == NekoEmotion.sleepy
            ? eyeH * 0.14
            : eyeH * 0.28;
        _drawRoundedEye(canvas, leftCenter, eyeW, sleepH, fill);
        _drawRoundedEye(canvas, rightCenter, eyeW, sleepH, fill);
        break;

      case NekoEmotion.winking:
        _drawRoundedEye(
          canvas,
          leftCenter,
          eyeW,
          eyeH * (1 - blinkWindow * 0.85),
          fill,
        );
        _drawHappyArc(canvas, rightCenter, eyeW, eyeH * 0.45, stroke);
        break;

      case NekoEmotion.cool:
        _drawRoundedEye(canvas, leftCenter, eyeW * 1.12, eyeH * 0.42, fill);
        _drawRoundedEye(canvas, rightCenter, eyeW * 1.12, eyeH * 0.42, fill);
        canvas.drawLine(
          Offset(leftCenter.dx + eyeW * 0.5, leftCenter.dy),
          Offset(rightCenter.dx - eyeW * 0.5, rightCenter.dy),
          stroke..strokeWidth = math.max(2.0, h * 0.06),
        );
        break;

      case NekoEmotion.shocked:
        final pulse = 1.0 + math.sin(phase * math.pi * 8) * 0.05;
        canvas.drawCircle(leftCenter, eyeW * 0.48 * pulse, fill);
        canvas.drawCircle(rightCenter, eyeW * 0.48 * pulse, fill);
        break;

      case NekoEmotion.angry:
        _drawSlantedEye(canvas, leftCenter, eyeW, eyeH * 0.65, 0.28, fill);
        _drawSlantedEye(canvas, rightCenter, eyeW, eyeH * 0.65, -0.28, fill);
        break;

      case NekoEmotion.sad:
      case NekoEmotion.crying:
        _drawSlantedEye(canvas, leftCenter, eyeW, eyeH * 0.62, -0.22, fill);
        _drawSlantedEye(canvas, rightCenter, eyeW, eyeH * 0.62, 0.22, fill);
        if (emotion == NekoEmotion.crying) {
          final tearY = (phase * 2.0 % 1.0) * h * 0.22;
          canvas.drawCircle(
            Offset(leftCenter.dx, leftCenter.dy + eyeH * 0.42 + tearY),
            math.max(2.0, h * 0.05),
            fill,
          );
          canvas.drawCircle(
            Offset(rightCenter.dx, rightCenter.dy + eyeH * 0.42 + tearY),
            math.max(2.0, h * 0.05),
            fill,
          );
        }
        break;

      case NekoEmotion.confused:
        _drawRoundedEye(canvas, leftCenter, eyeW * 0.92, eyeH * 0.72, fill);
        _drawRoundedEye(
          canvas,
          rightCenter.translate(0, -h * 0.05),
          eyeW * 1.12,
          eyeH * 0.95,
          fill,
        );
        break;

      case NekoEmotion.dizzy:
        final angle = phase * math.pi * 4;
        _drawCrossEye(canvas, leftCenter, eyeW * 0.45, angle, stroke);
        _drawCrossEye(canvas, rightCenter, eyeW * 0.45, -angle, stroke);
        break;

      case NekoEmotion.embarrassed:
        _drawRoundedEye(canvas, leftCenter, eyeW * 0.9, eyeH * 0.68, fill);
        _drawRoundedEye(canvas, rightCenter, eyeW * 0.9, eyeH * 0.68, fill);
        final blush = Paint()
          ..color = const Color(0x66FF6B9A)
          ..style = PaintingStyle.fill;
        canvas.drawOval(
          Rect.fromCenter(
            center: leftCenter.translate(-eyeW * 0.2, eyeH * 0.55),
            width: eyeW * 0.65,
            height: eyeH * 0.22,
          ),
          blush,
        );
        canvas.drawOval(
          Rect.fromCenter(
            center: rightCenter.translate(eyeW * 0.2, eyeH * 0.55),
            width: eyeW * 0.65,
            height: eyeH * 0.22,
          ),
          blush,
        );
        break;

      case NekoEmotion.neutral:
        final openH = math.max(h * 0.08, eyeH * (1 - blinkWindow * 0.9));
        _drawRoundedEye(canvas, leftCenter, eyeW, openH, fill);
        _drawRoundedEye(canvas, rightCenter, eyeW, openH, fill);
        break;
    }
  }

  void _drawRoundedEye(
    Canvas canvas,
    Offset center,
    double w,
    double h,
    Paint paint,
  ) {
    final rect = Rect.fromCenter(center: center, width: w, height: h);
    canvas.drawRRect(
      RRect.fromRectAndRadius(rect, Radius.circular(math.min(w, h) * 0.36)),
      paint,
    );
  }

  void _drawHappyArc(
    Canvas canvas,
    Offset center,
    double w,
    double h,
    Paint paint,
  ) {
    final rect = Rect.fromCenter(
      center: center.translate(0, h * 0.22),
      width: w,
      height: h,
    );
    canvas.drawArc(rect, math.pi, math.pi, false, paint);
  }

  void _drawHeart(Canvas canvas, Offset c, double r, Paint paint) {
    final path = Path()
      ..moveTo(c.dx, c.dy + r * 0.72)
      ..cubicTo(
        c.dx - r * 1.1,
        c.dy + r * 0.05,
        c.dx - r * 0.95,
        c.dy - r * 0.95,
        c.dx,
        c.dy - r * 0.3,
      )
      ..cubicTo(
        c.dx + r * 0.95,
        c.dy - r * 0.95,
        c.dx + r * 1.1,
        c.dy + r * 0.05,
        c.dx,
        c.dy + r * 0.72,
      )
      ..close();
    canvas.drawPath(path, paint);
  }

  void _drawSlantedEye(
    Canvas canvas,
    Offset c,
    double w,
    double h,
    double tilt,
    Paint paint,
  ) {
    canvas.save();
    canvas.translate(c.dx, c.dy);
    canvas.rotate(tilt);
    _drawRoundedEye(canvas, Offset.zero, w, h, paint);
    canvas.restore();
  }

  void _drawCrossEye(
    Canvas canvas,
    Offset c,
    double r,
    double angle,
    Paint paint,
  ) {
    canvas.save();
    canvas.translate(c.dx, c.dy);
    canvas.rotate(angle);
    canvas.drawLine(Offset(-r, -r), Offset(r, r), paint);
    canvas.drawLine(Offset(r, -r), Offset(-r, r), paint);
    canvas.restore();
  }

  @override
  bool shouldRepaint(covariant _NekoEyePainter old) =>
      old.emotion != emotion ||
      old.phase != phase ||
      old.gazeX != gazeX ||
      old.gazeY != gazeY;
}
