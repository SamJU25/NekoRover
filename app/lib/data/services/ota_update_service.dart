import 'dart:convert';
import 'dart:typed_data';

import 'package:http/http.dart' as http;

import '../models/robot_models.dart';

class OtaUpdateService {
  static const String appVersion = '1.0.0';
  static const String githubRepo = 'SamJU25/NekoRover';

  /// Fetches latest GitHub Release metadata for App APK & Firmware `.bin` updates.
  static Future<ReleaseInfo?> fetchLatestRelease() async {
    try {
      final resp = await http
          .get(
            Uri.parse(
              'https://api.github.com/repos/$githubRepo/releases/latest',
            ),
            headers: const {'Accept': 'application/vnd.github+json'},
          )
          .timeout(const Duration(seconds: 6));
      if (resp.statusCode != 200) return null;

      final json = jsonDecode(resp.body) as Map<String, dynamic>;
      final assets = (json['assets'] as List?) ?? const [];
      String? fwUrl;
      String? apkUrl;
      for (final a in assets) {
        if (a is! Map<String, dynamic>) continue;
        final name = (a['name'] as String? ?? '').toLowerCase();
        final url = a['browser_download_url'] as String?;
        if (name.endsWith('.bin')) fwUrl = url;
        if (name.endsWith('.apk')) apkUrl = url;
      }
      return ReleaseInfo(
        tagName: (json['tag_name'] as String?) ?? 'unknown',
        notes: (json['body'] as String?) ?? '',
        fwDownloadUrl: fwUrl,
        apkDownloadUrl: apkUrl,
      );
    } catch (_) {
      return null;
    }
  }

  /// Uploads raw ESP32-S3 `.bin` directly to Port 82 (`:82/api/ota`) with Bearer token.
  /// Requires battery >= 25% (or charging) + physical roof tap within 15 seconds.
  static Future<({bool ok, String message})> uploadFirmwareOta({
    required String otaUrl,
    required String authToken,
    required Uint8List binBytes,
  }) async {
    try {
      final resp = await http
          .post(
            Uri.parse(otaUrl),
            headers: {
              'Authorization': 'Bearer $authToken',
              'Content-Type': 'application/octet-stream',
            },
            body: binBytes,
          )
          .timeout(const Duration(seconds: 90));

      if (resp.statusCode == 200) {
        return (ok: true, message: 'OTA complete! NekoRover is rebooting...');
      }
      return (
        ok: false,
        message: 'OTA rejected (HTTP ${resp.statusCode}): ${resp.body}',
      );
    } catch (_) {
      return (
        ok: false,
        message: 'OTA timed out (did you tap NekoRover roof within 15s?)',
      );
    }
  }
}
