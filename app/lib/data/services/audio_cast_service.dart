import 'dart:async';
import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:web_socket_channel/web_socket_channel.dart';

/// Streams live 16 kHz, 16-bit signed mono PCM audio over NekoRover's
/// dedicated Port 82 WebSocket (`ws://<host>:82/audio?token=<token>`).
class AudioCastService extends ChangeNotifier {
  static const _method = MethodChannel('com.samju25.nekorover/audio_cast');
  static const _events = EventChannel('com.samju25.nekorover/audio_cast_pcm');

  WebSocketChannel? _ws;
  StreamSubscription<dynamic>? _wsSub;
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
      // Request Android permission FIRST so WebSocket doesn't sit idle & timeout
      final granted = await _method.invokeMethod<bool>('startCast') ?? false;
      if (!granted) {
        _status = 'Audio capture permission declined';
        _safeNotify();
        return false;
      }

      _ws = WebSocketChannel.connect(Uri.parse(audioWsUrl));
      await _ws!.ready.timeout(const Duration(seconds: 4));

      _casting = true;
      _status = 'Live phone audio casting to NekoRover';
      _safeNotify();

      _wsSub = _ws!.stream.listen(
        (_) {},
        onError: (_) {
          _status = 'Audio stream disconnected';
          stop();
        },
        onDone: () {
          if (_casting) {
            _status = 'Audio stream closed by rover';
            stop();
          }
        },
      );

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
        onDone: () {
          if (_casting) {
            _status = 'Phone audio capture stopped';
            stop();
          }
        },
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

  /// Parses standard RIFF/WAVE header, validates 16 kHz / 16-bit / mono PCM,
  /// and streams chunks from disk without loading the entire file into RAM.
  Future<bool> streamLocalWavFile(String audioWsUrl, String filePath) async {
    await stop();
    try {
      final file = File(filePath);
      if (!await file.exists()) {
        _status = 'File not found';
        _safeNotify();
        return false;
      }

      final raf = await file.open();
      int dataOffset = 0;
      try {
        final head = await raf.read(4096);
        final isRiff = head.length >= 44 &&
            head[0] == 0x52 &&
            head[1] == 0x49 &&
            head[2] == 0x46 &&
            head[3] == 0x46;
        if (isRiff) {
          final bd = ByteData.sublistView(head);
          var pos = 12;
          int? sampleRate;
          int? channels;
          int? bits;
          while (pos + 8 <= head.length) {
            final id = String.fromCharCodes(head.sublist(pos, pos + 4));
            final size = bd.getUint32(pos + 4, Endian.little);
            if (id == 'fmt ' && pos + 24 <= head.length) {
              channels = bd.getUint16(pos + 10, Endian.little);
              sampleRate = bd.getUint32(pos + 12, Endian.little);
              bits = bd.getUint16(pos + 22, Endian.little);
            } else if (id == 'data') {
              dataOffset = pos + 8;
              break;
            }
            pos += 8 + size + (size.isOdd ? 1 : 0);
          }
          if (sampleRate != 16000 || channels != 1 || bits != 16) {
            _status =
                'WAV must be 16 kHz, 16-bit mono (got ${sampleRate ?? '?'} Hz, ${channels ?? '?'} ch)';
            _safeNotify();
            return false;
          }
        }
      } finally {
        await raf.close();
      }

      _ws = WebSocketChannel.connect(Uri.parse(audioWsUrl));
      await _ws!.ready.timeout(const Duration(seconds: 4));

      _streamingFile = true;
      _status = 'Streaming ${file.uri.pathSegments.last}';
      _safeNotify();

      _wsSub = _ws!.stream.listen(
        (_) {},
        onError: (_) => stop(),
        onDone: () => stop(),
      );

      final stream = file.openRead(dataOffset);
      final buf = <int>[];
      const chunkSize = 1600; // 50 ms of 16 kHz 16-bit mono PCM

      await for (final part in stream) {
        if (!_streamingFile) break;
        buf.addAll(part);
        while (_streamingFile && buf.length >= chunkSize) {
          _ws?.sink.add(Uint8List.fromList(buf.sublist(0, chunkSize)));
          buf.removeRange(0, chunkSize);
          await Future<void>.delayed(const Duration(milliseconds: 48));
        }
      }
      if (_streamingFile && buf.length >= 2) {
        final evenLen = buf.length & ~1;
        _ws?.sink.add(Uint8List.fromList(buf.sublist(0, evenLen)));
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
    await _wsSub?.cancel();
    _pcmSub = null;
    _wsSub = null;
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
