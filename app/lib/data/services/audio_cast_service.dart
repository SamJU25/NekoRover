import 'dart:async';
import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

/// Streams live 16 kHz, 16-bit signed mono PCM audio over NekoRover's
/// dedicated Port 82 WebSocket (`ws://<host>:82/audio?token=<token>`).
/// Supports:
///   1. Live Phone Audio Cast (Android 10+ AudioPlaybackCapture — zero upload!)
///   2. Local WAV/PCM file live streaming (zero flash storage on rover)
class AudioCastService extends ChangeNotifier {
  static const _method = MethodChannel('com.samju25.nekorover/audio_cast');
  static const _events = EventChannel('com.samju25.nekorover/audio_cast_pcm');

  WebSocketChannel? _ws;
  StreamSubscription<dynamic>? _pcmSub;
  bool _casting = false;
  bool _streamingFile = false;
  bool _disposed = false;
  String? _status;

  void _safeNotify() {
    if (!_disposed) notifyListeners();
  }

  bool get isCasting => _casting;
  bool get isStreamingFile => _streamingFile;
  bool get isBusy => _casting || _streamingFile;
  String? get status => _status;

  Future<bool> startPhoneAudioCast(String audioWsUrl) async {
    await stop();
    try {
      _ws = WebSocketChannel.connect(Uri.parse(audioWsUrl));
      await _ws!.ready.timeout(const Duration(seconds: 4));

      final granted = await _method.invokeMethod<bool>('startCast') ?? false;
      if (!granted) {
        await stop();
        _status = 'Audio capture permission declined';
        _safeNotify();
        return false;
      }

      _casting = true;
      _status = 'Live phone audio casting to NekoRover';
      _safeNotify();

      _pcmSub = _events.receiveBroadcastStream().listen(
        (dynamic chunk) {
          if (_casting && _ws != null && chunk is Uint8List && chunk.isNotEmpty) {
            try {
              _ws!.sink.add(chunk);
            } catch (_) {
              stop();
            }
          }
        },
        onError: (_) => stop(),
        onDone: () => stop(),
      );
      return true;
    } on MissingPluginException {
      await stop();
      _status = 'Live cast requires Android 10+ device';
      _safeNotify();
      return false;
    } catch (_) {
      await stop();
      _status = 'Could not connect to Port 82 audio stream';
      _safeNotify();
      return false;
    }
  }

  /// Streams a 16 kHz mono 16-bit WAV/PCM file in real-time chunks (32 KB/s).
  Future<bool> streamLocalWavFile(String audioWsUrl, String filePath) async {
    await stop();
    try {
      final file = File(filePath);
      if (!await file.exists()) {
        _status = 'File not found';
        _safeNotify();
        return false;
      }
      final bytes = await file.readAsBytes();
      // Skip standard 44-byte RIFF/WAVE header if present
      var offset = (bytes.length > 44 &&
              bytes[0] == 0x52 &&
              bytes[1] == 0x49 &&
              bytes[2] == 0x46 &&
              bytes[3] == 0x46)
          ? 44
          : 0;

      _ws = WebSocketChannel.connect(Uri.parse(audioWsUrl));
      await _ws!.ready.timeout(const Duration(seconds: 4));

      _streamingFile = true;
      _status = 'Streaming ${file.uri.pathSegments.last}...';
      _safeNotify();

      const chunkSize = 1600; // 50 ms of 16 kHz 16-bit mono PCM
      while (_streamingFile && offset < bytes.length) {
        final end = (offset + chunkSize < bytes.length)
            ? offset + chunkSize
            : bytes.length;
        _ws?.sink.add(Uint8List.sublistView(bytes, offset, end));
        offset = end;
        await Future<void>.delayed(const Duration(milliseconds: 48));
      }

      await stop();
      _status = 'Playback finished';
      _safeNotify();
      return true;
    } catch (_) {
      await stop();
      _status = 'Audio stream interrupted';
      _safeNotify();
      return false;
    }
  }

  Future<void> stop() async {
    final wasCasting = _casting;
    _casting = false;
    _streamingFile = false;
    await _pcmSub?.cancel();
    _pcmSub = null;
    if (wasCasting) {
      try {
        await _method.invokeMethod<void>('stopCast');
      } catch (_) {}
    }
    try {
      await _ws?.sink.close();
    } catch (_) {}
    _ws = null;
    _safeNotify();
  }

  @override
  void dispose() {
    _disposed = true;
    stop();
    super.dispose();
  }
}
