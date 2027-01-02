import 'package:flutter_test/flutter_test.dart';
import 'package:google_fonts/google_fonts.dart';
import 'package:material_ui/material_ui.dart';
import 'package:nekorover_app/data/repositories/robot_repository.dart';
import 'package:nekorover_app/ui/core/neko_theme.dart';
import 'package:nekorover_app/ui/features/drive/drive_screen.dart';
import 'package:nekorover_app/ui/features/drive/virtual_joystick.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  setUpAll(() {
    GoogleFonts.config.allowRuntimeFetching = false;
  });

  testWidgets(
    'VirtualJoystick emits clamped vectors and resets to (0,0) on release',
    (tester) async {
      final samples = <(double, double)>[];
      var released = false;

      await tester.pumpWidget(
        MaterialApp(
          theme: NekoTheme.light(),
          home: Scaffold(
            body: Center(
              child: VirtualJoystick(
                size: 160,
                onMove: (x, y) => samples.add((x, y)),
                onRelease: () => released = true,
              ),
            ),
          ),
        ),
      );

      final center = tester.getCenter(find.byType(VirtualJoystick));
      final gesture = await tester.startGesture(center);
      await gesture.moveBy(const Offset(0, -60)); // drag up -> +y throttle
      await tester.pump(const Duration(milliseconds: 60)); // 20 Hz timer tick
      await gesture.up();
      await tester.pump();

      expect(samples.any((s) => s.$2 > 0.5), isTrue);
      expect(samples.last, (0.0, 0.0));
      expect(released, isTrue);
    },
  );

  testWidgets('DriveScreen renders live expression mirror and STOP control', (
    tester,
  ) async {
    SharedPreferences.setMockInitialValues({});
    final repo = RobotRepository();
    await tester.runAsync(() async {
      await repo.init();
      await repo.connectDemo();
    });

    await tester.pumpWidget(
      MaterialApp(
        theme: NekoTheme.light(),
        home: Scaffold(
          body: DriveScreen(repo: repo, onOpenPetTab: () {}),
        ),
      ),
    );
    await tester.pump(const Duration(milliseconds: 50));

    expect(find.text('STOP'), findsOneWidget);
    expect(find.text('Face Mirror'), findsOneWidget);

    await tester.runAsync(() => repo.disconnect());
  });
}
