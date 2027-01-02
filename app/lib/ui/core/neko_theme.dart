import 'package:google_fonts/google_fonts.dart';
import 'package:material_ui/material_ui.dart';

/// Exact architectural palette matching NekoRover's `index.html` & `simulator.html`
/// (cool drafting slate `#D7DCE3`, `#F6F7F9` panel chrome, `#FFFFFF` surfaces,
/// `#14161A` solid ink active states, `#006DA8` quiet precision accent).
/// Cyan `#00E5FF` is reserved exclusively for Neko's black `1.69"` IPS display.
@immutable
class NekoPalette extends ThemeExtension<NekoPalette> {
  const NekoPalette({
    required this.canvas,
    required this.panel,
    required this.panelSub,
    required this.surface,
    required this.activeBg,
    required this.activeInk,
    required this.hairline,
    required this.hairlineStrong,
    required this.text,
    required this.text2,
    required this.text3,
    required this.accent,
    required this.ok,
    required this.warn,
    required this.crit,
  });

  final Color canvas;
  final Color panel;
  final Color panelSub;
  final Color surface;
  final Color activeBg;
  final Color activeInk;
  final Color hairline;
  final Color hairlineStrong;
  final Color text;
  final Color text2;
  final Color text3;
  final Color accent;
  final Color ok;
  final Color warn;
  final Color crit;

  /// Exact 1:1 match with `index.html` & `simulator.html` `:root` tokens.
  static const light = NekoPalette(
    canvas: Color(0xFFD7DCE3),
    panel: Color(0xFFF6F7F9),
    panelSub: Color(0xFFEEF0F4),
    surface: Color(0xFFFFFFFF),
    activeBg: Color(0xFF14161A),
    activeInk: Color(0xFFF7F8FA),
    hairline: Color(0x1C14161A), // rgba(20,22,26,0.11)
    hairlineStrong: Color(0x2E14161A), // rgba(20,22,26,0.18)
    text: Color(0xFF14161A),
    text2: Color(0xFF474E5C),
    text3: Color(0xFF68707F),
    accent: Color(0xFF006DA8),
    ok: Color(0xFF15803D),
    warn: Color(0xFFB45309),
    crit: Color(0xFFB91C1C),
  );

  /// Matte-graphite hardware instrument dark mode (zero neon chrome, off-white active ink).
  static const dark = NekoPalette(
    canvas: Color(0xFF0E1013),
    panel: Color(0xFF15181D),
    panelSub: Color(0xFF1B1F26),
    surface: Color(0xFF20252D),
    activeBg: Color(0xFFF0F2F6),
    activeInk: Color(0xFF111317),
    hairline: Color(0x1AFFFFFF),
    hairlineStrong: Color(0x2BFFFFFF),
    text: Color(0xFFECEFF4),
    text2: Color(0xFFA7AFBD),
    text3: Color(0xFF8E97A7), // >= 5.0:1 contrast on #20252D (WCAG AA)
    accent: Color(0xFF56B4E9),
    ok: Color(0xFF34A853),
    warn: Color(0xFFD97706),
    crit: Color(0xFFDC2626),
  );

  @override
  NekoPalette copyWith({
    Color? canvas,
    Color? panel,
    Color? panelSub,
    Color? surface,
    Color? activeBg,
    Color? activeInk,
    Color? hairline,
    Color? hairlineStrong,
    Color? text,
    Color? text2,
    Color? text3,
    Color? accent,
    Color? ok,
    Color? warn,
    Color? crit,
  }) {
    return NekoPalette(
      canvas: canvas ?? this.canvas,
      panel: panel ?? this.panel,
      panelSub: panelSub ?? this.panelSub,
      surface: surface ?? this.surface,
      activeBg: activeBg ?? this.activeBg,
      activeInk: activeInk ?? this.activeInk,
      hairline: hairline ?? this.hairline,
      hairlineStrong: hairlineStrong ?? this.hairlineStrong,
      text: text ?? this.text,
      text2: text2 ?? this.text2,
      text3: text3 ?? this.text3,
      accent: accent ?? this.accent,
      ok: ok ?? this.ok,
      warn: warn ?? this.warn,
      crit: crit ?? this.crit,
    );
  }

  @override
  NekoPalette lerp(ThemeExtension<NekoPalette>? other, double t) {
    if (other is! NekoPalette) return this;
    return NekoPalette(
      canvas: Color.lerp(canvas, other.canvas, t)!,
      panel: Color.lerp(panel, other.panel, t)!,
      panelSub: Color.lerp(panelSub, other.panelSub, t)!,
      surface: Color.lerp(surface, other.surface, t)!,
      activeBg: Color.lerp(activeBg, other.activeBg, t)!,
      activeInk: Color.lerp(activeInk, other.activeInk, t)!,
      hairline: Color.lerp(hairline, other.hairline, t)!,
      hairlineStrong: Color.lerp(hairlineStrong, other.hairlineStrong, t)!,
      text: Color.lerp(text, other.text, t)!,
      text2: Color.lerp(text2, other.text2, t)!,
      text3: Color.lerp(text3, other.text3, t)!,
      accent: Color.lerp(accent, other.accent, t)!,
      ok: Color.lerp(ok, other.ok, t)!,
      warn: Color.lerp(warn, other.warn, t)!,
      crit: Color.lerp(crit, other.crit, t)!,
    );
  }
}

class NekoTheme {
  /// Reserved strictly for Neko's black `1.69"` IPS display eyes.
  static const Color ipsCyan = Color(0xFF00E5FF);
  static const Color ipsBlack = Color(0xFF090B0E);

  static NekoPalette of(BuildContext context) =>
      Theme.of(context).extension<NekoPalette>() ?? NekoPalette.light;

  static String? _cachedSans;
  static String? _cachedMono;

  static String? get _sansFamily =>
      _cachedSans ??= GoogleFonts.ibmPlexSans().fontFamily;
  static String? get _monoFamily =>
      _cachedMono ??= GoogleFonts.ibmPlexMono().fontFamily;

  static TextStyle mono(
    BuildContext context, {
    double size = 11.5,
    FontWeight weight = FontWeight.w400,
    Color? color,
  }) {
    return TextStyle(
      fontFamily: _monoFamily,
      fontSize: size,
      fontWeight: weight,
      color: color ?? of(context).text,
      fontFeatures: const [FontFeature.tabularFigures()],
    );
  }

  static ThemeData light() => _build(NekoPalette.light, Brightness.light);
  static ThemeData dark() => _build(NekoPalette.dark, Brightness.dark);

  static ThemeData _build(NekoPalette p, Brightness brightness) {
    return ThemeData(
      useMaterial3: true,
      brightness: brightness,
      fontFamily: _sansFamily,
      scaffoldBackgroundColor: p.panel,
      extensions: [p],
      colorScheme: ColorScheme(
        brightness: brightness,
        primary: p.activeBg,
        onPrimary: p.activeInk,
        secondary: p.accent,
        onSecondary: Colors.white,
        error: p.crit,
        onError: Colors.white,
        surface: p.surface,
        onSurface: p.text,
        outline: p.hairlineStrong,
      ),
      dividerColor: p.hairline,
      sliderTheme: SliderThemeData(
        activeTrackColor: p.activeBg,
        inactiveTrackColor: p.hairlineStrong,
        thumbColor: p.activeBg,
        overlayColor: p.activeBg.withValues(alpha: 0.10),
        trackHeight: 2.5,
        thumbShape: const RoundSliderThumbShape(enabledThumbRadius: 6.5),
        overlayShape: const RoundSliderOverlayShape(overlayRadius: 14),
      ),
      switchTheme: SwitchThemeData(
        thumbColor: WidgetStateProperty.resolveWith(
          (s) => s.contains(WidgetState.selected) ? p.activeInk : p.text3,
        ),
        trackColor: WidgetStateProperty.resolveWith(
          (s) => s.contains(WidgetState.selected) ? p.activeBg : p.panelSub,
        ),
        trackOutlineColor: WidgetStateProperty.all(p.hairlineStrong),
        trackOutlineWidth: WidgetStateProperty.all(1),
      ),
      inputDecorationTheme: InputDecorationTheme(
        filled: true,
        fillColor: p.surface,
        isDense: true,
        contentPadding: const EdgeInsets.symmetric(
          horizontal: 12,
          vertical: 10,
        ),
        border: OutlineInputBorder(
          borderRadius: BorderRadius.circular(4),
          borderSide: BorderSide(color: p.hairlineStrong),
        ),
        enabledBorder: OutlineInputBorder(
          borderRadius: BorderRadius.circular(4),
          borderSide: BorderSide(color: p.hairlineStrong),
        ),
        focusedBorder: OutlineInputBorder(
          borderRadius: BorderRadius.circular(4),
          borderSide: BorderSide(color: p.activeBg, width: 1.4),
        ),
      ),
      dialogTheme: DialogThemeData(
        backgroundColor: p.panel,
        surfaceTintColor: Colors.transparent,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(8),
          side: BorderSide(color: p.hairlineStrong),
        ),
      ),
      bottomSheetTheme: BottomSheetThemeData(
        backgroundColor: p.panel,
        surfaceTintColor: Colors.transparent,
        shape: const RoundedRectangleBorder(
          borderRadius: BorderRadius.vertical(top: Radius.circular(12)),
        ),
      ),
      snackBarTheme: SnackBarThemeData(
        backgroundColor: p.activeBg,
        contentTextStyle: TextStyle(
          fontFamily: _sansFamily,
          fontSize: 12.5,
          color: p.activeInk,
        ),
        behavior: SnackBarBehavior.floating,
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(6)),
      ),
    );
  }
}
