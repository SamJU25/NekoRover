import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:http/http.dart' as http;

import '../models/robot_models.dart';

enum UpdateCheckStatus { upToDate, updateAvailable, noReleases, error }

class UpdateCheckResult {
  const UpdateCheckResult({
    required this.status,
    required this.message,
    this.release,
  });

  final UpdateCheckStatus status;
  final String message;
  final ReleaseInfo? release;
}

class OtaUpdateService {
  static const String appVersion = '1.0.0';
  static const String githubRepo = 'SamJU25/NekoRover';

  /// Compares two semver strings (e.g. `app-v1.0.1` vs `1.0.0`).
  /// Returns > 0 if [remote] is strictly newer than [local], 0 if equal/unparseable.
  static int compareSemver(String remote, String local) {
    List<int>? parse(String s) {
      final m = RegExp(r'(\d+)\.(\d+)\.(\d+)').firstMatch(s);
      if (m == null) return null;
      return [
        int.parse(m.group(1)!),
        int.parse(m.group(2)!),
        int.parse(m.group(3)!),
      ];
    }

    final r = parse(remote);
    final l = parse(local);
    if (r == null || l == null) return 0;
    for (var i = 0; i < 3; i++) {
      if (r[i] != l[i]) return r[i] - l[i];
    }
    return 0;
  }

  /// Checks GitHub Releases and accurately compares semver against [appVersion].
  /// Never falsely claims an update on rolling tags or network errors, and prefers arm64 APK.
  static Future<UpdateCheckResult> checkForUpdates() async {
    try {
      final resp = await http
          .get(
            Uri.parse(
              'https://api.github.com/repos/$githubRepo/releases/latest',
            ),
            headers: const {'Accept': 'application/vnd.github+json'},
          )
          .timeout(const Duration(seconds: 6));

      if (resp.statusCode == 404) {
        return const UpdateCheckResult(
          status: UpdateCheckStatus.noReleases,
          message: 'No GitHub releases published yet',
        );
      }
      if (resp.statusCode == 403) {
        return const UpdateCheckResult(
          status: UpdateCheckStatus.error,
          message: 'GitHub API rate limit reached — try again later',
        );
      }
      if (resp.statusCode != 200) {
        return UpdateCheckResult(
          status: UpdateCheckStatus.error,
          message: 'Update check failed (HTTP ${resp.statusCode})',
        );
      }

      final json = jsonDecode(resp.body) as Map<String, dynamic>;
      final tagName = (json['tag_name'] as String?) ?? '';
      final releaseName = (json['name'] as String?) ?? '';
      final body = (json['body'] as String?) ?? '';
      final assets = (json['assets'] as List?) ?? const [];

      String? fwUrl;
      String? arm64ApkUrl;
      String? fallbackApkUrl;

      for (final a in assets) {
        if (a is! Map<String, dynamic>) continue;
        final name = (a['name'] as String? ?? '').toLowerCase();
        final url = a['browser_download_url'] as String?;
        if (url == null) continue;
        if (name.endsWith('.bin')) {
          fwUrl = url;
        } else if (name.endsWith('.apk')) {
          if (name.contains('arm64')) {
            arm64ApkUrl = url;
          } else {
            fallbackApkUrl ??= url;
          }
        }
      }

      final rel = ReleaseInfo(
        tagName: tagName,
        notes: body,
        fwDownloadUrl: fwUrl,
        apkDownloadUrl: arm64ApkUrl ?? fallbackApkUrl,
      );

      // Extract semver from tagName first, then releaseName/body fallback
      final cmp = compareSemver('$tagName $releaseName', appVersion);
      if (cmp > 0) {
        return UpdateCheckResult(
          status: UpdateCheckStatus.updateAvailable,
          message: 'Update available: $tagName (installed v$appVersion)',
          release: rel,
        );
      }

      return UpdateCheckResult(
        status: UpdateCheckStatus.upToDate,
        message: 'App is up to date (v$appVersion)',
        release: rel,
      );
    } on SocketException {
      return const UpdateCheckResult(
        status: UpdateCheckStatus.error,
        message: 'Offline — connect to the internet to check updates',
      );
    } on TimeoutException {
      return const UpdateCheckResult(
        status: UpdateCheckStatus.error,
        message: 'Update check timed out',
      );
    } catch (_) {
      return const UpdateCheckResult(
        status: UpdateCheckStatus.error,
        message: 'Could not check GitHub Releases',
      );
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
        return (ok: true, message: 'OTA complete — NekoRover is rebooting');
      }
      return (
        ok: false,
        message: 'OTA rejected (HTTP ${resp.statusCode}): ${resp.body}',
      );
    } on TimeoutException {
      return (
        ok: false,
        message: 'OTA timed out — tap NekoRover roof within 15s to confirm',
      );
    } on SocketException {
      return (
        ok: false,
        message: 'Rover unreachable on Port 82 — check Wi-Fi connection',
      );
    } catch (_) {
      return (ok: false, message: 'OTA upload failed');
    }
  }
}
