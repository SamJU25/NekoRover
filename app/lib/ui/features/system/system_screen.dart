import 'dart:io';

import 'package:file_picker/file_picker.dart';
import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../../../data/models/robot_models.dart';
import '../../../data/repositories/robot_repository.dart';
import '../../../data/services/ota_update_service.dart';
import '../../core/neko_controls.dart';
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
            16,
            4,
            16,
            MediaQuery.of(ctx).viewInsets.bottom + 20,
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              const Text(
                'Pair with NekoRover',
                style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600),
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
                  'Connect via 192.168.4.1 with zero router',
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
                decoration: const InputDecoration(labelText: 'Rover host / IP'),
              ),
              const SizedBox(height: 10),
              TextField(
                controller: pinCtrl,
                keyboardType: TextInputType.number,
                maxLength: 6,
                decoration: const InputDecoration(labelText: '6-digit PIN'),
              ),
              const SizedBox(height: 8),
              NekoButton(
                label: 'Unlock & connect',
                variant: NekoButtonVariant.primary,
                height: 40,
                expand: true,
                onTap: () async {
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
                            ? 'Paired and connected'
                            : (res.error ?? 'Pairing failed'),
                      ),
                    ),
                  );
                },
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
            16,
            4,
            16,
            MediaQuery.of(ctx).viewInsets.bottom + 20,
          ),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              const Text(
                'Save home Wi-Fi to rover',
                style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600),
              ),
              const SizedBox(height: 6),
              const Text(
                'Works over Bluetooth or Direct Wi-Fi. Stored in NVS slot 0–2.',
                style: TextStyle(fontSize: 12),
              ),
              const SizedBox(height: 12),
              TextField(
                controller: ssidCtrl,
                decoration: const InputDecoration(
                  labelText: 'Wi-Fi SSID (2.4 GHz)',
                ),
              ),
              const SizedBox(height: 10),
              TextField(
                controller: passCtrl,
                obscureText: true,
                decoration: const InputDecoration(labelText: 'Wi-Fi password'),
              ),
              const SizedBox(height: 10),
              NekoSegmented<int>(
                items: const [(0, 'Slot 0'), (1, 'Slot 1'), (2, 'Slot 2')],
                selected: slot,
                onChanged: (s) => setSheet(() => slot = s),
              ),
              const SizedBox(height: 12),
              NekoButton(
                label: 'Save & connect',
                variant: NekoButtonVariant.primary,
                height: 40,
                expand: true,
                onTap: () async {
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
                        ok ? 'Wi-Fi saved — rover reconnecting' : 'Save failed',
                      ),
                    ),
                  );
                },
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
            padding: const EdgeInsets.fromLTRB(16, 0, 16, 24),
            children: [
              const Text(
                'Live calibration',
                style: TextStyle(fontSize: 16, fontWeight: FontWeight.w600),
              ),
              const SizedBox(height: 4),
              const Text(
                'Saved to NVS immediately while rover is stationary.',
                style: TextStyle(fontSize: 12),
              ),
              const SizedBox(height: 12),
              _CalSlider(
                label: 'Left motor trim',
                valueLabel: '${cfg.trimL}%',
                value: cfg.trimL.toDouble(),
                min: -20,
                max: 20,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(trimL: v.round())),
              ),
              _CalSlider(
                label: 'Right motor trim',
                valueLabel: '${cfg.trimR}%',
                value: cfg.trimR.toDouble(),
                min: -20,
                max: 20,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(trimR: v.round())),
              ),
              _CalSlider(
                label: 'Min breakaway PWM',
                valueLabel: '${cfg.minPwm}',
                value: cfg.minPwm.toDouble(),
                min: 150,
                max: 500,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(minPwm: v.round())),
              ),
              _CalSlider(
                label: '90° pivot duration',
                valueLabel: '${cfg.turn90Ms} ms',
                value: cfg.turn90Ms.toDouble(),
                min: 120,
                max: 1200,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(turn90Ms: v.round())),
              ),
              _CalSlider(
                label: 'ToF obstacle stop',
                valueLabel: '${cfg.tofStop} mm',
                value: cfg.tofStop.toDouble(),
                min: 50,
                max: 250,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(tofStop: v.round())),
              ),
              _CalSlider(
                label: 'VBAT multiplier',
                valueLabel: cfg.vbatCal.toStringAsFixed(3),
                value: cfg.vbatCal,
                min: 0.85,
                max: 1.15,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(vbatCal: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Invert left motor'),
                value: cfg.invL,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(invL: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Invert right motor'),
                value: cfg.invR,
                onChanged: (v) => setSheet(() => cfg = cfg.copyWith(invR: v)),
              ),
              SwitchListTile(
                contentPadding: EdgeInsets.zero,
                title: const Text('Cliff guard enabled'),
                value: cfg.cliffEn,
                onChanged: (v) =>
                    setSheet(() => cfg = cfg.copyWith(cliffEn: v)),
              ),
              const SizedBox(height: 12),
              NekoButton(
                label: 'Apply & save',
                variant: NekoButtonVariant.primary,
                height: 40,
                expand: true,
                onTap: () async {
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
          ? 'Up to date'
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
    final p = NekoTheme.of(context);
    return ListenableBuilder(
      listenable: widget.repo,
      builder: (context, _) {
        final info = widget.repo.systemInfo;

        return SafeArea(
          child: Container(
            color: p.canvas,
            child: ListView(
              padding: const EdgeInsets.fromLTRB(12, 12, 12, 24),
              children: [
                // 1. Connection
                const NekoSectionHeader(title: 'Connection'),
                NekoPanel(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Container(
                            width: 8,
                            height: 8,
                            decoration: BoxDecoration(
                              shape: BoxShape.circle,
                              color: widget.repo.isConnected ? p.ok : p.text3,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: Text(
                              widget.repo.connectionLabel,
                              style: TextStyle(
                                fontSize: 13.5,
                                fontWeight: FontWeight.w600,
                                color: p.text,
                              ),
                            ),
                          ),
                          if (widget.repo.isConnected)
                            GestureDetector(
                              onTap: widget.repo.disconnect,
                              child: Text(
                                'Disconnect',
                                style: TextStyle(
                                  fontSize: 12,
                                  fontWeight: FontWeight.w500,
                                  color: p.crit,
                                ),
                              ),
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
                            color: p.text3,
                          ),
                        ),
                      ],
                      const SizedBox(height: 12),
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: 'Auto connect',
                              variant: NekoButtonVariant.primary,
                              height: 36,
                              expand: true,
                              onTap: widget.repo.isConnecting
                                  ? null
                                  : widget.repo.connectAuto,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: NekoButton(
                              label: 'Pair PIN',
                              height: 36,
                              expand: true,
                              onTap: _openPairingSheet,
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 8),
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: 'Bluetooth',
                              height: 36,
                              expand: true,
                              onTap: widget.repo.isConnecting
                                  ? null
                                  : widget.repo.connectBle,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: NekoButton(
                              label: 'Demo Rover',
                              height: 36,
                              expand: true,
                              onTap: widget.repo.isConnecting
                                  ? null
                                  : widget.repo.connectDemo,
                            ),
                          ),
                        ],
                      ),
                      Divider(height: 22, color: p.hairline),
                      Row(
                        children: [
                          Expanded(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: [
                                Text(
                                  'Offline Direct Wi-Fi',
                                  style: TextStyle(
                                    fontSize: 13,
                                    fontWeight: FontWeight.w500,
                                    color: p.text,
                                  ),
                                ),
                                Text(
                                  'Start NekoRover-Setup AP over BLE (zero router)',
                                  style: TextStyle(
                                    fontSize: 11.5,
                                    color: p.text3,
                                  ),
                                ),
                              ],
                            ),
                          ),
                          Switch(
                            value: info.apActive,
                            onChanged: widget.repo.isConnected
                                ? (en) => widget.repo.setDirectAp(en)
                                : null,
                          ),
                        ],
                      ),
                      const SizedBox(height: 8),
                      NekoButton(
                        label: 'Configure home Wi-Fi slot',
                        icon: Icons.router_outlined,
                        height: 34,
                        expand: true,
                        onTap: widget.repo.isConnected
                            ? _openWifiSetupSheet
                            : null,
                      ),
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 2. Updates
                const NekoSectionHeader(title: 'Firmware & app updates'),
                NekoPanel(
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
                              weight: FontWeight.w500,
                            ),
                          ),
                          Text(
                            'App v${OtaUpdateService.appVersion}',
                            style: NekoTheme.mono(
                              context,
                              size: 12,
                              color: p.text3,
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
                            color: p.text2,
                          ),
                        ),
                      ],
                      const SizedBox(height: 12),
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: 'Check updates',
                              height: 36,
                              expand: true,
                              onTap: _checkingUpdate ? null : _checkUpdates,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: NekoButton(
                              label: 'Flash .bin OTA',
                              variant: NekoButtonVariant.primary,
                              height: 36,
                              expand: true,
                              onTap: _uploadingOta
                                  ? null
                                  : _uploadLocalFirmwareOta,
                            ),
                          ),
                        ],
                      ),
                      if (_release?.apkDownloadUrl != null) ...[
                        const SizedBox(height: 8),
                        NekoButton(
                          label: 'Download App APK (${_release!.tagName})',
                          icon: Icons.download_rounded,
                          height: 34,
                          expand: true,
                          onTap: () => launchUrl(
                            Uri.parse(_release!.apkDownloadUrl!),
                            mode: LaunchMode.externalApplication,
                          ),
                        ),
                      ],
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 3. Diagnostics & Calibration
                const NekoSectionHeader(title: 'Diagnostics & calibration'),
                NekoPanel(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Row(
                        children: [
                          Expanded(
                            child: NekoButton(
                              label: _testing ? 'Probing...' : 'Self-Test',
                              height: 36,
                              expand: true,
                              onTap: (_testing || !widget.repo.isConnected)
                                  ? null
                                  : _runSelfTest,
                            ),
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: NekoButton(
                              label: 'Calibration',
                              height: 36,
                              expand: true,
                              onTap: widget.repo.isConnected
                                  ? _openCalibrationSheet
                                  : null,
                            ),
                          ),
                        ],
                      ),
                      if (_selfTest != null) ...[
                        const SizedBox(height: 10),
                        Container(
                          padding: const EdgeInsets.all(10),
                          decoration: BoxDecoration(
                            color: p.panelSub,
                            borderRadius: BorderRadius.circular(4),
                            border: Border.all(color: p.hairline),
                          ),
                          child: Text(
                            'ToF: ${_selfTest!.tofOk ? 'OK (${_selfTest!.tofMm}mm)' : 'FAULT'}  ·  '
                            'IMU: ${_selfTest!.imuOk ? 'OK (${_selfTest!.tiltDeg}°)' : 'FAULT'}\n'
                            'Cliff: ${_selfTest!.cliffMv} mV  ·  VBAT: ${_selfTest!.vbat.toStringAsFixed(2)}V\n'
                            'RAM: ${_selfTest!.heapKb} KB  ·  PSRAM: ${_selfTest!.psramKb} KB  ·  '
                            'CamSleep: ${_selfTest!.camSleepOk ? 'OK' : 'Fallback'}',
                            style: NekoTheme.mono(
                              context,
                              size: 11,
                              color: p.text2,
                            ),
                          ),
                        ),
                      ],
                    ],
                  ),
                ),

                const SizedBox(height: 16),

                // 4. Appearance
                const NekoSectionHeader(title: 'Appearance'),
                NekoPanel(
                  child: NekoSegmented<bool>(
                    items: const [(false, 'Light'), (true, 'Graphite dark')],
                    selected: widget.repo.isDarkMode,
                    onChanged: widget.repo.setDarkMode,
                  ),
                ),
              ],
            ),
          ),
        );
      },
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
    final p = NekoTheme.of(context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          mainAxisAlignment: MainAxisAlignment.spaceBetween,
          children: [
            Text(label, style: TextStyle(fontSize: 12.5, color: p.text2)),
            Text(valueLabel, style: NekoTheme.mono(context, size: 11.5)),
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
