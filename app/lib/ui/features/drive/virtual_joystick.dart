import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../core/neko_theme.dart';

/// Machined concentric 20 Hz thumbstick matching NekoRover's architectural UI.
class VirtualJoystick extends StatefulWidget {
  const VirtualJoystick({
    super.key,
    required this.onMove,
    required this.onRelease,
    this.size = 160,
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
  Offset _knob = Offset.zero;
  bool _active = false;
  Timer? _txTimer;

  void _startStreaming() {
    _txTimer?.cancel();
    _txTimer = Timer.periodic(const Duration(milliseconds: 50), (_) {
      if (_active) {
        widget.onMove(_knob.dx, -_knob.dy);
      }
    });
  }

  void _updateFromLocal(Offset localPos, {bool sendNow = false}) {
    final radius = widget.size * 0.5;
    final maxTravel = radius * 0.62;
    final delta = localPos - Offset(radius, radius);
    final dist = delta.distance;
    final clamped = dist > maxTravel
        ? Offset.fromDirection(delta.direction, maxTravel)
        : delta;

    final nx = (clamped.dx / maxTravel).clamp(-1.0, 1.0);
    final ny = (clamped.dy / maxTravel).clamp(-1.0, 1.0);

    final mag = math.sqrt(nx * nx + ny * ny);
    final norm = mag < 0.06 ? Offset.zero : Offset(nx, ny);

    setState(() {
      _knob = norm;
      _active = true;
    });
    // Send immediately on initial touch; steady-state 20 Hz transmission is owned by _txTimer
    if (sendNow) {
      widget.onMove(norm.dx, -norm.dy);
    }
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
    if (_active || _knob != Offset.zero) {
      widget.onMove(0.0, 0.0);
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    final baseBg = widget.translucent
        ? Colors.black.withValues(alpha: 0.44)
        : p.surface;
    final ringColor = widget.translucent
        ? Colors.white.withValues(alpha: 0.28)
        : p.hairlineStrong;
    final knobBg = widget.translucent
        ? Colors.white.withValues(alpha: _active ? 0.96 : 0.78)
        : p.activeBg;
    final dotColor = _active
        ? NekoTheme.ipsCyan
        : (widget.translucent ? Colors.black54 : p.activeInk.withValues(alpha: 0.45));

    final radius = widget.size * 0.5;
    final maxTravel = radius * 0.62;
    final knobSize = widget.size * 0.34;

    return GestureDetector(
      behavior: HitTestBehavior.opaque,
      onPanStart: (d) {
        HapticFeedback.selectionClick();
        _updateFromLocal(d.localPosition, sendNow: true);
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
                  color: _active ? p.activeBg : ringColor,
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
                alignment: Alignment.center,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  color: knobBg,
                ),
                child: Container(
                  width: 7,
                  height: 7,
                  decoration: BoxDecoration(
                    shape: BoxShape.circle,
                    color: dotColor,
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
      ..color = color.withValues(alpha: 0.65)
      ..strokeWidth = 1.0
      ..style = PaintingStyle.stroke;

    canvas.drawCircle(c, size.width * 0.28, p);
    canvas.drawLine(
      Offset(c.dx, size.height * 0.14),
      Offset(c.dx, size.height * 0.24),
      p,
    );
    canvas.drawLine(
      Offset(c.dx, size.height * 0.76),
      Offset(c.dx, size.height * 0.86),
      p,
    );
    canvas.drawLine(
      Offset(size.width * 0.14, c.dy),
      Offset(size.width * 0.24, c.dy),
      p,
    );
    canvas.drawLine(
      Offset(size.width * 0.76, c.dy),
      Offset(size.width * 0.86, c.dy),
      p,
    );
  }

  @override
  bool shouldRepaint(covariant _JoystickGuidePainter old) => old.color != color;
}
