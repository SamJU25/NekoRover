import 'package:flutter_test/flutter_test.dart';
import 'package:nekorover_app/data/models/robot_models.dart';
import 'package:nekorover_app/data/repositories/robot_repository.dart';
import 'package:nekorover_app/data/services/demo_transport.dart';
import 'package:nekorover_app/data/services/ota_update_service.dart';
import 'package:nekorover_app/data/services/wifi_transport.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  test('Telemetry parses exact PROTOCOL.md v1 5 Hz payload', () {
    final tel = Telemetry.fromJson({
      'tof': 245,
      'cl': [1, 0],
      'imu': 2,
      'bat': {'v': 7.82, 'pct': 76, 'chg': 0},
      'emo': 'loving',
      'drv': [82, 55, 74, 30, 18],
      'mode': 'follow',
      'rssi': -58,
      'fps': 60,
      'heap': 142,
      'psram': 7820,
    });

    expect(tel.tofMm, 245);
    expect(tel.cliffLeft, isTrue);
    expect(tel.cliffRight, isFalse);
    expect(tel.cliffTriggered, isTrue);
    expect(tel.isFlipped, isTrue);
    expect(tel.batteryPct, 76);
    expect(tel.emotion, NekoEmotion.loving);
    expect(tel.mode, PetMode.follow);
  });

  test('PetMemory parses bond tiers and traits accurately', () {
    final mem = PetMemory.fromJson({
      'aff': 84,
      'play': 71,
      'cud': 88,
      'bold': 62,
      'bond': 2,
      'pets': 52,
      'voice': 19,
      'up_m': 140,
    });

    expect(mem.bondLabel, 'Devoted');
    expect(mem.affection, 84);
    expect(mem.petCount, 52);
    expect(mem.voiceCount, 19);
  });

  test('DemoTransport handles mode, emotion, memory reset, and Direct AP', () async {
    final demo = DemoTransport();
    expect(await demo.connect(), isTrue);

    await demo.sendCommand('mode', {'m': 'dance'});
    final info = await demo.sendCommand('sys.info', const {});
    expect(info?['p']['fw'], '1.4.0');

    final ap = await demo.sendCommand('wifi.ap', {'en': true});
    expect(ap?['p']['ap'], isTrue);

    final memReset = await demo.sendCommand('pet.mem', {'action': 'reset'});
    expect(memReset?['p']['pets'], 0);
    expect(memReset?['p']['bond'], 0);

    await demo.disconnect();
    expect(demo.isConnected, isFalse);
  });

  test('RobotRepository connects DemoTransport and updates state', () async {
    SharedPreferences.setMockInitialValues({});
    final repo = RobotRepository();
    await repo.init();

    expect(await repo.connectDemo(), isTrue);
    expect(repo.transportKind, TransportKind.demo);

    await repo.triggerEmotion(NekoEmotion.cool);
    await Future<void>.delayed(const Duration(milliseconds: 20));
    expect(repo.telemetry.emotion, NekoEmotion.cool);

    await repo.fetchMemory();
    expect(repo.memory.bondLabel, 'Friendly');

    await repo.resetMemory();
    expect(repo.memory.petCount, 0);

    await repo.disconnect();
    expect(repo.isConnected, isFalse);
  });

  test('OtaUpdateService.compareSemver prevents false-positive update claims', () {
    expect(OtaUpdateService.compareSemver('app-v1.0.0', '1.0.0'), 0);
    expect(OtaUpdateService.compareSemver('app-latest', '1.0.0'), 0);
    expect(OtaUpdateService.compareSemver('app-v0.9.9', '1.0.0'), lessThan(0));
    expect(OtaUpdateService.compareSemver('app-v1.0.1', '1.0.0'), greaterThan(0));
    expect(OtaUpdateService.compareSemver('app-v1.2.0', '1.0.0'), greaterThan(0));
  });

  test('WifiTransport.sanitizeHost strips scheme and trailing paths', () {
    expect(WifiTransport.sanitizeHost('http://192.168.1.42/'), '192.168.1.42');
    expect(WifiTransport.sanitizeHost('  https://nekorover.local/ws '), 'nekorover.local');
    expect(TransportKind.demo.supportsMedia, isFalse);
    expect(TransportKind.wifi.supportsMedia, isTrue);
    expect(TransportKind.directAp.supportsMedia, isTrue);
  });
}
