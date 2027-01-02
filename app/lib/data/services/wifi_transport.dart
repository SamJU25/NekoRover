import 'dart:async';
import 'dart:convert';

import 'package:http/http.dart' as http;
import 'package:web_socket_channel/web_socket_channel.dart';

import '../models/robot_models.dart';
import 'robot_transport.dart';

class WifiTransport extends RobotTransport {
  WifiTransport({
    required this.targetHost,
    this.authToken,
    this.isDirectAp = false,
  });

  final String targetHost;
  final bool isDirectAp;
  @override
  final String? authToken;

  WebSocketChannel? _ws;
  StreamSubscription<dynamic>? _wsSub;
  final _telCtrl = StreamController<Telemetry>.broadcast();
  final _connCtrl = StreamController<bool>.broadcast();
  final Map<int, Completer<Map<String, dynamic>?>> _pending = {};

  int _nextId = 1;
  bool _connected = false;

  @override
  TransportKind get kind =>
      isDirectAp ? TransportKind.directAp : TransportKind.wifi;

  @override
  bool get isConnected => _connected;

  @override
  String get connectionLabel =>
      isDirectAp ? 'Direct Wi-Fi ($targetHost)' : 'Wi-Fi ($targetHost)';

  @override
  String? get host => targetHost;

  String get fpvStreamUrl =>
      'http://$targetHost:81/stream?token=${Uri.encodeQueryComponent(authToken ?? '')}';

  String get captureUrl => 'http://$targetHost/api/capture';
  String get ttsUrl => 'http://$targetHost:82/api/tts';
  String get audioWsUrl =>
      'ws://$targetHost:82/audio?token=${Uri.encodeQueryComponent(authToken ?? '')}';
  String get otaUrl => 'http://$targetHost:82/api/ota';

  @override
  Stream<Telemetry> get telemetryStream => _telCtrl.stream;

  @override
  Stream<bool> get connectionStream => _connCtrl.stream;

  /// Strips accidental `http://`, `https://`, or trailing `/` from user input.
  static String sanitizeHost(String raw) {
    var h = raw.trim();
    h = h.replaceFirst(RegExp(r'^https?://', caseSensitive: false), '');
    h = h.replaceFirst(RegExp(r'/.*$'), '');
    return h;
  }

  /// Authenticate with NekoRover's 6-digit PIN via `POST /api/login`.
  static Future<({bool ok, String? token, int retrySec, String? error})>
  loginWithPin(String host, String pin) async {
    final cleanHost = sanitizeHost(host);
    if (cleanHost.isEmpty) {
      return (ok: false, token: null, retrySec: 0, error: 'Enter a valid host');
    }
    try {
      final resp = await http
          .post(
            Uri.parse('http://$cleanHost/api/login'),
            headers: {'Content-Type': 'application/json'},
            body: jsonEncode({'pin': pin.trim()}),
          )
          .timeout(const Duration(seconds: 4));

      Map<String, dynamic>? data;
      try {
        final decoded = jsonDecode(resp.body);
        if (decoded is Map<String, dynamic>) data = decoded;
      } catch (_) {}

      if (resp.statusCode == 200 && data?['ok'] == true) {
        return (
          ok: true,
          token: data?['token'] as String?,
          retrySec: 0,
          error: null,
        );
      }
      return (
        ok: false,
        token: null,
        retrySec: (data?['retry_sec'] as num?)?.toInt() ?? 0,
        error: resp.statusCode == 429
            ? 'Too many PIN tries — wait a moment'
            : (resp.statusCode == 401
                  ? 'Invalid 6-digit PIN'
                  : 'Unexpected response (HTTP ${resp.statusCode})'),
      );
    } catch (_) {
      return (ok: false, token: null, retrySec: 0, error: 'Host unreachable');
    }
  }

  @override
  Future<bool> connect() async {
    await disconnect();
    if (authToken == null || authToken!.isEmpty) return false;

    try {
      final uri = Uri.parse(
        'ws://$targetHost/ws?token=${Uri.encodeQueryComponent(authToken!)}',
      );
      _ws = WebSocketChannel.connect(uri);
      await _ws!.ready.timeout(const Duration(seconds: 4));

      _connected = true;
      _connCtrl.add(true);

      _wsSub = _ws!.stream.listen(
        _onMessage,
        onError: (_) => _handleDrop(),
        onDone: _handleDrop,
      );
      return true;
    } catch (_) {
      await disconnect();
      return false;
    }
  }

  void _onMessage(dynamic raw) {
    if (raw is! String) return;
    try {
      final json = jsonDecode(raw) as Map<String, dynamic>;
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
    } catch (_) {
      // Ignore malformed frame
    }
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
    await _wsSub?.cancel();
    _wsSub = null;
    try {
      await _ws?.sink.close();
    } catch (_) {}
    _ws = null;
    for (final c in _pending.values) {
      if (!c.isCompleted) c.complete(null);
    }
    _pending.clear();
    _connCtrl.add(false);
  }

  @override
  void sendMove(double x, double y, double speed) {
    if (!_connected || _ws == null) return;
    final payload = jsonEncode({
      'v': 1,
      't': 'move',
      'p': {
        'x': double.parse(x.clamp(-1.0, 1.0).toStringAsFixed(2)),
        'y': double.parse(y.clamp(-1.0, 1.0).toStringAsFixed(2)),
        'spd': double.parse(speed.clamp(0.0, 1.0).toStringAsFixed(2)),
      },
    });
    try {
      _ws!.sink.add(payload);
    } catch (_) {}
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
    if (!_connected || _ws == null) return null;
    final id = _nextId++;
    final completer = Completer<Map<String, dynamic>?>();
    _pending[id] = completer;

    final frame = jsonEncode({'v': 1, 'id': id, 't': topic, 'p': params});
    try {
      _ws!.sink.add(frame);
      return await completer.future.timeout(timeout);
    } catch (_) {
      _pending.remove(id);
      return null;
    }
  }
}
