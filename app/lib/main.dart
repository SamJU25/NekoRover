import 'package:material_ui/material_ui.dart';

import 'data/models/robot_models.dart';
import 'data/repositories/robot_repository.dart';
import 'data/services/audio_cast_service.dart';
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
          home: Scaffold(
            appBar: AppBar(
              title: const Text('NekoRover'),
              actions: [
                Padding(
                  padding: const EdgeInsets.only(right: 12),
                  child: ActionChip(
                    avatar: Icon(
                      _repo.isConnected
                          ? (_repo.transportKind == TransportKind.ble
                                ? Icons.bluetooth_connected_rounded
                                : Icons.wifi_rounded)
                          : Icons.link_off_rounded,
                      size: 15,
                      color: _repo.isConnected ? NekoTheme.ok : null,
                    ),
                    label: Text(
                      _repo.transportKind.label,
                      style: const TextStyle(fontSize: 12),
                    ),
                    visualDensity: VisualDensity.compact,
                    onPressed: () => setState(() => _tabIndex = 2),
                  ),
                ),
              ],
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
            bottomNavigationBar: NavigationBar(
              selectedIndex: _tabIndex,
              onDestinationSelected: (i) => setState(() => _tabIndex = i),
              destinations: const [
                NavigationDestination(
                  icon: Icon(Icons.gamepad_outlined),
                  selectedIcon: Icon(Icons.gamepad_rounded),
                  label: 'Drive',
                ),
                NavigationDestination(
                  icon: Icon(Icons.pets_outlined),
                  selectedIcon: Icon(Icons.pets_rounded),
                  label: 'Pet',
                ),
                NavigationDestination(
                  icon: Icon(Icons.tune_outlined),
                  selectedIcon: Icon(Icons.tune_rounded),
                  label: 'System',
                ),
              ],
            ),
          ),
        );
      },
    );
  }
}
