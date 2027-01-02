import 'package:flutter_test/flutter_test.dart';
import 'package:google_fonts/google_fonts.dart';
import 'package:material_ui/material_ui.dart';
import 'package:nekorover_app/data/repositories/robot_repository.dart';
import 'package:nekorover_app/main.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  setUpAll(() {
    GoogleFonts.config.allowRuntimeFetching = false;
  });

  testWidgets('Full 3-tab NekoRoverApp navigates Drive -> Pet -> System cleanly', (
    tester,
  ) async {
    SharedPreferences.setMockInitialValues({});
    final repo = RobotRepository();
    await tester.runAsync(() async {
      await repo.init();
      await repo.connectDemo();
    });

    await tester.pumpWidget(NekoRoverApp(repository: repo));
    await tester.pump(const Duration(milliseconds: 50));

    // Tab 1: Drive
    expect(find.text('NekoRover'), findsOneWidget);
    expect(find.text('STOP'), findsOneWidget);

    // Tab 2: Pet
    await tester.tap(find.text('Pet'));
    await tester.pump();
    expect(find.text('EXPRESSIONS (16)'), findsOneWidget);

    // Tab 3: System
    await tester.tap(find.text('System'));
    await tester.pump();
    expect(find.text('FIRMWARE & APP UPDATES'), findsOneWidget);
    await tester.drag(find.byType(ListView).last, const Offset(0, -300));
    await tester.pump();
    expect(find.text('Self-Test'), findsOneWidget);

    await tester.runAsync(() => repo.disconnect());
  });
}
