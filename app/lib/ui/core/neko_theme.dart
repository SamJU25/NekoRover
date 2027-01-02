import 'package:google_fonts/google_fonts.dart';
import 'package:material_ui/material_ui.dart';

/// Unified NekoRover architectural theme matching `index.html` and `simulator.html`
/// (Braun / Teenage Engineering light paper + clean OLED-dark FPV theme, `#00E5FF` cyan).
class NekoTheme {
  static const Color cyan = Color(0xFF00E5FF);
  static const Color cyanDim = Color(0xFF009FB2);
  static const Color danger = Color(0xFFD93829);
  static const Color warn = Color(0xFFD97706);
  static const Color ok = Color(0xFF15803D);

  static const Color lightBg = Color(0xFFF7F7F5);
  static const Color lightSurface = Color(0xFFFFFFFF);
  static const Color lightBorder = Color(0xFFE4E4E0);
  static const Color lightInk = Color(0xFF161719);
  static const Color lightMuted = Color(0xFF6B6F76);

  static const Color darkBg = Color(0xFF111315);
  static const Color darkSurface = Color(0xFF191C20);
  static const Color darkBorder = Color(0xFF282D34);
  static const Color darkInk = Color(0xFFF2F4F7);
  static const Color darkMuted = Color(0xFF8E96A0);

  static String? get _sansFamily => GoogleFonts.ibmPlexSans().fontFamily;
  static String? get _monoFamily => GoogleFonts.ibmPlexMono().fontFamily;

  static TextStyle mono(
    BuildContext context, {
    double size = 12,
    FontWeight weight = FontWeight.w500,
    Color? color,
  }) {
    return TextStyle(
      fontFamily: _monoFamily,
      fontSize: size,
      fontWeight: weight,
      color: color ?? Theme.of(context).colorScheme.onSurface,
    );
  }

  static ThemeData light() {
    return ThemeData(
      useMaterial3: true,
      brightness: Brightness.light,
      fontFamily: _sansFamily,
      scaffoldBackgroundColor: lightBg,
      colorScheme: const ColorScheme.light(
        primary: lightInk,
        onPrimary: Colors.white,
        secondary: cyanDim,
        onSecondary: Colors.white,
        surface: lightSurface,
        onSurface: lightInk,
        outline: lightBorder,
        error: danger,
      ),
      dividerColor: lightBorder,
      cardTheme: CardThemeData(
        color: lightSurface,
        elevation: 0,
        margin: EdgeInsets.zero,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(14),
          side: const BorderSide(color: lightBorder, width: 1),
        ),
      ),
      appBarTheme: AppBarTheme(
        backgroundColor: lightBg,
        foregroundColor: lightInk,
        elevation: 0,
        scrolledUnderElevation: 0,
        centerTitle: false,
        titleTextStyle: TextStyle(
          fontFamily: _sansFamily,
          fontSize: 17,
          fontWeight: FontWeight.w600,
          color: lightInk,
          letterSpacing: -0.2,
        ),
      ),
      navigationBarTheme: NavigationBarThemeData(
        backgroundColor: lightSurface,
        indicatorColor: lightInk.withValues(alpha: 0.08),
        elevation: 0,
        height: 64,
        labelTextStyle: WidgetStateProperty.resolveWith((states) {
          final selected = states.contains(WidgetState.selected);
          return TextStyle(
            fontFamily: _sansFamily,
            fontSize: 12,
            fontWeight: selected ? FontWeight.w600 : FontWeight.w500,
            color: selected ? lightInk : lightMuted,
          );
        }),
      ),
    );
  }

  static ThemeData dark() {
    return ThemeData(
      useMaterial3: true,
      brightness: Brightness.dark,
      fontFamily: _sansFamily,
      scaffoldBackgroundColor: darkBg,
      colorScheme: const ColorScheme.dark(
        primary: cyan,
        onPrimary: Color(0xFF071014),
        secondary: cyan,
        onSecondary: Color(0xFF071014),
        surface: darkSurface,
        onSurface: darkInk,
        outline: darkBorder,
        error: danger,
      ),
      dividerColor: darkBorder,
      cardTheme: CardThemeData(
        color: darkSurface,
        elevation: 0,
        margin: EdgeInsets.zero,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(14),
          side: const BorderSide(color: darkBorder, width: 1),
        ),
      ),
      appBarTheme: AppBarTheme(
        backgroundColor: darkBg,
        foregroundColor: darkInk,
        elevation: 0,
        scrolledUnderElevation: 0,
        centerTitle: false,
        titleTextStyle: TextStyle(
          fontFamily: _sansFamily,
          fontSize: 17,
          fontWeight: FontWeight.w600,
          color: darkInk,
          letterSpacing: -0.2,
        ),
      ),
      navigationBarTheme: NavigationBarThemeData(
        backgroundColor: darkSurface,
        indicatorColor: cyan.withValues(alpha: 0.14),
        elevation: 0,
        height: 64,
        labelTextStyle: WidgetStateProperty.resolveWith((states) {
          final selected = states.contains(WidgetState.selected);
          return TextStyle(
            fontFamily: _sansFamily,
            fontSize: 12,
            fontWeight: selected ? FontWeight.w600 : FontWeight.w500,
            color: selected ? cyan : darkMuted,
          );
        }),
      ),
    );
  }
}
