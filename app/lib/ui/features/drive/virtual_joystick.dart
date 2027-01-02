import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../core/neko_theme.dart';

/// Thumb-ergonomic 20 Hz virtual joystick with guaranteed zero-send on release.
class VirtualJoystick extends StatefulWidget {
  const VirtualJoystick({
    super.key,
    required this.onMove,
    required this.onRelease,
    this.size = 164,
    this.translucent = false,
  });

  final void Function(double x, double y) onMove;
  final VoidCallback onRelease;
  final double size;
  final bool translucent;

  @override
  State<VirtualJoystick> createState() => _VirtualJoystickState();
}

class _VirtualJoystickState extends State<VirtualJoystick> {
  Offset _knob = Offset.zero; // normalized [-1, 1] x [-1, 1]
  bool _active = false;
  Timer? _txTimer;

  void _startStreaming() {
    _txTimer?.cancel();
    _txTimer = Timer.periodic(const Duration(milliseconds: 50), (_) {
      if (_active) {
        // Invert dy so dragging up = positive forward throttle (+y)
        widget.onMove(_knob.dx, -_knob.dy);
      }
    });
  }

  void _updateFromLocal(Offset localPos) {
    final radius = widget.size * 0.5;
    final maxTravel = radius * 0.62;
    final delta = localPos - Offset(radius, radius);
    final dist = delta.distance;
    final clamped = dist > maxTravel
        ? Offset.fromDirection(delta.direction, maxTravel)
        : delta;

    final nx = (clamped.dx / maxTravel).clamp(-1.0, 1.0);
    final ny = (clamped.dy / maxTravel).clamp(-1.0, 1.0);

    // Small 6% center deadband for clean straight driving
    final mag = math.sqrt(nx * nx + ny * ny);
    final norm = mag < 0.06 ? Offset.zero : Offset(nx, ny);

    setState(() {
      _knob = norm;
      _active = true;
    });
    widget.onMove(norm.dx, -norm.dy);
  }

  void _endDrag() {
    _txTimer?.cancel();
    _txTimer = null;
    if (_active || _knob != Offset.zero) {
      setState(() {
        _knob = Offset.zero;
        _active = false;
      });
      widget.onMove(0.0, 0.0);
      widget.onRelease();
    }
  }

  @override
  void dispose() {
    _txTimer?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final isDark = Theme.of(context).brightness == Brightness.dark;
    final baseBg = widget.translucent
        ? Colors.black.withValues(alpha: 0.36)
        : (isDark ? NekoTheme.darkSurface : NekoTheme.lightSurface);
    final ringColor = widget.translucent
        ? Colors.white.withValues(alpha: 0.28)
        : Theme.of(context).dividerColor;
    final knobBg = _active
        ? NekoTheme.cyan
        : (widget.translucent
              ? Colors.white.withValues(alpha: 0.85)
              : Theme.of(context).colorScheme.primary);

    final radius = widget.size * 0.5;
    final maxTravel = radius * 0.62;
    final knobSize = widget.size * 0.34;

    return GestureDetector(
      behavior: HitTestBehavior.opaque,
      onPanStart: (d) {
        HapticFeedback.selectionClick();
        _updateFromLocal(d.localPosition);
        _startStreaming();
      },
      onPanUpdate: (d) => _updateFromLocal(d.localPosition),
      onPanEnd: (_) => _endDrag(),
      onPanCancel: _endDrag,
      child: SizedBox(
        width: widget.size,
        height: widget.size,
        child: Stack(
          alignment: Alignment.center,
          children: [
            Container(
              width: widget.size,
              height: widget.size,
              decoration: BoxDecoration(
                shape: BoxShape.circle,
                color: baseBg,
                border: Border.all(
                  color: _active ? NekoTheme.cyan : ringColor,
                  width: _active ? 1.5 : 1.0,
                ),
              ),
              child: CustomPaint(
                painter: _JoystickGuidePainter(color: ringColor),
              ),
            ),
            Transform.translate(
              offset: Offset(_knob.dx * maxTravel, _knob.dy * maxTravel),
              child: Container(
                width: knobSize,
                height: knobSize,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  color: knobBg,
                  border: Border.all(
                    color: _active
                        ? Colors.white.withValues(alpha: 0.65)
                        : Colors.transparent,
                    width: 2,
                  ),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _JoystickGuidePainter extends CustomPainter {
  _JoystickGuidePainter({required this.color});
  final Color color;

  @override
  void paint(Canvas canvas, Size size) {
    final c = Offset(size.width / 2, size.height / 2);
    final p = Paint()
      ..color = color.withValues(alpha: 0.55)
      ..strokeWidth = 1.0
      ..style = PaintingStyle.stroke;

    canvas.drawCircle(c, size.width * 0.28, p);
    canvas.drawLine(
      Offset(c.dx, size.height * 0.14),
      Offset(c.dx, size.height * 0.26),
      p,
    );
    canvas.drawLine(
      Offset(c.dx, size.height * 0.74),
      Offset(c.dx, size.height * 0.86),
      p,
    );
    canvas.drawLine(
      Offset(size.width * 0.14, c.dy),
      Offset(size.width * 0.26, c.dy),
      p,
    );
    canvas.drawLine(
      Offset(size.width * 0.74, c.dy),
      Offset(size.width * 0.86, c.dy),
      p,
    );
  }

  @override
  bool shouldRepaint(covariant _JoystickGuidePainter old) => old.color != color;
}
