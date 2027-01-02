import 'dart:async';
import '../models/robot_models.dart';

abstract class RobotTransport {
  TransportKind get kind;
  bool get isConnected;
  String get connectionLabel;
  String? get host => null;
  String? get authToken => null;

  Stream<Telemetry> get telemetryStream;
  Stream<bool> get connectionStream;

  Future<bool> connect();
  Future<void> disconnect();

  /// Fire-and-forget 20 Hz joystick velocity frame (x: turn -1..1, y: throttle -1..1).
  void sendMove(double x, double y, double speed);

  /// Immediate stop command.
  Future<void> sendStop();

  /// Unified JSON protocol request-response (`PROTOCOL.md` v1).
  Future<Map<String, dynamic>?> sendCommand(
    String topic,
    Map<String, dynamic> params, {
    Duration timeout = const Duration(seconds: 5),
  });
}
