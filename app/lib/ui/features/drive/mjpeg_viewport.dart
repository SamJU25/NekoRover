import 'dart:async';
import 'dart:typed_data';

import 'package:http/http.dart' as http;
import 'package:material_ui/material_ui.dart';

import '../../core/neko_theme.dart';

/// Pure-Dart low-latency MJPEG stream widget for ESP32-S3 `:81/stream?token=...`.
/// Drains all complete frames per chunk to stay on the newest frame with zero growing lag.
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
    _stop();
    setState(() => _error = null);
    final client = http.Client();
    _client = client;
    try {
      final req = http.Request('GET', Uri.parse(widget.streamUrl));
      final resp = await client.send(req).timeout(const Duration(seconds: 5));
      if (resp.statusCode != 200) {
        client.close();
        if (mounted) setState(() => _error = 'Stream HTTP ${resp.statusCode}');
        return;
      }

      final buf = <int>[];
      _sub = resp.stream.listen(
        (chunk) {
          buf.addAll(chunk);
          if (buf.length > 262144) {
            buf.clear();
            return;
          }
          Uint8List? latest;
          var scan = 0;
          var soi = -1;
          while (scan < buf.length - 1) {
            if (soi == -1) {
              if (buf[scan] == 0xFF && buf[scan + 1] == 0xD8) {
                soi = scan;
                scan += 2;
                continue;
              }
            } else if (buf[scan] == 0xFF && buf[scan + 1] == 0xD9) {
              latest = Uint8List.fromList(buf.sublist(soi, scan + 2));
              buf.removeRange(0, scan + 2);
              scan = 0;
              soi = -1;
              continue;
            }
            scan++;
          }
          if (latest != null && mounted) {
            setState(() => _frame = latest);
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
      client.close();
      if (_client == client) _client = null;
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
    if (_frame != null && _error == null) {
      return Image.memory(
        _frame!,
        fit: BoxFit.cover,
        gaplessPlayback: true,
        width: double.infinity,
        height: double.infinity,
      );
    }
    return Container(
      color: NekoTheme.ipsBlack,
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
          if (_error != null) ...[
            const SizedBox(height: 10),
            TextButton(
              onPressed: _start,
              child: Text(
                'Retry',
                style: NekoTheme.mono(
                  context,
                  size: 11.5,
                  color: NekoTheme.ipsCyan,
                ),
              ),
            ),
          ],
        ],
      ),
    );
  }
}
