import 'dart:async';
import 'dart:math' as math;

import '../models/robot_models.dart';
import 'robot_transport.dart';

/// Realistic virtual NekoRover transport for testing the entire app on a phone
/// before physical hardware arrives. Implements every `PROTOCOL.md` v1 command.
class DemoTransport extends RobotTransport {
  final _telCtrl = StreamController<Telemetry>.broadcast();
  final _connCtrl = StreamController<bool>.broadcast();
  Timer? _tickTimer;

  bool _connected = false;
  bool _apActive = false;
  int _uptimeSec = 420;
  DateTime _emoHoldUntil = DateTime.fromMillisecondsSinceEpoch(0);

  Telemetry _tel = const Telemetry(
    tofMm: 340,
    vbat: 7.92,
    batteryPct: 81,
    emotion: NekoEmotion.happy,
    drives: [82, 58, 72, 24, 16],
    mode: PetMode.auto,
    rssi: -52,
    fps: 60,
    heapKb: 148,
    psramKb: 7780,
  );

  int _aff = 68;
  int _play = 64;
  int _cud = 72;
  int _bold = 56;
  int _pets = 18;
  int _voice = 9;
  int _tick = 0;

  @override
  TransportKind get kind => TransportKind.demo;

  @override
  bool get isConnected => _connected;

  @override
  String get connectionLabel => 'Demo Rover (Simulated)';

  @override
  Stream<Telemetry> get telemetryStream => _telCtrl.stream;

  @override
  Stream<bool> get connectionStream => _connCtrl.stream;

  @override
  Future<bool> connect() async {
    _connected = true;
    _connCtrl.add(true);
    _telCtrl.add(_tel);
    _tickTimer?.cancel();
    _tickTimer = Timer.periodic(const Duration(milliseconds: 200), (_) {
      if (!_connected) return;
      _tick++;
      if (_tick % 5 == 0) _uptimeSec++;

      final now = DateTime.now();
      var emo = _tel.emotion;
      if (now.isAfter(_emoHoldUntil)) {
        emo = switch (_tel.mode) {
          PetMode.sleep => NekoEmotion.sleepy,
          PetMode.dance => NekoEmotion.laughing,
          PetMode.follow => NekoEmotion.winking,
          PetMode.manual => NekoEmotion.neutral,
          PetMode.auto => (_tick % 60 < 20)
              ? NekoEmotion.happy
              : (_tick % 60 < 40)
              ? NekoEmotion.neutral
              : NekoEmotion.relaxed,
        };
      }

      final wave = (math.sin(_tick * 0.14) * 35).round();
      _tel = _tel.copyWith(
        tofMm: (340 + wave).clamp(95, 780),
        emotion: emo,
        rssi: -52 + (_tick % 3) - 1,
      );
      _telCtrl.add(_tel);
    });
    return true;
  }

  @override
  Future<void> disconnect() async {
    _tickTimer?.cancel();
    _tickTimer = null;
    _connected = false;
    _connCtrl.add(false);
  }

  @override
  void sendMove(double x, double y, double speed) {
    if (!_connected) return;
    if (_tel.mode != PetMode.manual) {
      _tel = _tel.copyWith(mode: PetMode.manual);
    }
    if (x.abs() > 0.1 || y.abs() > 0.1) {
      _tel = _tel.copyWith(emotion: NekoEmotion.happy);
      _emoHoldUntil = DateTime.now().add(const Duration(milliseconds: 800));
    }
    _telCtrl.add(_tel);
  }

  @override
  Future<void> sendStop() async {
    _tel = _tel.copyWith(mode: PetMode.manual, emotion: NekoEmotion.neutral);
    _telCtrl.add(_tel);
  }

  @override
  Future<Map<String, dynamic>?> sendCommand(
    String topic,
    Map<String, dynamic> params, {
    Duration timeout = const Duration(seconds: 5),
  }) async {
    if (!_connected) return null;
    await Future<void>.delayed(const Duration(milliseconds: 35));

    switch (topic) {
      case 'mode':
        final mode = PetMode.fromWire(params['m'] as String?);
        _tel = _tel.copyWith(
          mode: mode,
          emotion: mode == PetMode.sleep
              ? NekoEmotion.sleepy
              : mode == PetMode.dance
              ? NekoEmotion.laughing
              : NekoEmotion.happy,
        );
        _emoHoldUntil = DateTime.now().add(const Duration(seconds: 3));
        _telCtrl.add(_tel);
        return {'ok': true};

      case 'pet.emo':
        final emo = NekoEmotion.fromWire(params['e'] as String?);
        final dur = (params['dur'] as num?)?.toInt() ?? 4000;
        _tel = _tel.copyWith(emotion: emo);
        _emoHoldUntil = DateTime.now().add(Duration(milliseconds: dur));
        if (emo == NekoEmotion.loving || emo == NekoEmotion.happy) {
          _pets++;
          _cud = (_cud + 1).clamp(0, 100);
          _aff = (_aff + 1).clamp(0, 100);
        }
        _telCtrl.add(_tel);
        return {'ok': true};

      case 'pet.sfx':
      case 'pet.vol':
      case 'pet.led':
      case 'cam.cfg':
      case 'sys.cal':
      case 'wifi.set':
        return {'ok': true};

      case 'pet.mem':
        if (params['action'] == 'reset') {
          _aff = 50;
          _play = 50;
          _cud = 50;
          _bold = 50;
          _pets = 0;
          _voice = 0;
        }
        final bond = (_pets >= 45 && _aff >= 78)
            ? 2
            : (_pets >= 12 && _aff >= 55)
            ? 1
            : 0;
        return {
          'ok': true,
          'p': {
            'aff': _aff,
            'play': _play,
            'cud': _cud,
            'bold': _bold,
            'bond': bond,
            'pets': _pets,
            'voice': _voice,
            'up_m': _uptimeSec ~/ 60,
          },
        };

      case 'sys.info':
        return {
          'ok': true,
          'p': {
            'fw': '1.4.0',
            'board': 'esp32s3-n16r8',
            'up_s': _uptimeSec,
            'voice': true,
            'ap': _apActive,
            'ip': _apActive ? '192.168.4.1' : '192.168.1.42',
          },
        };

      case 'wifi.ap':
        _apActive = (params['en'] as bool?) ?? false;
        return {
          'ok': true,
          'p': {
            'ap': _apActive,
            'ssid': 'NekoRover-Setup',
            'ip': '192.168.4.1',
          },
        };

      case 'sys.selftest':
        return {
          'ok': true,
          'p': {
            'tof_ok': true,
            'tof_mm': _tel.tofMm,
            'imu_ok': true,
            'tilt': 1,
            'cliff_mv': 210,
            'vbat': _tel.vbat,
            'cam_sleep_ok': true,
            'heap_kb': _tel.heapKb,
            'psram_kb': _tel.psramKb,
          },
        };

      default:
        return {'ok': false, 'err': 'unknown_topic'};
    }
  }
}
