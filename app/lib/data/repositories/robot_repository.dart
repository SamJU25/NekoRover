import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import '../models/robot_models.dart';
import '../services/ble_transport.dart';
import '../services/demo_transport.dart';
import '../services/robot_transport.dart';
import '../services/wifi_transport.dart';

class RobotRepository extends ChangeNotifier {
  static const _kHostKey = 'neko_host';
  static const _kTokenKey = 'neko_token';
  static const _kDarkKey = 'neko_dark';

  RobotTransport? _transport;
  StreamSubscription<Telemetry>? _telSub;
  StreamSubscription<bool>? _connSub;

  Telemetry _telemetry = const Telemetry();
  PetMemory _memory = const PetMemory();
  SystemInfo _sysInfo = const SystemInfo();
  CalibrationConfig _calibration = const CalibrationConfig();

  String _savedHost = 'nekorover.local';
  String _savedToken = '';
  bool _darkMode = false;
  bool _connecting = false;
  bool _fpvEnabled = false;
  int _volume = 70;
  bool _muted = false;
  String? _statusMessage;

  Telemetry get telemetry => _telemetry;
  PetMemory get memory => _memory;
  SystemInfo get systemInfo => _sysInfo;
  CalibrationConfig get calibration => _calibration;

  TransportKind get transportKind =>
      (_transport != null && _transport!.isConnected)
      ? _transport!.kind
      : TransportKind.none;
  bool get isConnected => _transport?.isConnected ?? false;
  bool get isConnecting => _connecting;
  bool get isDarkMode => _darkMode;
  bool get fpvEnabled => _fpvEnabled;
  int get volume => _volume;
  bool get muted => _muted;
  String get savedHost => _savedHost;
  String get savedToken => _savedToken;
  String get connectionLabel =>
      (_transport != null && _transport!.isConnected)
      ? _transport!.connectionLabel
      : 'Not connected';
  String? get statusMessage => _statusMessage;

  WifiTransport? get activeWifi =>
      _transport is WifiTransport ? _transport as WifiTransport : null;

  Future<void> init() async {
    final prefs = await SharedPreferences.getInstance();
    _savedHost = prefs.getString(_kHostKey) ?? 'nekorover.local';
    _savedToken = prefs.getString(_kTokenKey) ?? '';
    _darkMode = prefs.getBool(_kDarkKey) ?? false;
    notifyListeners();
  }

  Future<void> setDarkMode(bool value) async {
    _darkMode = value;
    notifyListeners();
    final prefs = await SharedPreferences.getInstance();
    await prefs.setBool(_kDarkKey, value);
  }

  Future<({bool ok, String? error})> pairWifiWithPin({
    required String host,
    required String pin,
    bool isDirectAp = false,
  }) async {
    if (_connecting) {
      return (ok: false, error: 'Connection already in progress');
    }
    final cleanHost = WifiTransport.sanitizeHost(host);
    _connecting = true;
    _statusMessage = 'Authenticating with $cleanHost...';
    notifyListeners();

    final res = await WifiTransport.loginWithPin(cleanHost, pin);
    if (!res.ok || res.token == null) {
      _connecting = false;
      _statusMessage = res.error ?? 'Authentication failed';
      notifyListeners();
      return (ok: false, error: _statusMessage);
    }

    _savedToken = res.token!;
    final prefs = await SharedPreferences.getInstance();
    // Never clobber saved Home Wi-Fi host when pairing to Direct AP 192.168.4.1
    if (!isDirectAp) {
      _savedHost = cleanHost;
      await prefs.setString(_kHostKey, _savedHost);
    }
    await prefs.setString(_kTokenKey, _savedToken);

    final ok = await _attachTransport(
      WifiTransport(
        targetHost: cleanHost,
        authToken: _savedToken,
        isDirectAp: isDirectAp,
      ),
    );
    _connecting = false;
    _statusMessage = ok ? 'Connected to $cleanHost' : 'WebSocket failed';
    notifyListeners();
    return (ok: ok, error: ok ? null : _statusMessage);
  }

  /// Smart auto-connect: Home Wi-Fi first -> seamless BLE fallback.
  Future<bool> connectAuto() async {
    _connecting = true;
    _statusMessage = 'Connecting to $_savedHost...';
    notifyListeners();

    if (_savedToken.isNotEmpty) {
      final wifiOk = await _attachTransport(
        WifiTransport(targetHost: _savedHost, authToken: _savedToken),
      );
      if (wifiOk) {
        _connecting = false;
        _statusMessage = 'Connected via Wi-Fi';
        notifyListeners();
        return true;
      }
    }

    _statusMessage = 'Wi-Fi unavailable — trying Bluetooth...';
    notifyListeners();
    final bleOk = await _attachTransport(BleTransport());
    _connecting = false;
    _statusMessage = bleOk ? 'Connected via Bluetooth' : 'Rover not found';
    notifyListeners();
    return bleOk;
  }

  Future<bool> connectDirectAp() async {
    _connecting = true;
    _statusMessage = 'Connecting to Direct Wi-Fi (192.168.4.1)...';
    notifyListeners();
    final ok = await _attachTransport(
      WifiTransport(
        targetHost: '192.168.4.1',
        authToken: _savedToken,
        isDirectAp: true,
      ),
    );
    _connecting = false;
    _statusMessage = ok
        ? 'Connected to Direct Wi-Fi'
        : 'Join NekoRover-Setup Wi-Fi first';
    notifyListeners();
    return ok;
  }

  Future<bool> connectBle() async {
    if (_connecting) return false;
    _connecting = true;
    _statusMessage = 'Scanning for NekoRover BLE...';
    notifyListeners();
    final ble = BleTransport();
    final ok = await _attachTransport(ble);
    _connecting = false;
    _statusMessage = ok
        ? 'Connected via Bluetooth'
        : (ble.lastError ?? 'NekoRover BLE not found');
    notifyListeners();
    return ok;
  }

  Future<bool> connectDemo() async {
    _connecting = true;
    _statusMessage = 'Starting Demo Rover...';
    notifyListeners();
    final ok = await _attachTransport(DemoTransport());
    _connecting = false;
    _statusMessage = 'Demo Rover active';
    notifyListeners();
    return ok;
  }

  Future<void> disconnect() async {
    await _telSub?.cancel();
    await _connSub?.cancel();
    _telSub = null;
    _connSub = null;
    await _transport?.disconnect();
    _transport = null;
    _fpvEnabled = false;
    _statusMessage = 'Disconnected';
    notifyListeners();
  }

  Future<bool> _attachTransport(RobotTransport candidate) async {
    await disconnect();
    final ok = await candidate.connect();
    if (!ok) return false;
    _transport = candidate;
    _telSub = candidate.telemetryStream.listen((t) {
      _telemetry = t;
      notifyListeners();
    });
    _connSub = candidate.connectionStream.listen((up) {
      if (!up) {
        _fpvEnabled = false;
        _statusMessage = 'Connection lost';
      }
      notifyListeners();
    });
    unawaited(refreshMeta());
    return true;
  }

  Future<void> refreshMeta() async {
    await Future.wait([fetchMemory(), fetchSystemInfo()]);
  }

  void sendMove(double x, double y, double speed) {
    _transport?.sendMove(x, y, speed);
  }

  Future<void> sendStop() async {
    await _transport?.sendStop();
  }

  Future<void> setMode(PetMode mode) async {
    await _transport?.sendCommand('mode', {'m': mode.wire});
  }

  Future<void> triggerEmotion(
    NekoEmotion emo, {
    int durationMs = 4000,
    bool sfx = true,
  }) async {
    await _transport?.sendCommand('pet.emo', {
      'e': emo.wire,
      'dur': durationMs,
      'sfx': sfx,
    });
  }

  Future<void> playSfx(String id) async {
    await _transport?.sendCommand('pet.sfx', {'id': id});
  }

  Future<void> setVolume({int? vol, bool? mute, bool commit = true}) async {
    if (vol != null) _volume = vol.clamp(0, 100);
    if (mute != null) _muted = mute;
    notifyListeners();
    if (commit) {
      await _transport?.sendCommand('pet.vol', {
        'vol': _volume,
        'mute': _muted,
      });
    }
  }

  Future<void> setLed({
    required String pattern,
    required List<int> rgb,
    required int brightness,
  }) async {
    await _transport?.sendCommand('pet.led', {
      'm': pattern,
      'rgb': rgb,
      'bri': brightness.clamp(0, 96),
    });
  }

  Future<void> setFpvEnabled(bool enable, {String res = 'QVGA'}) async {
    _fpvEnabled = enable;
    notifyListeners();
    await _transport?.sendCommand('cam.cfg', {'fpv': enable, 'res': res});
  }

  Future<void> fetchMemory() async {
    final res = await _transport?.sendCommand('pet.mem', {'action': 'get'});
    final p = res?['p'] as Map<String, dynamic>?;
    if (p != null) {
      _memory = PetMemory.fromJson(p);
      notifyListeners();
    }
  }

  Future<bool> resetMemory() async {
    final res = await _transport?.sendCommand('pet.mem', {'action': 'reset'});
    final p = res?['p'] as Map<String, dynamic>?;
    if (p != null) {
      _memory = PetMemory.fromJson(p);
      notifyListeners();
      return true;
    }
    return false;
  }

  Future<void> fetchSystemInfo() async {
    final res = await _transport?.sendCommand('sys.info', const {});
    final p = res?['p'] as Map<String, dynamic>?;
    if (p != null) {
      _sysInfo = SystemInfo.fromJson(p);
      notifyListeners();
    }
  }

  Future<bool> setDirectAp(bool enable) async {
    final res = await _transport?.sendCommand('wifi.ap', {'en': enable});
    if (res?['ok'] == true) {
      await fetchSystemInfo();
      return true;
    }
    return false;
  }

  Future<bool> saveWifiSlot({
    required String ssid,
    required String pass,
    int slot = 0,
  }) async {
    final res = await _transport?.sendCommand('wifi.set', {
      'ssid': ssid,
      'pass': pass,
      'slot': slot,
    });
    return res?['ok'] == true;
  }

  Future<SelfTestResult?> runSelfTest() async {
    final res = await _transport?.sendCommand(
      'sys.selftest',
      const {},
      timeout: const Duration(seconds: 8),
    );
    final p = res?['p'] as Map<String, dynamic>?;
    if (p == null) return null;
    return SelfTestResult.fromJson(p);
  }

  Future<bool> applyCalibration(
    CalibrationConfig cfg, {
    Map<String, dynamic>? partialPatch,
  }) async {
    final payload = partialPatch ?? cfg.toJson();
    if (payload.isEmpty) return true;
    final res = await _transport?.sendCommand('sys.cal', payload);
    if (res?['ok'] == true) {
      _calibration = cfg;
      notifyListeners();
      return true;
    }
    return false;
  }

  @override
  void dispose() {
    _telSub?.cancel();
    _connSub?.cancel();
    _transport?.disconnect();
    super.dispose();
  }
}
