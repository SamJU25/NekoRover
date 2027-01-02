import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'neko_theme.dart';

/// Quiet sentence-case section label (zero uppercase-tracked AI slop).
class NekoSectionHeader extends StatelessWidget {
  const NekoSectionHeader({
    super.key,
    required this.title,
    this.trailing,
  });

  final String title;
  final Widget? trailing;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Padding(
      padding: const EdgeInsets.only(bottom: 8),
      child: Row(
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        children: [
          Text(
            title,
            style: TextStyle(
              fontSize: 12.5,
              fontWeight: FontWeight.w500,
              color: p.text2,
            ),
          ),
          ?trailing,
        ],
      ),
    );
  }
}

/// Crisp `6 px` architectural panel with `1 px` hairline border (matches website).
class NekoPanel extends StatelessWidget {
  const NekoPanel({
    super.key,
    required this.child,
    this.padding = const EdgeInsets.all(12),
  });

  final Widget child;
  final EdgeInsetsGeometry padding;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Container(
      decoration: BoxDecoration(
        color: p.surface,
        borderRadius: BorderRadius.circular(6),
        border: Border.all(color: p.hairlineStrong, width: 1),
      ),
      padding: padding,
      child: child,
    );
  }
}

enum NekoButtonVariant { primary, secondary, danger }

/// Architectural `4 px` button matching website `.hdr-link` & active buttons.
class NekoButton extends StatelessWidget {
  const NekoButton({
    super.key,
    required this.label,
    this.icon,
    this.onTap,
    this.variant = NekoButtonVariant.secondary,
    this.height = 38,
    this.expand = false,
  });

  final String label;
  final IconData? icon;
  final VoidCallback? onTap;
  final NekoButtonVariant variant;
  final double height;
  final bool expand;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    final disabled = onTap == null;

    final Color bg;
    final Color fg;
    final Color border;
    switch (variant) {
      case NekoButtonVariant.primary:
        bg = disabled ? p.panelSub : p.activeBg;
        fg = disabled ? p.text3 : p.activeInk;
        border = disabled ? p.hairline : p.activeBg;
        break;
      case NekoButtonVariant.danger:
        bg = disabled ? p.panelSub : p.crit;
        fg = disabled ? p.text3 : Colors.white;
        border = disabled ? p.hairline : p.crit;
        break;
      case NekoButtonVariant.secondary:
        bg = disabled ? p.panelSub : p.surface;
        fg = disabled ? p.text3 : p.text;
        border = p.hairlineStrong;
        break;
    }

    final content = Row(
      mainAxisSize: expand ? MainAxisSize.max : MainAxisSize.min,
      mainAxisAlignment: MainAxisAlignment.center,
      children: [
        if (icon != null) ...[
          Icon(icon, size: 15, color: fg),
          const SizedBox(width: 6),
        ],
        Text(
          label,
          style: TextStyle(
            fontSize: 12.5,
            fontWeight: FontWeight.w500,
            color: fg,
          ),
          overflow: TextOverflow.ellipsis,
        ),
      ],
    );

    return Material(
      color: bg,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(4),
        side: BorderSide(color: border, width: 1),
      ),
      child: InkWell(
        onTap: onTap == null
            ? null
            : () {
                HapticFeedback.selectionClick();
                onTap!();
              },
        borderRadius: BorderRadius.circular(4),
        child: SizedBox(
          height: height,
          width: expand ? double.infinity : null,
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 12),
            child: content,
          ),
        ),
      ),
    );
  }
}

/// Exact website segmented switch (`.mode-switch` from `simulator.html`).
/// Accepts nullable [selected] so unrepresented states allow tapping any item.
class NekoSegmented<T> extends StatelessWidget {
  const NekoSegmented({
    super.key,
    required this.items,
    required this.selected,
    required this.onChanged,
  });

  final List<(T, String)> items;
  final T? selected;
  final ValueChanged<T> onChanged;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Container(
      padding: const EdgeInsets.all(3),
      decoration: BoxDecoration(
        color: p.panelSub,
        borderRadius: BorderRadius.circular(5),
        border: Border.all(color: p.hairline, width: 1),
      ),
      child: Row(
        children: [
          for (final (value, label) in items)
            Expanded(
              child: GestureDetector(
                behavior: HitTestBehavior.opaque,
                onTap: () {
                  if (value != selected) {
                    HapticFeedback.selectionClick();
                    onChanged(value);
                  }
                },
                child: AnimatedContainer(
                  duration: const Duration(milliseconds: 140),
                  curve: Curves.easeOutCubic,
                  height: 30,
                  alignment: Alignment.center,
                  decoration: BoxDecoration(
                    color: value == selected ? p.activeBg : Colors.transparent,
                    borderRadius: BorderRadius.circular(3.5),
                  ),
                  child: Text(
                    label,
                    style: TextStyle(
                      fontSize: 12,
                      fontWeight: FontWeight.w500,
                      color: value == selected ? p.activeInk : p.text2,
                    ),
                    overflow: TextOverflow.ellipsis,
                  ),
                ),
              ),
            ),
        ],
      ),
    );
  }
}

/// Tactile `4 px` architectural keycap button for expression/command grids.
class NekoKey extends StatelessWidget {
  const NekoKey({
    super.key,
    required this.label,
    required this.onTap,
    this.active = false,
  });

  final String label;
  final VoidCallback onTap;
  final bool active;

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Material(
      color: active ? p.activeBg : p.surface,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(4),
        side: BorderSide(
          color: active ? p.activeBg : p.hairlineStrong,
          width: 1,
        ),
      ),
      child: InkWell(
        onTap: () {
          HapticFeedback.selectionClick();
          onTap();
        },
        borderRadius: BorderRadius.circular(4),
        child: Center(
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 4),
            child: Text(
              label,
              style: TextStyle(
                fontSize: 12,
                fontWeight: active ? FontWeight.w600 : FontWeight.w500,
                color: active ? p.activeInk : p.text,
              ),
              overflow: TextOverflow.ellipsis,
            ),
          ),
        ),
      ),
    );
  }
}

/// Quiet architectural bottom navigation bar (no Material 3 pill bloat).
class NekoBottomBar extends StatelessWidget {
  const NekoBottomBar({
    super.key,
    required this.selectedIndex,
    required this.onSelected,
  });

  final int selectedIndex;
  final ValueChanged<int> onSelected;

  static const _tabs = <(IconData, String)>[
    (Icons.control_camera_rounded, 'Drive'),
    (Icons.face_outlined, 'Pet'),
    (Icons.tune_rounded, 'System'),
  ];

  @override
  Widget build(BuildContext context) {
    final p = NekoTheme.of(context);
    return Material(
      color: p.panel,
      child: DecoratedBox(
        decoration: BoxDecoration(
          border: Border(top: BorderSide(color: p.hairlineStrong, width: 1)),
        ),
        child: SafeArea(
          top: false,
          child: SizedBox(
            height: 54,
            child: Row(
              children: [
                for (var i = 0; i < _tabs.length; i++)
                  Expanded(
                    child: InkWell(
                      onTap: () {
                        HapticFeedback.selectionClick();
                        onSelected(i);
                      },
                      child: Column(
                        mainAxisAlignment: MainAxisAlignment.center,
                        children: [
                          Container(
                            width: 24,
                            height: 2,
                            margin: const EdgeInsets.only(bottom: 6),
                            color: selectedIndex == i
                                ? p.activeBg
                                : Colors.transparent,
                          ),
                          Row(
                            mainAxisSize: MainAxisSize.min,
                            children: [
                              Icon(
                                _tabs[i].$1,
                                size: 16,
                                color: selectedIndex == i ? p.text : p.text3,
                              ),
                              const SizedBox(width: 6),
                              Text(
                                _tabs[i].$2,
                                style: TextStyle(
                                  fontSize: 12.5,
                                  fontWeight: selectedIndex == i
                                      ? FontWeight.w600
                                      : FontWeight.w400,
                                  color: selectedIndex == i ? p.text : p.text3,
                                ),
                              ),
                            ],
                          ),
                        ],
                      ),
                    ),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}
