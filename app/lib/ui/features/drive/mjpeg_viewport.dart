import 'dart:async';
import 'dart:typed_data';

import 'package:http/http.dart' as http;
import 'package:material_ui/material_ui.dart';

import '../../core/neko_theme.dart';

/// Pure-Dart low-latency MJPEG stream widget for ESP32-S3 `:81/stream?token=...`.
class MjpegViewport extends StatefulWidget {
  const MjpegViewport({super.key, required this.streamUrl});

  final String streamUrl;

  @override
  State<MjpegViewport> createState() => _MjpegViewportState();
}

class _MjpegViewportState extends State<MjpegViewport> {
  http.Client? _client;
  StreamSubscription<List<int>>? _sub;
  Uint8List? _frame;
  String? _error;

  @override
  void initState() {
    super.initState();
    _start();
  }

  @override
  void didUpdateWidget(covariant MjpegViewport old) {
    super.didUpdateWidget(old);
    if (old.streamUrl != widget.streamUrl) {
      _stop();
      _start();
    }
  }

  Future<void> _start() async {
    setState(() => _error = null);
    _client = http.Client();
    try {
      final req = http.Request('GET', Uri.parse(widget.streamUrl));
      final resp = await _client!
          .send(req)
          .timeout(const Duration(seconds: 5));
      if (resp.statusCode != 200) {
        if (mounted) setState(() => _error = 'Stream HTTP ${resp.statusCode}');
        return;
      }

      final buf = <int>[];
      int soi = -1;

      _sub = resp.stream.listen(
        (chunk) {
          buf.addAll(chunk);
          // Prevent runaway buffer if stream sends corrupt bytes
          if (buf.length > 262144) {
            buf.clear();
            soi = -1;
            return;
          }
          for (var i = 0; i < buf.length - 1; i++) {
            if (soi == -1 && buf[i] == 0xFF && buf[i + 1] == 0xD8) {
              soi = i;
            } else if (soi != -1 && buf[i] == 0xFF && buf[i + 1] == 0xD9) {
              final jpg = Uint8List.fromList(buf.sublist(soi, i + 2));
              buf.removeRange(0, i + 2);
              soi = -1;
              if (mounted) setState(() => _frame = jpg);
              break;
            }
          }
        },
        onError: (_) {
          if (mounted) setState(() => _error = 'Video link interrupted');
        },
        onDone: () {
          if (mounted) setState(() => _error = 'Stream closed');
        },
      );
    } catch (_) {
      if (mounted) setState(() => _error = 'Camera stream unavailable');
    }
  }

  void _stop() {
    _sub?.cancel();
    _sub = null;
    _client?.close();
    _client = null;
  }

  @override
  void dispose() {
    _stop();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    if (_frame != null) {
      return Image.memory(
        _frame!,
        fit: BoxFit.cover,
        gaplessPlayback: true,
        width: double.infinity,
        height: double.infinity,
      );
    }
    return Container(
      color: const Color(0xFF0B0E11),
      alignment: Alignment.center,
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          if (_error == null)
            const SizedBox(
              width: 22,
              height: 22,
              child: CircularProgressIndicator(
                strokeWidth: 2,
                color: NekoTheme.ipsCyan,
              ),
            )
          else
            const Icon(Icons.videocam_off_outlined, color: Colors.white54),
          const SizedBox(height: 8),
          Text(
            _error ?? 'Connecting FPV stream...',
            style: NekoTheme.mono(context, size: 11, color: Colors.white70),
          ),
        ],
      ),
    );
  }
}
