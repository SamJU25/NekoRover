import 'dart:async';
import 'dart:convert';

import 'package:flutter_blue_plus/flutter_blue_plus.dart';

import '../models/robot_models.dart';
import 'robot_transport.dart';

class BleTransport extends RobotTransport {
  static final Guid svcUuid = Guid('6e400001-b5a3-f393-e0a9-e50e24dcca9e');
  static final Guid cmdRxUuid = Guid('6e400002-b5a3-f393-e0a9-e50e24dcca9e');
  static final Guid sysRxUuid = Guid('6e400003-b5a3-f393-e0a9-e50e24dcca9e');
  static final Guid telTxUuid = Guid('6e400004-b5a3-f393-e0a9-e50e24dcca9e');

  BluetoothDevice? _device;
  BluetoothCharacteristic? _cmdRx;
  BluetoothCharacteristic? _sysRx;
  BluetoothCharacteristic? _telTx;
  StreamSubscription<List<int>>? _notifySub;
  StreamSubscription<BluetoothConnectionState>? _stateSub;

  final _telCtrl = StreamController<Telemetry>.broadcast();
  final _connCtrl = StreamController<bool>.broadcast();
  final Map<int, Completer<Map<String, dynamic>?>> _pending = {};

  int _nextId = 1;
  bool _connected = false;
  bool _writingMove = false;

  @override
  TransportKind get kind => TransportKind.ble;

  @override
  bool get isConnected => _connected;

  @override
  String get connectionLabel =>
      _device != null ? 'BLE (${_device!.platformName})' : 'Bluetooth LE';

  @override
  Stream<Telemetry> get telemetryStream => _telCtrl.stream;

  @override
  Stream<bool> get connectionStream => _connCtrl.stream;

  @override
  Future<bool> connect() async {
    await disconnect();
    try {
      BluetoothDevice? target;
      final scanCompleter = Completer<BluetoothDevice?>();

      final scanSub = FlutterBluePlus.scanResults.listen((results) {
        for (final r in results) {
          final hasSvc = r.advertisementData.serviceUuids.contains(svcUuid);
          final nameMatch = r.device.platformName == 'NekoRover';
          if (hasSvc || nameMatch) {
            if (!scanCompleter.isCompleted) {
              scanCompleter.complete(r.device);
            }
            break;
          }
        }
      });

      await FlutterBluePlus.startScan(
        withServices: [svcUuid],
        timeout: const Duration(seconds: 6),
      );
      target = await scanCompleter.future.timeout(
        const Duration(seconds: 6),
        onTimeout: () => null,
      );
      await FlutterBluePlus.stopScan();
      await scanSub.cancel();

      if (target == null) return false;
      _device = target;

      await target.connect(
        license: License.free,
        timeout: const Duration(seconds: 8),
      );
      try {
        await target.requestMtu(247);
      } catch (_) {}

      final services = await target.discoverServices();
      for (final s in services) {
        if (s.uuid == svcUuid) {
          for (final c in s.characteristics) {
            if (c.uuid == cmdRxUuid) _cmdRx = c;
            if (c.uuid == sysRxUuid) _sysRx = c;
            if (c.uuid == telTxUuid) _telTx = c;
          }
        }
      }

      if (_cmdRx == null || _sysRx == null || _telTx == null) {
        await disconnect();
        return false;
      }

      await _telTx!.setNotifyValue(true);
      _notifySub = _telTx!.onValueReceived.listen(_onNotify);
      _stateSub = target.connectionState.listen((st) {
        if (st == BluetoothConnectionState.disconnected) {
          _handleDrop();
        }
      });

      _connected = true;
      _connCtrl.add(true);
      return true;
    } catch (_) {
      await disconnect();
      return false;
    }
  }

  void _onNotify(List<int> bytes) {
    if (bytes.isEmpty) return;
    try {
      final json = jsonDecode(utf8.decode(bytes)) as Map<String, dynamic>;
      final topic = json['t'] as String?;
      if (topic == 'tel') {
        final p = json['p'] as Map<String, dynamic>?;
        if (p != null) {
          _telCtrl.add(Telemetry.fromJson(p));
        }
      } else if (topic == 'ack') {
        final id = (json['id'] as num?)?.toInt();
        if (id != null && _pending.containsKey(id)) {
          _pending.remove(id)?.complete(json);
        }
      }
    } catch (_) {}
  }

  void _handleDrop() {
    if (!_connected) return;
    _connected = false;
    for (final c in _pending.values) {
      if (!c.isCompleted) c.complete(null);
    }
    _pending.clear();
    _connCtrl.add(false);
  }

  @override
  Future<void> disconnect() async {
    _connected = false;
    await _notifySub?.cancel();
    await _stateSub?.cancel();
    _notifySub = null;
    _stateSub = null;
    try {
      await _device?.disconnect();
    } catch (_) {}
    _device = null;
    _cmdRx = null;
    _sysRx = null;
    _telTx = null;
    for (final c in _pending.values) {
      if (!c.isCompleted) c.complete(null);
    }
    _pending.clear();
    _connCtrl.add(false);
  }

  @override
  void sendMove(double x, double y, double speed) {
    if (!_connected || _cmdRx == null || _writingMove) return;
    _writingMove = true;
    final payload = utf8.encode(
      jsonEncode({
        'v': 1,
        't': 'move',
        'p': {
          'x': double.parse(x.clamp(-1.0, 1.0).toStringAsFixed(2)),
          'y': double.parse(y.clamp(-1.0, 1.0).toStringAsFixed(2)),
          'spd': double.parse(speed.clamp(0.0, 1.0).toStringAsFixed(2)),
        },
      }),
    );
    _cmdRx!
        .write(payload, withoutResponse: true)
        .catchError((_) {})
        .whenComplete(() => _writingMove = false);
  }

  @override
  Future<void> sendStop() async {
    await sendCommand('stop', const {}, timeout: const Duration(seconds: 2));
  }

  @override
  Future<Map<String, dynamic>?> sendCommand(
    String topic,
    Map<String, dynamic> params, {
    Duration timeout = const Duration(seconds: 5),
  }) async {
    if (!_connected || _sysRx == null) return null;
    final id = _nextId++;
    final completer = Completer<Map<String, dynamic>?>();
    _pending[id] = completer;

    final bytes = utf8.encode(
      jsonEncode({'v': 1, 'id': id, 't': topic, 'p': params}),
    );
    try {
      await _sysRx!.write(bytes, withoutResponse: false);
      return await completer.future.timeout(timeout);
    } catch (_) {
      _pending.remove(id);
      return null;
    }
  }
}
