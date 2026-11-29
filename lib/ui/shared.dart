import 'package:cached_network_image/cached_network_image.dart';
import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:url_launcher/url_launcher.dart';
import '../core/models.dart';
import 'style.dart';

export 'style.dart';

const muted = Kp.muted;
const accent = Kp.lilac;

void notice(BuildContext context, String message) =>
    ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text(message), behavior: SnackBarBehavior.floating));
Future<void> openLink(BuildContext context, String url) async {
  final uri = Uri.tryParse(url);
  if (uri == null ||
      !['http', 'https'].contains(uri.scheme) ||
      !await launchUrl(uri, mode: LaunchMode.externalApplication)) {
    if (context.mounted) notice(context, 'Не удалось открыть ссылку');
  }
}

class Artwork extends StatelessWidget {
  final String url;
  final String label;
  const Artwork(this.url, {super.key, this.label = 'Keep Pixel'});
  @override
  Widget build(BuildContext context) {
    Widget placeholder() => LayoutBuilder(builder: (context, box) {
          final art = KpArt(label.isEmpty ? 'Keep Pixel' : label);
          if (box.maxWidth >= 100 || label.isEmpty) return art;
          return Stack(fit: StackFit.expand, children: [
            art,
            Center(
                child: Text(label.characters.first.toUpperCase(),
                    style: const TextStyle(
                        fontSize: 16,
                        fontWeight: FontWeight.w800,
                        color: Kp.text)))
          ]);
        });
    final uri = Uri.tryParse(url);
    if (uri == null ||
        !['http', 'https'].contains(uri.scheme) ||
        uri.host.isEmpty ||
        uri.userInfo.isNotEmpty) {
      return placeholder();
    }
    // Kept on disk, so pictures seen once open at once next time.
    return CachedNetworkImage(
        imageUrl: url,
        fit: BoxFit.cover,
        width: double.infinity,
        height: double.infinity,
        fadeInDuration: const Duration(milliseconds: 150),
        errorWidget: (_, __, ___) => placeholder(),
        placeholder: (_, __) => placeholder());
  }
}

/// The game's transparent logo, fitted inside [width]×[height] and aligned to
/// the left. Falls back to the title while it loads or when it is missing.
class GameLogo extends StatelessWidget {
  final Game game;
  final double width, height;
  const GameLogo(this.game,
      {super.key, required this.width, required this.height});
  @override
  Widget build(BuildContext context) {
    Widget title() => Text(game.title,
        maxLines: 2,
        overflow: TextOverflow.ellipsis,
        style: TextStyle(
            fontSize: height > 120 ? 40 : 28,
            fontWeight: FontWeight.w900,
            letterSpacing: -1,
            height: 1.08));
    final uri = Uri.tryParse(game.logo);
    if (uri == null || !['http', 'https'].contains(uri.scheme)) return title();
    return ConstrainedBox(
        constraints: BoxConstraints(maxWidth: width, maxHeight: height),
        child: CachedNetworkImage(
            imageUrl: game.logo,
            fit: BoxFit.contain,
            alignment: Alignment.bottomLeft,
            fadeInDuration: const Duration(milliseconds: 150),
            errorWidget: (_, __, ___) => title(),
            placeholder: (_, __) => SizedBox(height: height)));
  }
}

/// A horizontal strip a mouse can move: the wheel scrolls it sideways and it
/// can be dragged, as on a touch screen.
class HorizontalScroll extends StatefulWidget {
  final Widget Function(ScrollController controller) builder;
  const HorizontalScroll({super.key, required this.builder});
  @override
  State<HorizontalScroll> createState() => _HorizontalScrollState();
}

class _HorizontalScrollState extends State<HorizontalScroll> {
  final controller = ScrollController();
  @override
  void dispose() {
    controller.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Listener(
      onPointerSignal: (event) {
        if (event is! PointerScrollEvent || !controller.hasClients) return;
        final delta = event.scrollDelta.dx != 0
            ? event.scrollDelta.dx
            : event.scrollDelta.dy;
        final pos = controller.position;
        final to = (pos.pixels + delta).clamp(0.0, pos.maxScrollExtent);
        if (to == pos.pixels) return;
        GestureBinding.instance.pointerSignalResolver
            .register(event, (_) => controller.jumpTo(to));
      },
      child: ScrollConfiguration(
          behavior: ScrollConfiguration.of(context).copyWith(dragDevices: {
            PointerDeviceKind.touch,
            PointerDeviceKind.mouse,
            PointerDeviceKind.trackpad,
            PointerDeviceKind.stylus,
          }, scrollbars: false),
          child: widget.builder(controller)));
}

class StatePanel extends StatelessWidget {
  final IconData icon;
  final String title, description;
  final String? action, secondaryAction;
  final VoidCallback? onAction, onSecondaryAction;
  const StatePanel(
      {super.key,
      this.icon = Icons.info_outline_rounded,
      required this.title,
      required this.description,
      this.action,
      this.onAction,
      this.secondaryAction,
      this.onSecondaryAction});
  @override
  Widget build(BuildContext context) => Padding(
      padding: const EdgeInsets.symmetric(vertical: 48, horizontal: 20),
      child: Center(
          child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 460),
              child: Column(mainAxisSize: MainAxisSize.min, children: [
                Icon(icon, size: 48, color: accent),
                const SizedBox(height: 20),
                Text(title,
                    textAlign: TextAlign.center,
                    style: Theme.of(context).textTheme.titleLarge),
                const SizedBox(height: 12),
                Text(description,
                    textAlign: TextAlign.center,
                    style: const TextStyle(color: muted, height: 1.7)),
                if (action != null) ...[
                  const SizedBox(height: 24),
                  FilledButton(onPressed: onAction, child: Text(action!))
                ],
                if (secondaryAction != null) ...[
                  const SizedBox(height: 8),
                  TextButton(
                      onPressed: onSecondaryAction,
                      child: Text(secondaryAction!))
                ]
              ]))));
}

class Tag extends StatelessWidget {
  final String label;
  const Tag(this.label, {super.key});
  @override
  Widget build(BuildContext context) => Container(
      padding: const EdgeInsets.symmetric(horizontal: 11, vertical: 6),
      decoration: BoxDecoration(
          color: Kp.violet.withValues(alpha: .2),
          borderRadius: Kp.r20,
          border: Border.all(color: Kp.violet.withValues(alpha: .55))),
      child: Text(label,
          style: const TextStyle(
              color: accent,
              fontSize: 11,
              letterSpacing: .4,
              fontWeight: FontWeight.w700)));
}
