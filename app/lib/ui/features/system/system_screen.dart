import 'dart:io';

import 'package:file_picker/file_picker.dart';
import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../../data/services/ota_update_service.dart';
import '../../core/neko_theme.dart';

class SystemScreen extends StatefulWidget {
  const SystemScreen({super.key, required this.repo});

  final RobotRepository repo;

  @override
  State<SystemScreen> createState() => _SystemScreenState();
}

class _SystemScreenState extends State<SystemScreen> {
  SelfTestResult? _selfTest;
  bool _testing = false;
  bool _checkingUpdate = false;
  bool _uploadingOta = false;
  ReleaseInfo? _release;
  String? _updateStatus;

  Future<void> _openPairingSheet() async {
    final hostCtrl = TextEditingController(text: widget.repo.savedHost);
    final pinCtrl = TextEditingController();
    var directAp = false;

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      showDragHandle: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) => Padding(
          padding: EdgeInsets.fromLTRB(
            18,
            4,
            18,
            MediaQuery.of(ctx).viewInsets.bottom + 20,
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              const Text(
                'Pair with NekoRover',
                style: TextStyle(fontSize: 17, fontWeight: FontWeight.w700),
              ),
              const SizedBox(height: 6),
              const Text(
                '1. Tap, then hold NekoRover roof for 3s to display the 6-digit PIN.\n'
                '2. Enter the PIN below to unlock Wi-Fi control, FPV, and OTA.',
                style: TextStyle(fontSize: 12),
              ),
              const SizedBox(height: 12),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text(
                  'Direct Wi-Fi (NekoRover-Setup)',
                  style: TextStyle(fontSize: 13),
                ),
                subtitle: const Text(
                  'Use 192.168.4.1 with zero router',
                  style: TextStyle(fontSize: 11),
                ),
                value: directAp,
                onChanged: (v) {
                  setSheet(() {
                    directAp = v;
                    hostCtrl.text = v ? '192.168.4.1' : 'nekorover.local';
                  });
                },
              ),
              TextField(
                controller: hostCtrl,
                decoration: const InputDecoration(
                  labelText: 'Rover Host / IP',
                  border: OutlineInputBorder(),
                  isDense: true,
                ),
              ),
              const SizedBox(height: 10),
              TextField(
                controller: pinCtrl,
                keyboardType: TextInputType.number,
                maxLength: 6,
                decoration: const InputDecoration(
                  labelText: '6-Digit PIN',
                  border: OutlineInputBorder(),
                  isDense: true,
                ),
              ),
              const SizedBox(height: 8),
              FilledButton(
                onPressed: () async {
                  final res = await widget.repo.pairWifiWithPin(
                    host: hostCtrl.text.trim(),
                    pin: pinCtrl.text.trim(),
                    isDirectAp: directAp,
                  );
                  if (!ctx.mounted) return;
                  Navigator.of(ctx).pop();
                  if (!mounted) return;
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(
                      content: Text(
                        res.ok
                            ? 'Paired and connected!'
                            : (res.error ?? 'Pairing failed'),
                      ),
                    ),
                  );
                },
                child: const Text('Unlock & Connect'),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Future<void> _openWifiSetupSheet() async {
    final ssidCtrl = TextEditingController();
    final passCtrl = TextEditingController();
    var slot = 0;

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      showDragHandle: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) => Padding(
          padding: EdgeInsets.fromLTRB(
            18,
            4,
            18,
            MediaQuery.of(ctx).viewInsets.bottom + 20,
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              const Text(
                'Save Home Wi-Fi to Rover',
                style: TextStyle(fontSize: 17, fontWeight: FontWeight.w700),
              ),
              const SizedBox(height: 6),
              const Text(
                'Works over Bluetooth or Direct Wi-Fi. Saved in NVS slot 0..2.',
                style: TextStyle(fontSize: 12),
              ),
              const SizedBox(height: 12),
              TextField(
                controller: ssidCtrl,
                decoration: const InputDecoration(
                  labelText: 'Wi-Fi SSID (2.4 GHz)',
                  border: OutlineInputBorder(),
                  isDense: true,
                ),
              ),
              const SizedBox(height: 10),
              TextField(
                controller: passCtrl,
                obscureText: true,
                decoration: const InputDecoration(
                  labelText: 'Wi-Fi Password',
                  border: OutlineInputBorder(),
                  isDense: true,
                ),
              ),
              const SizedBox(height: 10),
              SegmentedButton<int>(
                segments: const [
                  ButtonSegment(value: 0, label: Text('Slot 0')),
                  ButtonSegment(value: 1, label: Text('Slot 1')),
                  ButtonSegment(value: 2, label: Text('Slot 2')),
                ],
                selected: {slot},
                onSelectionChanged: (s) => setSheet(() => slot = s.first),
              ),
              const SizedBox(height: 12),
              FilledButton(
                onPressed: () async {
                  final ok = await widget.repo.saveWifiSlot(
                    ssid: ssidCtrl.text.trim(),
                    pass: passCtrl.text,
                    slot: slot,
                  );
                  if (!ctx.mounted) return;
                  Navigator.of(ctx).pop();
                  if (!mounted) return;
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(
                      content: Text(
                        ok ? 'Wi-Fi saved — rover reconnecting...' : 'Failed',
                      ),
                    ),
                  );
                },
                child: const Text('Save & Connect'),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Future<void> _openCalibrationSheet() async {
    var cfg = widget.repo.calibration;

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      showDragHandle: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) => DraggableScrollableSheet(
          expand: false,
          initialChildSize: 0.78,
          maxChildSize: 0.92,
          builder: (_, scrollCtrl) => ListView(
            controller: scrollCtrl,
            padding: const EdgeInsets.fromLTRB(18, 0, 18, 24),
            children: [
              const Text(
                'Live Calibration',
                style: TextStyle(fontSize: 17, fontWeight: FontWeight.w700),
              ),
              const SizedBox(height: 4),
              const Text(
                'Saved to NVS immediately while rover is stationary (no reboot).',
                style: TextStyle(fontSize: 12),
              ),
              const SizedBox(height: 12),
              _CalSlider(
                label: 'Left Motor Trim',
                valueLabel: '${cfg.trimL}%',
                value: cfg.trimL.toDouble(),
                min: -20,
                max: 20,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(trimL: v.round())),
              ),
              _CalSlider(
                label: 'Right Motor Trim',
                valueLabel: '${cfg.trimR}%',
                value: cfg.trimR.toDouble(),
                min: -20,
                max: 20,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(trimR: v.round())),
              ),
              _CalSlider(
                label: 'Min Breakaway PWM',
                valueLabel: '${cfg.minPwm}',
                value: cfg.minPwm.toDouble(),
                min: 150,
                max: 500,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(minPwm: v.round())),
              ),
              _CalSlider(
                label: '90° Pivot Duration',
                valueLabel: '${cfg.turn90Ms} ms',
                value: cfg.turn90Ms.toDouble(),
                min: 120,
                max: 1200,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(turn90Ms: v.round())),
              ),
              _CalSlider(
                label: 'ToF Obstacle Stop',
                valueLabel: '${cfg.tofStop} mm',
                value: cfg.tofStop.toDouble(),
                min: 50,
                max: 250,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(tofStop: v.round())),
              ),
              _CalSlider(
                label: 'VBAT Multiplier',
                valueLabel: cfg.vbatCal.toStringAsFixed(3),
                value: cfg.vbatCal,
                min: 0.85,
                max: 1.15,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(vbatCal: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Invert Left Motor'),
                value: cfg.invL,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(invL: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Invert Right Motor'),
                value: cfg.invR,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(invR: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Cliff Guard Enabled'),
                value: cfg.cliffEn,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(cliffEn: v)),
              ),
              const SizedBox(height: 12),
              FilledButton(
                onPressed: () async {
                  final ok = await widget.repo.applyCalibration(cfg);
                  if (!ctx.mounted) return;
                  Navigator.of(ctx).pop();
                  if (!mounted) return;
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(
                      content: Text(
                        ok
                            ? 'Calibration saved to NVS'
                            : 'Stop rover before applying calibration',
                      ),
                    ),
                  );
                },
                child: const Text('Apply & Save Calibration'),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Future<void> _runSelfTest() async {
    setState(() => _testing = true);
    final res = await widget.repo.runSelfTest();
    if (!mounted) return;
    setState(() {
      _selfTest = res;
      _testing = false;
    });
  }

  Future<void> _checkUpdates() async {
    setState(() {
      _checkingUpdate = true;
      _updateStatus = 'Checking GitHub Releases...';
    });
    final rel = await OtaUpdateService.fetchLatestRelease();
    if (!mounted) return;
    setState(() {
      _checkingUpdate = false;
      _release = rel;
      _updateStatus = rel == null
          ? 'No published GitHub release yet (up to date)'
          : 'Latest release: ${rel.tagName}';
    });
  }

  Future<void> _uploadLocalFirmwareOta() async {
    final wifi = widget.repo.activeWifi;
    if (wifi == null || wifi.authToken == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Connect Wi-Fi or Direct Wi-Fi for Firmware OTA'),
        ),
      );
      return;
    }
    final files = await FilePicker.pickFiles(
      type: FileType.custom,
      allowedExtensions: const ['bin'],
    );
    if (files.isEmpty || files.first.path == null) return;

    setState(() {
      _uploadingOta = true;
      _updateStatus = 'Tap NekoRover roof within 15s to confirm OTA...';
    });
    final bytes = await File(files.first.path!).readAsBytes();
    final res = await OtaUpdateService.uploadFirmwareOta(
      otaUrl: wifi.otaUrl,
      authToken: wifi.authToken!,
      binBytes: bytes,
    );
    if (!mounted) return;
    setState(() {
      _uploadingOta = false;
      _updateStatus = res.message;
    });
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: widget.repo,
      builder: (context, _) {
        final info = widget.repo.systemInfo;
        final isDark = Theme.of(context).brightness == Brightness.dark;
        final muted = isDark ? NekoTheme.darkMuted : NekoTheme.lightMuted;

        return SafeArea(
          child: ListView(
            padding: const EdgeInsets.fromLTRB(14, 10, 14, 24),
            children: [
              // 1. Connection Manager
              _SysHeader(label: 'CONNECTION'),
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Container(
                            width: 9,
                            height: 9,
                            decoration: BoxDecoration(
                              shape: BoxShape.circle,
                              color: widget.repo.isConnected
                                  ? NekoTheme.ok
                                  : muted,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: Text(
                              widget.repo.connectionLabel,
                              style: const TextStyle(
                                fontSize: 14,
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                          if (widget.repo.isConnected)
                            TextButton(
                              onPressed: widget.repo.disconnect,
                              child: const Text('Disconnect'),
                            ),
                        ],
                      ),
                      if (widget.repo.statusMessage != null) ...[
                        const SizedBox(height: 4),
                        Text(
                          widget.repo.statusMessage!,
                          style: NekoTheme.mono(
                            context,
                            size: 11,
                            color: muted,
                          ),
                        ),
                      ],
                      const SizedBox(height: 12),
                      Wrap(
                        spacing: 8,
                        runSpacing: 8,
                        children: [
                          FilledButton.icon(
                            onPressed: widget.repo.isConnecting
                                ? null
                                : widget.repo.connectAuto,
                            icon: const Icon(Icons.wifi_find_rounded, size: 16),
                            label: const Text('Auto Connect'),
                          ),
                          OutlinedButton.icon(
                            onPressed: _openPairingSheet,
                            icon: const Icon(Icons.pin_outlined, size: 16),
                            label: const Text('Pair PIN'),
                          ),
                          OutlinedButton.icon(
                            onPressed: widget.repo.isConnecting
                                ? null
                                : widget.repo.connectBle,
                            icon: const Icon(
                              Icons.bluetooth_rounded,
                              size: 16,
                            ),
                            label: const Text('BLE'),
                          ),
                          OutlinedButton.icon(
                            onPressed: widget.repo.isConnecting
                                ? null
                                : widget.repo.connectDemo,
                            icon: const Icon(
                              Icons.smart_toy_outlined,
                              size: 16,
                            ),
                            label: const Text('Demo Rover'),
                          ),
                        ],
                      ),
                      const Divider(height: 22),
                      SwitchListTile(
                        contentPadding: EdgeInsets.zero,
                        title: const Text(
                          'Offline Direct Wi-Fi (Zero Router)',
                          style: TextStyle(fontSize: 13),
                        ),
                        subtitle: const Text(
                          'Enable NekoRover-Setup AP over BLE for offline FPV & Audio',
                          style: TextStyle(fontSize: 11),
                        ),
                        value: info.apActive,
                        onChanged: widget.repo.isConnected
                            ? (en) => widget.repo.setDirectAp(en)
                            : null,
                      ),
                      Align(
                        alignment: Alignment.centerLeft,
                        child: TextButton.icon(
                          onPressed: widget.repo.isConnected
                              ? _openWifiSetupSheet
                              : null,
                          icon: const Icon(Icons.router_outlined, size: 16),
                          label: const Text('Configure Home Wi-Fi Slot'),
                        ),
                      ),
                    ],
                  ),
                ),
              ),

              const SizedBox(height: 18),

              // 2. Updates (Firmware OTA + App Update)
              _SysHeader(label: 'FIRMWARE & APP UPDATES'),
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        mainAxisAlignment: MainAxisAlignment.spaceBetween,
                        children: [
                          Text(
                            'Rover FW v${info.fwVersion}',
                            style: NekoTheme.mono(
                              context,
                              size: 12,
                              weight: FontWeight.w600,
                            ),
                          ),
                          Text(
                            'App v${OtaUpdateService.appVersion}',
                            style: NekoTheme.mono(
                              context,
                              size: 12,
                              color: muted,
                            ),
                          ),
                        ],
                      ),
                      if (_updateStatus != null) ...[
                        const SizedBox(height: 6),
                        Text(
                          _updateStatus!,
                          style: NekoTheme.mono(
                            context,
                            size: 11,
                            color: muted,
                          ),
                        ),
                      ],
                      const SizedBox(height: 12),
                      Row(
                        children: [
                          Expanded(
                            child: OutlinedButton.icon(
                              onPressed: _checkingUpdate ? null : _checkUpdates,
                              icon: const Icon(Icons.update_rounded, size: 16),
                              label: const Text('Check Updates'),
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: FilledButton.icon(
                              onPressed: _uploadingOta
                                  ? null
                                  : _uploadLocalFirmwareOta,
                              icon: const Icon(
                                Icons.system_update_alt_rounded,
                                size: 16,
                              ),
                              label: const Text('Flash .bin OTA'),
                            ),
                          ),
                        ],
                      ),
                      if (_release?.apkDownloadUrl != null) ...[
                        const SizedBox(height: 8),
                        TextButton.icon(
                          onPressed: () => launchUrl(
                            Uri.parse(_release!.apkDownloadUrl!),
                            mode: LaunchMode.externalApplication,
                          ),
                          icon: const Icon(Icons.download_rounded, size: 16),
                          label: Text(
                            'Download App APK (${_release!.tagName})',
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
              ),

              const SizedBox(height: 18),

              // 3. Hardware Self-Test & Calibration
              _SysHeader(label: 'DIAGNOSTICS & CALIBRATION'),
              const SizedBox(height: 8),
              Card(
                child: Padding(
                  padding: const EdgeInsets.all(14),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Expanded(
                            child: OutlinedButton.icon(
                              onPressed:
                                  (_testing || !widget.repo.isConnected)
                                  ? null
                                  : _runSelfTest,
                              icon: const Icon(
                                Icons.health_and_safety_outlined,
                                size: 16,
                              ),
                              label: Text(
                                _testing ? 'Probing...' : 'Self-Test',
                              ),
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: OutlinedButton.icon(
                              onPressed: widget.repo.isConnected
                                  ? _openCalibrationSheet
                                  : null,
                              icon: const Icon(Icons.tune_rounded, size: 16),
                              label: const Text('Calibration'),
                            ),
                          ),
                        ],
                      ),
                      if (_selfTest != null) ...[
                        const SizedBox(height: 12),
                        Text(
                          'ToF: ${_selfTest!.tofOk ? 'OK (${_selfTest!.tofMm}mm)' : 'FAULT'}  ·  '
                          'IMU: ${_selfTest!.imuOk ? 'OK (${_selfTest!.tiltDeg}°)' : 'FAULT'}\n'
                          'Cliff: ${_selfTest!.cliffMv} mV  ·  VBAT: ${_selfTest!.vbat.toStringAsFixed(2)}V\n'
                          'RAM: ${_selfTest!.heapKb} KB  ·  PSRAM: ${_selfTest!.psramKb} KB  ·  '
                          'CamSleep: ${_selfTest!.camSleepOk ? 'OK' : 'Fallback'}',
                          style: NekoTheme.mono(
                            context,
                            size: 11,
                            color: muted,
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
              ),

              const SizedBox(height: 18),

              // 4. Appearance
              _SysHeader(label: 'APPEARANCE'),
              const SizedBox(height: 8),
              Card(
                child: SwitchListTile(
                  title: const Text(
                    'Dark Mode',
                    style: TextStyle(fontSize: 14),
                  ),
                  subtitle: const Text(
                    'Matches OLED night FPV theme',
                    style: TextStyle(fontSize: 12),
                  ),
                  value: widget.repo.isDarkMode,
                  onChanged: widget.repo.setDarkMode,
                ),
              ),
            ],
          ),
        );
      },
    );
  }
}

class _SysHeader extends StatelessWidget {
  const _SysHeader({required this.label});
  final String label;

  @override
  Widget build(BuildContext context) {
    final isDark = Theme.of(context).brightness == Brightness.dark;
    return Text(
      label,
      style: NekoTheme.mono(
        context,
        size: 11,
        weight: FontWeight.w600,
        color: isDark ? NekoTheme.darkMuted : NekoTheme.lightMuted,
      ),
    );
  }
}

class _CalSlider extends StatelessWidget {
  const _CalSlider({
    required this.label,
    required this.valueLabel,
    required this.value,
    required this.min,
    required this.max,
    required this.onChanged,
  });

  final String label;
  final String valueLabel;
  final double value;
  final double min;
  final double max;
  final ValueChanged<double> onChanged;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Text(label, style: const TextStyle(fontSize: 13)),
            Text(valueLabel, style: NekoTheme.mono(context, size: 12)),
          ],
        ),
        Slider(
          value: value.clamp(min, max),
          min: min,
          max: max,
          onChanged: onChanged,
        ),
      ],
    );
  }
}
