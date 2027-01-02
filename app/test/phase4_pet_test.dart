import 'package:flutter_test/flutter_test.dart';
import 'package:google_fonts/google_fonts.dart';
import 'package:material_ui/material_ui.dart';
import 'package:nekorover_app/data/repositories/robot_repository.dart';
import 'package:nekorover_app/data/services/audio_cast_service.dart';
import 'package:nekorover_app/ui/core/neko_theme.dart';
import 'package:nekorover_app/ui/features/pet/pet_screen.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  setUpAll(() {
    GoogleFonts.config.allowRuntimeFetching = false;
  });

  testWidgets('PetScreen renders commands, 16 expressions, Soundbox, and Personality', (
    tester,
  ) async {
    SharedPreferences.setMockInitialValues({});
    final repo = RobotRepository();
    final audio = AudioCastService();
    await tester.runAsync(() async {
      await repo.init();
      await repo.connectDemo();
    });

    await tester.pumpWidget(
      MaterialApp(
        theme: NekoTheme.light(),
        home: Scaffold(
          body: PetScreen(repo: repo, audioCast: audio),
        ),
      ),
    );
    await tester.pump();

    expect(find.text('Commands'), findsOneWidget);
    expect(find.text('Expressions'), findsOneWidget);
    expect(find.text('Happy'), findsOneWidget);

    await tester.drag(find.byType(ListView), const Offset(0, -350));
    await tester.pump();
    expect(find.text('Cast phone audio'), findsOneWidget);

    await tester.drag(find.byType(ListView), const Offset(0, -450));
    await tester.pump();
    expect(find.text('Personality & memory'), findsOneWidget);

    await tester.runAsync(() async {
      await audio.stop();
      await repo.disconnect();
    });
  });
}
