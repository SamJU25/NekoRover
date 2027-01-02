import 'package:material_ui/material_ui.dart';

import 'data/repositories/robot_repository.dart';
import 'data/services/audio_cast_service.dart';
import 'ui/core/neko_controls.dart';
import 'ui/core/neko_theme.dart';
import 'ui/features/drive/drive_screen.dart';
import 'ui/features/pet/pet_screen.dart';
import 'ui/features/system/system_screen.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(const NekoRoverApp());
}

class NekoRoverApp extends StatefulWidget {
  const NekoRoverApp({super.key, this.repository});

  final RobotRepository? repository;

  @override
  State<NekoRoverApp> createState() => _NekoRoverAppState();
}

class _NekoRoverAppState extends State<NekoRoverApp> {
  late final RobotRepository _repo;
  late final AudioCastService _audioCast;
  int _tabIndex = 0;

  @override
  void initState() {
    super.initState();
    _repo = widget.repository ?? RobotRepository();
    _audioCast = AudioCastService();
    if (widget.repository == null) {
      _repo.init();
    }
  }

  @override
  void dispose() {
    _audioCast.dispose();
    if (widget.repository == null) {
      _repo.dispose();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: _repo,
      builder: (context, _) {
        return MaterialApp(
          title: 'NekoRover',
          debugShowCheckedModeBanner: false,
          theme: NekoTheme.light(),
          darkTheme: NekoTheme.dark(),
          themeMode: _repo.isDarkMode ? ThemeMode.dark : ThemeMode.light,
          home: Builder(
            builder: (ctx) {
              final p = NekoTheme.of(ctx);
              return Scaffold(
                backgroundColor: p.canvas,
                appBar: PreferredSize(
                  preferredSize: const Size.fromHeight(48),
                  child: Container(
                    decoration: BoxDecoration(
                      color: p.panel,
                      border: Border(
                        bottom: BorderSide(color: p.hairlineStrong, width: 1),
                      ),
                    ),
                    child: SafeArea(
                      bottom: false,
                      child: Padding(
                        padding: const EdgeInsets.symmetric(horizontal: 14),
                        child: Row(
                          children: [
                            Text(
                              'NekoRover',
                              style: TextStyle(
                                fontSize: 15,
                                fontWeight: FontWeight.w600,
                                letterSpacing: -0.25,
                                color: p.text,
                              ),
                            ),
                            const SizedBox(width: 7),
                            Text(
                              '4WD',
                              style: NekoTheme.mono(
                                ctx,
                                size: 11,
                                color: p.text3,
                              ),
                            ),
                            const Spacer(),
                            Material(
                              color: p.surface,
                              shape: RoundedRectangleBorder(
                                borderRadius: BorderRadius.circular(4),
                                side: BorderSide(color: p.hairlineStrong),
                              ),
                              child: InkWell(
                                borderRadius: BorderRadius.circular(4),
                                onTap: () => setState(() => _tabIndex = 2),
                                child: Padding(
                                  padding: const EdgeInsets.symmetric(
                                    horizontal: 9,
                                    vertical: 5,
                                  ),
                                  child: Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: [
                                      Container(
                                        width: 6,
                                        height: 6,
                                        decoration: BoxDecoration(
                                          shape: BoxShape.circle,
                                          color: _repo.isConnected
                                              ? p.ok
                                              : p.text3,
                                        ),
                                      ),
                                      const SizedBox(width: 6),
                                      Text(
                                        _repo.transportKind.label,
                                        style: TextStyle(
                                          fontSize: 12,
                                          fontWeight: FontWeight.w500,
                                          color: p.text,
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ),
                          ],
                        ),
                      ),
                    ),
                  ),
                ),
                body: IndexedStack(
                  index: _tabIndex,
                  children: [
                    DriveScreen(
                      repo: _repo,
                      onOpenPetTab: () => setState(() => _tabIndex = 1),
                    ),
                    PetScreen(repo: _repo, audioCast: _audioCast),
                    SystemScreen(repo: _repo),
                  ],
                ),
                bottomNavigationBar: NekoBottomBar(
                  selectedIndex: _tabIndex,
                  onSelected: (i) => setState(() => _tabIndex = i),
                ),
              );
            },
          ),
        );
      },
    );
  }
}
