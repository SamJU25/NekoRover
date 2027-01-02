enum NekoEmotion {
  neutral('neutral', 'Neutral'),
  happy('happy', 'Happy'),
  laughing('laughing', 'Laughing'),
  loving('loving', 'Loving'),
  kissy('kissy', 'Kissy'),
  cool('cool', 'Cool'),
  winking('winking', 'Winking'),
  relaxed('relaxed', 'Relaxed'),
  confused('confused', 'Confused'),
  shocked('shocked', 'Shocked'),
  angry('angry', 'Angry'),
  embarrassed('embarrassed', 'Shy'),
  sad('sad', 'Sad'),
  crying('crying', 'Crying'),
  sleepy('sleepy', 'Sleepy'),
  dizzy('dizzy', 'Dizzy');

  const NekoEmotion(this.wire, this.label);
  final String wire;
  final String label;

  static NekoEmotion fromWire(String? raw) {
    if (raw == null) return NekoEmotion.neutral;
    for (final e in NekoEmotion.values) {
      if (e.wire == raw) return e;
    }
    return NekoEmotion.neutral;
  }
}

enum PetMode {
  auto('auto', 'Auto'),
  manual('manual', 'Manual'),
  follow('follow', 'Follow'),
  dance('dance', 'Dance'),
  sleep('sleep', 'Sleep');

  const PetMode(this.wire, this.label);
  final String wire;
  final String label;

  static PetMode fromWire(String? raw) {
    if (raw == null) return PetMode.auto;
    for (final m in PetMode.values) {
      if (m.wire == raw) return m;
    }
    return PetMode.auto;
  }
}

enum TransportKind {
  none('Offline'),
  wifi('Wi-Fi'),
  directAp('Direct Wi-Fi'),
  ble('Bluetooth'),
  demo('Demo Rover');

  const TransportKind(this.label);
  final String label;

  bool get supportsMedia =>
      this == TransportKind.wifi ||
      this == TransportKind.directAp ||
      this == TransportKind.demo;
}

class Telemetry {
  const Telemetry({
    this.tofMm = 420,
    this.cliffLeft = false,
    this.cliffRight = false,
    this.imuState = 1,
    this.vbat = 7.95,
    this.batteryPct = 82,
    this.charging = false,
    this.emotion = NekoEmotion.neutral,
    this.drives = const [80, 55, 65, 25, 15],
    this.mode = PetMode.auto,
    this.rssi = -54,
    this.fps = 60,
    this.heapKb = 148,
    this.psramKb = 7760,
  });

  final int tofMm;
  final bool cliffLeft;
  final bool cliffRight;
  final int imuState; // 0=fault, 1=ok, 2=flipped
  final double vbat;
  final int batteryPct;
  final bool charging;
  final NekoEmotion emotion;
  final List<int> drives;
  final PetMode mode;
  final int rssi;
  final int fps;
  final int heapKb;
  final int psramKb;

  bool get isFlipped => imuState == 2;
  bool get cliffTriggered => cliffLeft || cliffRight;
  bool get obstacleClose => tofMm > 0 && tofMm < 85;
  bool get lowBattery => !charging && batteryPct <= 20;

  factory Telemetry.fromJson(Map<String, dynamic> p) {
    final cl = (p['cl'] as List?) ?? const [0, 0];
    final bat = (p['bat'] as Map<String, dynamic>?) ?? const {};
    final drvRaw = (p['drv'] as List?) ?? const [80, 55, 65, 25, 15];
    return Telemetry(
      tofMm: (p['tof'] as num?)?.toInt() ?? -1,
      cliffLeft: cl.isNotEmpty && ((cl[0] as num?)?.toInt() ?? 0) != 0,
      cliffRight: cl.length > 1 && ((cl[1] as num?)?.toInt() ?? 0) != 0,
      imuState: (p['imu'] as num?)?.toInt() ?? 1,
      vbat: (bat['v'] as num?)?.toDouble() ?? 0.0,
      batteryPct: (bat['pct'] as num?)?.toInt() ?? 0,
      charging: ((bat['chg'] as num?)?.toInt() ?? 0) != 0,
      emotion: NekoEmotion.fromWire(p['emo'] as String?),
      drives: drvRaw.map((e) => (e as num).toInt()).toList(growable: false),
      mode: PetMode.fromWire(p['mode'] as String?),
      rssi: (p['rssi'] as num?)?.toInt() ?? 0,
      fps: (p['fps'] as num?)?.toInt() ?? 0,
      heapKb: (p['heap'] as num?)?.toInt() ?? 0,
      psramKb: (p['psram'] as num?)?.toInt() ?? 0,
    );
  }

  Telemetry copyWith({
    int? tofMm,
    bool? cliffLeft,
    bool? cliffRight,
    int? imuState,
    double? vbat,
    int? batteryPct,
    bool? charging,
    NekoEmotion? emotion,
    List<int>? drives,
    PetMode? mode,
    int? rssi,
    int? fps,
    int? heapKb,
    int? psramKb,
  }) {
    return Telemetry(
      tofMm: tofMm ?? this.tofMm,
      cliffLeft: cliffLeft ?? this.cliffLeft,
      cliffRight: cliffRight ?? this.cliffRight,
      imuState: imuState ?? this.imuState,
      vbat: vbat ?? this.vbat,
      batteryPct: batteryPct ?? this.batteryPct,
      charging: charging ?? this.charging,
      emotion: emotion ?? this.emotion,
      drives: drives ?? this.drives,
      mode: mode ?? this.mode,
      rssi: rssi ?? this.rssi,
      fps: fps ?? this.fps,
      heapKb: heapKb ?? this.heapKb,
      psramKb: psramKb ?? this.psramKb,
    );
  }
}

class PetMemory {
  const PetMemory({
    this.affection = 50,
    this.playful = 50,
    this.cuddly = 50,
    this.bold = 50,
    this.bondTier = 0,
    this.petCount = 0,
    this.voiceCount = 0,
    this.uptimeMinutes = 0,
  });

  final int affection;
  final int playful;
  final int cuddly;
  final int bold;
  final int bondTier; // 0=Cautious, 1=Friendly, 2=Devoted
  final int petCount;
  final int voiceCount;
  final int uptimeMinutes;

  String get bondLabel => switch (bondTier) {
    2 => 'Devoted',
    1 => 'Friendly',
    _ => 'Cautious',
  };

  factory PetMemory.fromJson(Map<String, dynamic> p) {
    return PetMemory(
      affection: (p['aff'] as num?)?.toInt() ?? 50,
      playful: (p['play'] as num?)?.toInt() ?? 50,
      cuddly: (p['cud'] as num?)?.toInt() ?? 50,
      bold: (p['bold'] as num?)?.toInt() ?? 50,
      bondTier: (p['bond'] as num?)?.toInt() ?? 0,
      petCount: (p['pets'] as num?)?.toInt() ?? 0,
      voiceCount: (p['voice'] as num?)?.toInt() ?? 0,
      uptimeMinutes: (p['up_m'] as num?)?.toInt() ?? 0,
    );
  }
}

class SystemInfo {
  const SystemInfo({
    this.fwVersion = '1.4.0',
    this.board = 'esp32s3-n16r8',
    this.uptimeSec = 0,
    this.voiceReady = true,
    this.apActive = false,
    this.ip = '',
  });

  final String fwVersion;
  final String board;
  final int uptimeSec;
  final bool voiceReady;
  final bool apActive;
  final String ip;

  factory SystemInfo.fromJson(Map<String, dynamic> p) {
    return SystemInfo(
      fwVersion: (p['fw'] as String?) ?? '1.4.0',
      board: (p['board'] as String?) ?? 'esp32s3-n16r8',
      uptimeSec: (p['up_s'] as num?)?.toInt() ?? 0,
      voiceReady: (p['voice'] as bool?) ?? false,
      apActive: (p['ap'] as bool?) ?? false,
      ip: (p['ip'] as String?) ?? '',
    );
  }
}

class SelfTestResult {
  const SelfTestResult({
    required this.tofOk,
    required this.tofMm,
    required this.imuOk,
    required this.tiltDeg,
    required this.cliffMv,
    required this.vbat,
    required this.camSleepOk,
    required this.heapKb,
    required this.psramKb,
  });

  final bool tofOk;
  final int tofMm;
  final bool imuOk;
  final int tiltDeg;
  final int cliffMv;
  final double vbat;
  final bool camSleepOk;
  final int heapKb;
  final int psramKb;

  factory SelfTestResult.fromJson(Map<String, dynamic> p) {
    return SelfTestResult(
      tofOk: (p['tof_ok'] as bool?) ?? false,
      tofMm: (p['tof_mm'] as num?)?.toInt() ?? -1,
      imuOk: (p['imu_ok'] as bool?) ?? false,
      tiltDeg: (p['tilt'] as num?)?.toInt() ?? 0,
      cliffMv: (p['cliff_mv'] as num?)?.toInt() ?? 0,
      vbat: (p['vbat'] as num?)?.toDouble() ?? 0.0,
      camSleepOk: (p['cam_sleep_ok'] as bool?) ?? false,
      heapKb: (p['heap_kb'] as num?)?.toInt() ?? 0,
      psramKb: (p['psram_kb'] as num?)?.toInt() ?? 0,
    );
  }
}

class CalibrationConfig {
  const CalibrationConfig({
    this.trimL = 0,
    this.trimR = 0,
    this.invL = false,
    this.invR = false,
    this.minPwm = 330,
    this.turn90Ms = 340,
    this.tofStop = 75,
    this.tofOff = 0,
    this.cliffEn = true,
    this.vbatCal = 1.0,
  });

  final int trimL;
  final int trimR;
  final bool invL;
  final bool invR;
  final int minPwm;
  final int turn90Ms;
  final int tofStop;
  final int tofOff;
  final bool cliffEn;
  final double vbatCal;

  Map<String, dynamic> toJson() => {
    'trim_l': trimL,
    'trim_r': trimR,
    'inv_l': invL ? 1 : 0,
    'inv_r': invR ? 1 : 0,
    'min_pwm': minPwm,
    'turn90_ms': turn90Ms,
    'tof_stop': tofStop,
    'tof_off': tofOff,
    'cliff_en': cliffEn,
    'vbat_cal': double.parse(vbatCal.toStringAsFixed(3)),
  };

  CalibrationConfig copyWith({
    int? trimL,
    int? trimR,
    bool? invL,
    bool? invR,
    int? minPwm,
    int? turn90Ms,
    int? tofStop,
    int? tofOff,
    bool? cliffEn,
    double? vbatCal,
  }) {
    return CalibrationConfig(
      trimL: trimL ?? this.trimL,
      trimR: trimR ?? this.trimR,
      invL: invL ?? this.invL,
      invR: invR ?? this.invR,
      minPwm: minPwm ?? this.minPwm,
      turn90Ms: turn90Ms ?? this.turn90Ms,
      tofStop: tofStop ?? this.tofStop,
      tofOff: tofOff ?? this.tofOff,
      cliffEn: cliffEn ?? this.cliffEn,
      vbatCal: vbatCal ?? this.vbatCal,
    );
  }
}

class ReleaseInfo {
  const ReleaseInfo({
    required this.tagName,
    required this.notes,
    this.fwDownloadUrl,
    this.apkDownloadUrl,
  });

  final String tagName;
  final String notes;
  final String? fwDownloadUrl;
  final String? apkDownloadUrl;
}
