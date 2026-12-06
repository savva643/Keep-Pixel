import 'dart:math' as math;
import 'package:flutter/material.dart';
import '../core/api.dart';
import '../core/player_stats.dart';
import 'shared.dart';

/// Colors a player can pick for their profile.
const profileAccents = [
  '#7866EA',
  '#4F57D6',
  '#2AA7E8',
  '#22C58B',
  '#F2C14E',
  '#F28A3C',
  '#F2545B',
  '#E85AAD',
];

Color accentOf(PlayerStats? s) {
  final hex = s?.accent ?? '';
  if (!RegExp(r'^#[0-9a-fA-F]{6}$').hasMatch(hex)) return Kp.violet;
  return Color(int.parse('FF${hex.substring(1)}', radix: 16));
}

Color tierColor(String tier) => switch (tier) {
      'legendary' => const Color(0xFFF2C14E),
      'rare' => const Color(0xFFA99DFF),
      'uncommon' => const Color(0xFF4ADE80),
      'locked' => Kp.line,
      _ => const Color(0xFF8E93AA),
    };

String tierLabel(String tier) => switch (tier) {
      'legendary' => 'Легендарное',
      'rare' => 'Редкое',
      'uncommon' => 'Необычное',
      'locked' => 'Не получено',
      _ => 'Обычное',
    };

Color itemRarityColor(String rarity) => switch (rarity.toLowerCase()) {
      'legendary' || 'легендарный' => const Color(0xFFF2C14E),
      'epic' || 'эпический' => const Color(0xFFE85AAD),
      'rare' || 'редкий' => const Color(0xFF2AA7E8),
      'uncommon' || 'необычный' => const Color(0xFF4ADE80),
      _ => const Color(0xFF8E93AA),
    };

String _ago(DateTime? at) {
  if (at == null) return 'давно';
  final d = DateTime.now().difference(at.toLocal());
  if (d.inMinutes < 2) return 'только что';
  if (d.inHours < 1) return '${d.inMinutes} мин назад';
  if (d.inDays < 1) return '${d.inHours} ч назад';
  if (d.inDays < 30) return '${d.inDays} дн назад';
  return '${at.day.toString().padLeft(2, '0')}.${at.month.toString().padLeft(2, '0')}.${at.year}';
}

/// Everything under the header of a profile: level, stats, showcase and the
/// sections (overview, achievements, inventory, games). The same for your
/// own profile and someone else's; only yours can be edited.
class PlayerProfileBody extends StatefulWidget {
  final PixelApi api;
  final String id;
  const PlayerProfileBody({super.key, required this.api, this.id = 'me'});
  @override
  State<PlayerProfileBody> createState() => _PlayerProfileBodyState();
}

class _PlayerProfileBodyState extends State<PlayerProfileBody> {
  late Future<PlayerStats> stats = widget.api.playerStats(widget.id);
  int tab = 0;

  void reload() => setState(() => stats = widget.api.playerStats(widget.id));

  @override
  Widget build(BuildContext context) => FutureBuilder<PlayerStats>(
      future: stats,
      builder: (context, state) {
        if (state.hasError) {
          return Padding(
              padding: const EdgeInsets.only(top: 20),
              child: StatePanel(
                  icon: Icons.insights_rounded,
                  title: 'Статистика недоступна',
                  description: '${state.error}',
                  action: 'Повторить',
                  onAction: reload));
        }
        final s = state.data;
        return AnimatedSwitcher(
            duration: const Duration(milliseconds: 320),
            switchInCurve: Curves.easeOutCubic,
            child: s == null
                ? const _Skeleton(key: ValueKey('loading'))
                : _content(context, s));
      });

  Widget _content(BuildContext context, PlayerStats s) {
    final color = accentOf(s);
    const tabs = ['Обзор', 'Достижения', 'Инвентарь', 'Игры'];
    return Column(
        key: ValueKey(s.id),
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          const SizedBox(height: 20),
          _LevelCard(
              stats: s,
              color: color,
              onEdit: s.self ? () => _editShowcase(context, s) : null),
          if (s.favorite != null) ...[
            const SizedBox(height: 16),
            _FavoriteGame(game: s.favorite!, color: color),
          ],
          if (s.showcaseGames.isNotEmpty ||
              s.showcaseAchievements.isNotEmpty) ...[
            const SizedBox(height: 24),
            _SectionTitle('Витрина', color: color),
            if (s.showcaseGames.isNotEmpty)
              _GameGrid(games: s.showcaseGames, color: color),
            if (s.showcaseAchievements.isNotEmpty) ...[
              const SizedBox(height: 12),
              Wrap(spacing: 12, runSpacing: 12, children: [
                for (final a in s.showcaseAchievements)
                  _AchievementBadge(achievement: a, size: 88)
              ]),
            ],
          ] else if (s.self) ...[
            const SizedBox(height: 16),
            _EmptyShowcase(
                color: color, onEdit: () => _editShowcase(context, s)),
          ],
          const SizedBox(height: 28),
          HorizontalScroll(
              builder: (c) => SingleChildScrollView(
                  controller: c,
                  scrollDirection: Axis.horizontal,
                  child: Row(children: [
                    for (var i = 0; i < tabs.length; i++)
                      Padding(
                          padding: const EdgeInsets.only(right: 8),
                          child: ChoiceChip(
                              label: Text(tabs[i]),
                              selected: tab == i,
                              selectedColor: color.withValues(alpha: .28),
                              side: BorderSide(
                                  color: tab == i ? color : Kp.line, width: 1),
                              onSelected: (_) => setState(() => tab = i))),
                  ]))),
          const SizedBox(height: 16),
          AnimatedSwitcher(
              duration: const Duration(milliseconds: 260),
              transitionBuilder: (child, animation) => FadeTransition(
                  opacity: animation,
                  child: SlideTransition(
                      position:
                          Tween(begin: const Offset(0, .02), end: Offset.zero)
                              .animate(animation),
                      child: child)),
              child: KeyedSubtree(
                  key: ValueKey(tab),
                  child: switch (tab) {
                    0 => _Overview(stats: s, color: color),
                    1 => _Achievements(stats: s, color: color),
                    2 => _Inventory(stats: s, color: color),
                    _ => _Games(stats: s, color: color),
                  })),
        ]);
  }

  Future<void> _editShowcase(BuildContext context, PlayerStats s) async {
    final saved = await showDialog<bool>(
        context: context,
        builder: (_) => ShowcaseEditor(api: widget.api, stats: s));
    if (saved == true) reload();
  }
}

class _Skeleton extends StatelessWidget {
  const _Skeleton({super.key});
  @override
  Widget build(BuildContext context) => Column(children: [
        const SizedBox(height: 20),
        for (final h in [120.0, 180.0])
          Container(
              height: h,
              margin: const EdgeInsets.only(bottom: 16),
              decoration: BoxDecoration(
                  color: Kp.surface,
                  borderRadius: Kp.r20,
                  border: Border.all(color: Kp.line))),
      ]);
}

class _SectionTitle extends StatelessWidget {
  final String text;
  final Color color;
  const _SectionTitle(this.text, {required this.color});
  @override
  Widget build(BuildContext context) => Padding(
      padding: const EdgeInsets.only(bottom: 12, left: 4),
      child: Row(children: [
        Container(
            width: 4,
            height: 18,
            decoration: BoxDecoration(
                color: color, borderRadius: BorderRadius.circular(2))),
        const SizedBox(width: 10),
        Text(text,
            style: const TextStyle(
                fontSize: 18, fontWeight: FontWeight.w800, letterSpacing: -.3)),
      ]));
}

/// The level ring, XP to the next level, the motto and the four counters.
class _LevelCard extends StatelessWidget {
  final PlayerStats stats;
  final Color color;
  final VoidCallback? onEdit;
  const _LevelCard({required this.stats, required this.color, this.onEdit});
  @override
  Widget build(BuildContext context) {
    final s = stats;
    final counters = [
      (Icons.sports_esports_rounded, s.games, 'игр'),
      (
        Icons.schedule_rounded,
        s.playtimeMinutes == null ? null : (s.playtimeMinutes! / 60).floor(),
        'часов'
      ),
      (Icons.emoji_events_rounded, s.achievementCount, 'достижений'),
      (Icons.inventory_2_rounded, s.items, 'предметов'),
    ];
    return Container(
        padding: const EdgeInsets.all(20),
        decoration: BoxDecoration(
            borderRadius: Kp.r24,
            border: Border.all(color: color.withValues(alpha: .35)),
            gradient: LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: [color.withValues(alpha: .20), Kp.surface])),
        child: LayoutBuilder(builder: (context, box) {
          final compact = box.maxWidth < 620;
          final level = Row(children: [
            _LevelRing(stats: s, color: color),
            const SizedBox(width: 18),
            Expanded(
                child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                  Text('Уровень ${s.level}',
                      style: const TextStyle(
                          fontSize: 22, fontWeight: FontWeight.w800)),
                  const SizedBox(height: 4),
                  Text(
                      '${s.levelXp} / ${s.nextLevelXp} XP · до ${s.level + 1}-го ещё ${s.nextLevelXp - s.levelXp}',
                      style: const TextStyle(color: muted, fontSize: 13)),
                  if (s.motto.isNotEmpty) ...[
                    const SizedBox(height: 10),
                    Text('«${s.motto}»',
                        style: TextStyle(
                            color: Color.lerp(color, Colors.white, .45),
                            fontStyle: FontStyle.italic)),
                  ],
                ])),
            if (onEdit != null && !compact)
              FilledButton.tonalIcon(
                  onPressed: onEdit,
                  icon: const Icon(Icons.auto_awesome_rounded, size: 18),
                  label: const Text('Витрина')),
          ]);
          final grid = Wrap(spacing: 10, runSpacing: 10, children: [
            for (final c in counters)
              SizedBox(
                  width: compact
                      ? (box.maxWidth - 10) / 2
                      : (box.maxWidth - 30) / 4,
                  child: _Counter(
                      icon: c.$1, value: c.$2, label: c.$3, color: color)),
          ]);
          return Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                level,
                if (onEdit != null && compact) ...[
                  const SizedBox(height: 12),
                  FilledButton.tonalIcon(
                      onPressed: onEdit,
                      icon: const Icon(Icons.auto_awesome_rounded, size: 18),
                      label: const Text('Настроить витрину')),
                ],
                const SizedBox(height: 18),
                grid,
              ]);
        }));
  }
}

class _LevelRing extends StatelessWidget {
  final PlayerStats stats;
  final Color color;
  const _LevelRing({required this.stats, required this.color});
  @override
  Widget build(BuildContext context) => TweenAnimationBuilder<double>(
      tween: Tween(begin: 0, end: stats.levelProgress),
      duration: const Duration(milliseconds: 900),
      curve: Curves.easeOutCubic,
      builder: (context, value, _) => SizedBox(
          width: 76,
          height: 76,
          child: CustomPaint(
              painter: _RingPainter(value, color),
              child: Center(
                  child: Text('${stats.level}',
                      style: const TextStyle(
                          fontSize: 26, fontWeight: FontWeight.w900))))));
}

class _RingPainter extends CustomPainter {
  final double value;
  final Color color;
  _RingPainter(this.value, this.color);
  @override
  void paint(Canvas canvas, Size size) {
    final rect = Offset.zero & size;
    final ring = rect.deflate(5);
    canvas.drawCircle(rect.center, size.width / 2 - 10,
        Paint()..color = color.withValues(alpha: .16));
    canvas.drawArc(
        ring,
        0,
        math.pi * 2,
        false,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 6
          ..color = Kp.line);
    canvas.drawArc(
        ring,
        -math.pi / 2,
        math.pi * 2 * value,
        false,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 6
          ..strokeCap = StrokeCap.round
          ..shader = SweepGradient(
                  colors: [color, Color.lerp(color, Colors.white, .5)!, color])
              .createShader(ring));
  }

  @override
  bool shouldRepaint(_RingPainter old) =>
      old.value != value || old.color != color;
}

class _Counter extends StatelessWidget {
  final IconData icon;
  final int? value;
  final String label;
  final Color color;
  const _Counter(
      {required this.icon,
      required this.value,
      required this.label,
      required this.color});
  @override
  Widget build(BuildContext context) => Container(
      padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
      decoration: BoxDecoration(
          color: Kp.bg.withValues(alpha: .55), borderRadius: Kp.r14),
      child: Row(children: [
        Icon(icon, color: color, size: 22),
        const SizedBox(width: 10),
        Expanded(
            child:
                Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          value == null
              ? const Icon(Icons.lock_outline_rounded, size: 18, color: muted)
              : TweenAnimationBuilder<double>(
                  tween: Tween(begin: 0, end: value!.toDouble()),
                  duration: const Duration(milliseconds: 800),
                  curve: Curves.easeOutCubic,
                  builder: (context, v, _) => Text('${v.round()}',
                      style: const TextStyle(
                          fontSize: 20, fontWeight: FontWeight.w800))),
          Text(label,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(color: muted, fontSize: 12)),
        ])),
      ]));
}

class _FavoriteGame extends StatelessWidget {
  final GameRef game;
  final Color color;
  const _FavoriteGame({required this.game, required this.color});
  @override
  Widget build(BuildContext context) => ClipRRect(
      borderRadius: Kp.r24,
      child: SizedBox(
          height: 150,
          child: Stack(fit: StackFit.expand, children: [
            Artwork(game.img, label: game.title),
            DecoratedBox(
                decoration: BoxDecoration(
                    gradient: LinearGradient(colors: [
              Kp.bg.withValues(alpha: .92),
              Kp.bg.withValues(alpha: .25)
            ]))),
            Padding(
                padding: const EdgeInsets.all(22),
                child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    mainAxisAlignment: MainAxisAlignment.center,
                    children: [
                      Row(children: [
                        Icon(Icons.favorite_rounded, color: color, size: 16),
                        const SizedBox(width: 6),
                        const Text('ЛЮБИМАЯ ИГРА',
                            style: TextStyle(
                                color: muted,
                                fontSize: 12,
                                letterSpacing: 1.2,
                                fontWeight: FontWeight.w700)),
                      ]),
                      const SizedBox(height: 8),
                      Text(game.title,
                          style: const TextStyle(
                              fontSize: 24, fontWeight: FontWeight.w800)),
                      if (game.playtimeMinutes > 0)
                        Text(formatPlaytime(game.playtimeMinutes),
                            style: const TextStyle(color: muted)),
                    ])),
          ])));
}

class _EmptyShowcase extends StatelessWidget {
  final Color color;
  final VoidCallback onEdit;
  const _EmptyShowcase({required this.color, required this.onEdit});
  @override
  Widget build(BuildContext context) => InkWell(
      borderRadius: Kp.r20,
      onTap: onEdit,
      child: Container(
          padding: const EdgeInsets.all(20),
          decoration: BoxDecoration(
              borderRadius: Kp.r20,
              border: Border.all(color: color.withValues(alpha: .4))),
          child: Row(children: [
            Icon(Icons.auto_awesome_rounded, color: color),
            const SizedBox(width: 14),
            const Expanded(
                child: Text(
                    'Собери витрину: любимая игра, лучшие достижения, девиз и цвет профиля.',
                    style: TextStyle(color: muted))),
            const Icon(Icons.chevron_right_rounded, color: muted),
          ])));
}

class _GameGrid extends StatelessWidget {
  final List<GameRef> games;
  final Color color;
  const _GameGrid({required this.games, required this.color});
  @override
  Widget build(BuildContext context) => LayoutBuilder(builder: (context, box) {
        final columns = box.maxWidth < 520 ? 2 : 4;
        final width = (box.maxWidth - 12 * (columns - 1)) / columns;
        return Wrap(spacing: 12, runSpacing: 12, children: [
          for (final g in games)
            SizedBox(
                width: width,
                child: _Hover(
                    child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                      ClipRRect(
                          borderRadius: Kp.r14,
                          child: AspectRatio(
                              aspectRatio: 16 / 10,
                              child: Artwork(g.img, label: g.title))),
                      const SizedBox(height: 8),
                      Text(g.title,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: const TextStyle(fontWeight: FontWeight.w700)),
                      Text(
                          g.playtimeMinutes > 0
                              ? formatPlaytime(g.playtimeMinutes)
                              : 'Ещё не запускалась',
                          style: const TextStyle(color: muted, fontSize: 12)),
                    ]))),
        ]);
      });
}

/// Lifts a card a little under the pointer.
class _Hover extends StatefulWidget {
  final Widget child;
  final VoidCallback? onTap;
  const _Hover({required this.child, this.onTap});
  @override
  State<_Hover> createState() => _HoverState();
}

class _HoverState extends State<_Hover> {
  bool hover = false;
  @override
  Widget build(BuildContext context) => MouseRegion(
      cursor:
          widget.onTap == null ? MouseCursor.defer : SystemMouseCursors.click,
      onEnter: (_) => setState(() => hover = true),
      onExit: (_) => setState(() => hover = false),
      child: GestureDetector(
          onTap: widget.onTap,
          child: AnimatedScale(
              scale: hover ? 1.03 : 1,
              duration: Kp.motion,
              child: widget.child)));
}

/// An achievement icon in a frame colored by how rare it is.
class _AchievementBadge extends StatelessWidget {
  final Achievement achievement;
  final double size;
  const _AchievementBadge({required this.achievement, this.size = 64});
  @override
  Widget build(BuildContext context) {
    final a = achievement;
    final color = tierColor(a.tier);
    final glow = a.tier == 'legendary' || a.tier == 'rare';
    return Tooltip(
        message: [
          a.title,
          if (a.description.isNotEmpty) a.description,
          if (a.gameTitle.isNotEmpty) a.gameTitle,
          if (a.unlocked)
            '${tierLabel(a.tier)} · есть у ${a.rarity.toStringAsFixed(a.rarity < 10 ? 1 : 0)}% игроков',
        ].join('\n'),
        child: _Hover(
            onTap: () => showAchievement(context, a),
            child: Container(
                width: size,
                height: size,
                padding: const EdgeInsets.all(3),
                decoration: BoxDecoration(
                    borderRadius: BorderRadius.circular(size * .24),
                    gradient: LinearGradient(colors: [
                      color,
                      Color.lerp(color, Kp.bg, .5)!,
                    ]),
                    boxShadow: glow
                        ? [
                            BoxShadow(
                                color: color.withValues(alpha: .45),
                                blurRadius: 16)
                          ]
                        : null),
                child: ClipRRect(
                    borderRadius: BorderRadius.circular(size * .2),
                    child: ColorFiltered(
                        colorFilter: a.unlocked
                            ? const ColorFilter.mode(
                                Colors.transparent, BlendMode.dst)
                            : const ColorFilter.matrix([
                                .2, .2, .2, 0, 0, //
                                .2, .2, .2, 0, 0, //
                                .2, .2, .2, 0, 0, //
                                0, 0, 0, .7, 0,
                              ]),
                        child: a.icon.isEmpty
                            ? Container(
                                color: Kp.raised,
                                child: Icon(
                                    a.hidden && !a.unlocked
                                        ? Icons.question_mark_rounded
                                        : Icons.emoji_events_rounded,
                                    color: color,
                                    size: size * .45))
                            : Artwork(a.icon, label: a.title))))));
  }
}

Future<void> showAchievement(BuildContext context, Achievement a) =>
    showDialog<void>(
        context: context,
        builder: (context) => AlertDialog(
              content: Column(mainAxisSize: MainAxisSize.min, children: [
                _AchievementBadge(achievement: a, size: 112),
                const SizedBox(height: 16),
                Text(a.title,
                    textAlign: TextAlign.center,
                    style: const TextStyle(
                        fontSize: 20, fontWeight: FontWeight.w800)),
                if (a.description.isNotEmpty) ...[
                  const SizedBox(height: 6),
                  Text(a.description,
                      textAlign: TextAlign.center,
                      style: const TextStyle(color: muted)),
                ],
                const SizedBox(height: 14),
                Wrap(
                    alignment: WrapAlignment.center,
                    spacing: 8,
                    runSpacing: 8,
                    children: [
                      if (a.gameTitle.isNotEmpty) Tag(a.gameTitle),
                      Tag(tierLabel(a.tier)),
                      if (a.unlocked)
                        Tag('${a.rarity.toStringAsFixed(1)}% игроков'),
                      if (a.unlocked) Tag('Получено ${_ago(a.unlockedAt)}'),
                    ]),
              ]),
              actions: [
                TextButton(
                    onPressed: () => Navigator.pop(context),
                    child: const Text('Закрыть'))
              ],
            ));

class _Hidden extends StatelessWidget {
  final String what;
  const _Hidden(this.what);
  @override
  Widget build(BuildContext context) => StatePanel(
      icon: Icons.lock_outline_rounded,
      title: 'Скрыто',
      description: 'Игрок скрыл $what от других.');
}

class _Overview extends StatelessWidget {
  final PlayerStats stats;
  final Color color;
  const _Overview({required this.stats, required this.color});
  @override
  Widget build(BuildContext context) {
    final s = stats;
    if (s.hidden.contains('games') && s.hidden.contains('achievements')) {
      return const _Hidden('активность');
    }
    // Activity: recently played games and fresh achievements, newest first.
    final events = <(DateTime, Widget)>[
      for (final g in s.recent)
        if (g.lastPlayed != null)
          (
            g.lastPlayed!,
            _ActivityRow(
                leading: ClipRRect(
                    borderRadius: Kp.r10,
                    child: SizedBox(
                        width: 48,
                        height: 48,
                        child: Artwork(g.thumb, label: g.title))),
                title: 'Играл в ${g.title}',
                subtitle:
                    '${formatPlaytime(g.playtimeMinutes)} всего · ${_ago(g.lastPlayed)}')
          ),
      for (final a in s.achievements.take(12))
        if (a.unlockedAt != null)
          (
            a.unlockedAt!,
            _ActivityRow(
                leading: _AchievementBadge(achievement: a, size: 48),
                title: 'Получил «${a.title}»',
                subtitle:
                    '${a.gameTitle} · ${tierLabel(a.tier).toLowerCase()} · ${_ago(a.unlockedAt)}')
          ),
    ]..sort((a, b) => b.$1.compareTo(a.$1));
    if (events.isEmpty) {
      return const StatePanel(
          icon: Icons.timeline_rounded,
          title: 'Пока тихо',
          description:
              'Здесь появятся сыгранные игры и полученные достижения.');
    }
    return KpPanel(
        padding: const EdgeInsets.symmetric(vertical: 6, horizontal: 14),
        child: Column(children: [
          for (var i = 0; i < events.length && i < 16; i++) ...[
            if (i > 0) const Divider(height: 1, color: Kp.line),
            events[i].$2,
          ]
        ]));
  }
}

class _ActivityRow extends StatelessWidget {
  final Widget leading;
  final String title, subtitle;
  const _ActivityRow(
      {required this.leading, required this.title, required this.subtitle});
  @override
  Widget build(BuildContext context) => Padding(
      padding: const EdgeInsets.symmetric(vertical: 10),
      child: Row(children: [
        leading,
        const SizedBox(width: 14),
        Expanded(
            child:
                Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text(title,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontWeight: FontWeight.w700)),
          Text(subtitle,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(color: muted, fontSize: 12)),
        ])),
      ]));
}

class _Achievements extends StatefulWidget {
  final PlayerStats stats;
  final Color color;
  const _Achievements({required this.stats, required this.color});
  @override
  State<_Achievements> createState() => _AchievementsState();
}

class _AchievementsState extends State<_Achievements> {
  String? game;
  @override
  Widget build(BuildContext context) {
    final s = widget.stats;
    if (s.hidden.contains('achievements')) return const _Hidden('достижения');
    if (s.achievements.isEmpty) {
      return const StatePanel(
          icon: Icons.emoji_events_outlined,
          title: 'Достижений пока нет',
          description:
              'Их выдают игры с Keep Pixel SDK. Редкие получают золотую и лиловую рамку.');
    }
    final games = {for (final a in s.achievements) a.gameId: a.gameTitle};
    final list =
        s.achievements.where((a) => game == null || a.gameId == game).toList();
    final rarest = [...s.achievements]
      ..sort((a, b) => a.rarity.compareTo(b.rarity));
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
      if (rarest.isNotEmpty)
        KpPanel(
            child: Row(children: [
          _AchievementBadge(achievement: rarest.first, size: 56),
          const SizedBox(width: 14),
          Expanded(
              child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                const Text('САМОЕ РЕДКОЕ',
                    style: TextStyle(
                        color: muted,
                        fontSize: 11,
                        letterSpacing: 1.2,
                        fontWeight: FontWeight.w700)),
                Text(rarest.first.title,
                    style: const TextStyle(fontWeight: FontWeight.w800)),
                Text(
                    '${rarest.first.gameTitle} · есть у ${rarest.first.rarity.toStringAsFixed(1)}% игроков',
                    style: const TextStyle(color: muted, fontSize: 12)),
              ])),
        ])),
      const SizedBox(height: 12),
      if (games.length > 1)
        HorizontalScroll(
            builder: (c) => SingleChildScrollView(
                controller: c,
                scrollDirection: Axis.horizontal,
                child: Row(children: [
                  Padding(
                      padding: const EdgeInsets.only(right: 8),
                      child: FilterChip(
                          label: const Text('Все игры'),
                          selected: game == null,
                          onSelected: (_) => setState(() => game = null))),
                  for (final e in games.entries)
                    Padding(
                        padding: const EdgeInsets.only(right: 8),
                        child: FilterChip(
                            label: Text(e.value),
                            selected: game == e.key,
                            onSelected: (_) => setState(() => game = e.key))),
                ]))),
      const SizedBox(height: 12),
      Wrap(spacing: 12, runSpacing: 12, children: [
        for (final a in list) _AchievementBadge(achievement: a, size: 72)
      ]),
    ]);
  }
}

class _Inventory extends StatefulWidget {
  final PlayerStats stats;
  final Color color;
  const _Inventory({required this.stats, required this.color});
  @override
  State<_Inventory> createState() => _InventoryState();
}

class _InventoryState extends State<_Inventory> {
  String query = '';
  @override
  Widget build(BuildContext context) {
    final s = widget.stats;
    if (s.hidden.contains('inventory')) return const _Hidden('инвентарь');
    if (s.inventory.isEmpty) {
      return const StatePanel(
          icon: Icons.inventory_2_outlined,
          title: 'Инвентарь пуст',
          description: 'Предметы из игр появятся здесь.');
    }
    final q = query.toLowerCase();
    final list = s.inventory
        .where((i) =>
            q.isEmpty ||
            i.name.toLowerCase().contains(q) ||
            i.gameTitle.toLowerCase().contains(q))
        .toList();
    return Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
      TextField(
          decoration: const InputDecoration(
              prefixIcon: Icon(Icons.search_rounded),
              hintText: 'Найти предмет или игру'),
          onChanged: (v) => setState(() => query = v)),
      const SizedBox(height: 14),
      LayoutBuilder(builder: (context, box) {
        final columns = math.max(2, (box.maxWidth / 150).floor());
        final width = (box.maxWidth - 12 * (columns - 1)) / columns;
        return Wrap(spacing: 12, runSpacing: 12, children: [
          for (final item in list)
            SizedBox(
                width: width,
                child: _Hover(
                    onTap: () => _showItem(context, item),
                    child: _ItemCard(item: item))),
        ]);
      }),
    ]);
  }

  void _showItem(BuildContext context, InventoryItem item) => showDialog<void>(
      context: context,
      builder: (context) => AlertDialog(
            content: Column(mainAxisSize: MainAxisSize.min, children: [
              SizedBox(width: 180, child: _ItemCard(item: item)),
              const SizedBox(height: 14),
              Wrap(spacing: 8, runSpacing: 8, children: [
                Tag(item.rarity),
                if (item.type.isNotEmpty) Tag(item.type),
                if (item.gameTitle.isNotEmpty) Tag(item.gameTitle),
                if (item.quantity > 1) Tag('×${item.quantity}'),
              ]),
            ]),
            actions: [
              TextButton(
                  onPressed: () => Navigator.pop(context),
                  child: const Text('Закрыть'))
            ],
          ));
}

class _ItemCard extends StatelessWidget {
  final InventoryItem item;
  const _ItemCard({required this.item});
  @override
  Widget build(BuildContext context) {
    final color = itemRarityColor(item.rarity);
    return Container(
        decoration: BoxDecoration(
            borderRadius: Kp.r14,
            border: Border.all(color: color.withValues(alpha: .6)),
            gradient: LinearGradient(
                begin: Alignment.bottomCenter,
                end: Alignment.topCenter,
                colors: [color.withValues(alpha: .25), Kp.surface])),
        padding: const EdgeInsets.all(10),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          AspectRatio(
              aspectRatio: 1,
              child: Stack(fit: StackFit.expand, children: [
                item.image.isEmpty
                    ? Icon(Icons.diamond_rounded, color: color, size: 48)
                    : ClipRRect(
                        borderRadius: Kp.r10,
                        child: Artwork(item.image, label: item.name)),
                if (item.quantity > 1)
                  Positioned(
                      right: 4,
                      top: 4,
                      child: Container(
                          padding: const EdgeInsets.symmetric(
                              horizontal: 7, vertical: 2),
                          decoration: BoxDecoration(
                              color: Kp.bg.withValues(alpha: .8),
                              borderRadius: Kp.r10),
                          child: Text('×${item.quantity}',
                              style: const TextStyle(
                                  fontSize: 12, fontWeight: FontWeight.w700)))),
              ])),
          const SizedBox(height: 8),
          Text(item.name,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontWeight: FontWeight.w700)),
          Text(item.gameTitle.isEmpty ? item.rarity : item.gameTitle,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: TextStyle(color: color, fontSize: 12)),
        ]));
  }
}

class _Games extends StatelessWidget {
  final PlayerStats stats;
  final Color color;
  const _Games({required this.stats, required this.color});
  @override
  Widget build(BuildContext context) {
    final s = stats;
    if (s.hidden.contains('games')) return const _Hidden('игры');
    if (s.library.isEmpty) {
      return const StatePanel(
          icon: Icons.sports_esports_outlined,
          title: 'Библиотека пуста',
          description: 'Игры появятся после добавления из магазина.');
    }
    final games = [...s.library]
      ..sort((a, b) => b.playtimeMinutes.compareTo(a.playtimeMinutes));
    final top = math.max(1, games.first.playtimeMinutes);
    return KpPanel(
        padding: const EdgeInsets.symmetric(vertical: 6, horizontal: 14),
        child: Column(children: [
          for (var i = 0; i < games.length; i++) ...[
            if (i > 0) const Divider(height: 1, color: Kp.line),
            Padding(
                padding: const EdgeInsets.symmetric(vertical: 10),
                child: Row(children: [
                  ClipRRect(
                      borderRadius: Kp.r10,
                      child: SizedBox(
                          width: 48,
                          height: 48,
                          child:
                              Artwork(games[i].thumb, label: games[i].title))),
                  const SizedBox(width: 14),
                  Expanded(
                      child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                        Text(games[i].title,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style:
                                const TextStyle(fontWeight: FontWeight.w700)),
                        const SizedBox(height: 6),
                        ClipRRect(
                            borderRadius: BorderRadius.circular(3),
                            child: TweenAnimationBuilder<double>(
                                tween: Tween(
                                    begin: 0,
                                    end: games[i].playtimeMinutes / top),
                                duration: const Duration(milliseconds: 700),
                                curve: Curves.easeOutCubic,
                                builder: (context, v, _) =>
                                    LinearProgressIndicator(
                                        value: v,
                                        minHeight: 5,
                                        color: color,
                                        backgroundColor: Kp.line))),
                      ])),
                  const SizedBox(width: 14),
                  SizedBox(
                      width: 92,
                      child: Text(
                          games[i].playtimeMinutes == 0
                              ? '—'
                              : formatPlaytime(games[i].playtimeMinutes),
                          textAlign: TextAlign.right,
                          style: const TextStyle(color: muted))),
                ])),
          ]
        ]));
  }
}

/// Edits your showcase: motto, color, favorite game, up to four games and six
/// achievements, and which sections others may see.
class ShowcaseEditor extends StatefulWidget {
  final PixelApi api;
  final PlayerStats stats;
  const ShowcaseEditor({super.key, required this.api, required this.stats});
  @override
  State<ShowcaseEditor> createState() => _ShowcaseEditorState();
}

class _ShowcaseEditorState extends State<ShowcaseEditor> {
  late final motto = TextEditingController(text: widget.stats.motto);
  late String accent = widget.stats.accent;
  late String favorite = widget.stats.favorite?.id ?? '';
  late final games = {for (final g in widget.stats.showcaseGames) g.id};
  late final achievements = {
    for (final a in widget.stats.showcaseAchievements) '${a.gameId}/${a.key}'
  };
  late final privacy = {
    'games': widget.stats.privacy['games'] ?? true,
    'achievements': widget.stats.privacy['achievements'] ?? true,
    'inventory': widget.stats.privacy['inventory'] ?? true,
  };
  bool saving = false;
  String? error;

  @override
  void dispose() {
    motto.dispose();
    super.dispose();
  }

  Future<void> save() async {
    setState(() {
      saving = true;
      error = null;
    });
    try {
      await widget.api.saveShowcase({
        'motto': motto.text.trim(),
        'accent': accent,
        'favorite': favorite,
        'games': games.toList(),
        'achievements': [
          for (final a in achievements)
            {
              'game_id': a.substring(0, a.indexOf('/')),
              'key': a.substring(a.indexOf('/') + 1)
            }
        ],
        'privacy': privacy,
      });
      if (mounted) Navigator.pop(context, true);
    } catch (e) {
      if (mounted) {
        setState(() {
          saving = false;
          error = '$e';
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.stats;
    const label = TextStyle(fontWeight: FontWeight.w800);
    return AlertDialog(
        title: const Text('Витрина профиля'),
        content: SizedBox(
            width: 560,
            child: SingleChildScrollView(
                child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                  TextField(
                      controller: motto,
                      maxLength: 80,
                      decoration: const InputDecoration(
                          labelText: 'Девиз',
                          hintText: 'Пара слов под уровнем')),
                  const SizedBox(height: 8),
                  const Text('Цвет профиля', style: label),
                  const SizedBox(height: 10),
                  Wrap(spacing: 10, runSpacing: 10, children: [
                    for (final hex in profileAccents)
                      InkWell(
                          customBorder: const CircleBorder(),
                          onTap: () => setState(() => accent = hex),
                          child: AnimatedContainer(
                              duration: Kp.motion,
                              width: 34,
                              height: 34,
                              decoration: BoxDecoration(
                                  shape: BoxShape.circle,
                                  color: Color(int.parse(
                                      'FF${hex.substring(1)}',
                                      radix: 16)),
                                  border: Border.all(
                                      color: accent.toUpperCase() == hex
                                          ? Colors.white
                                          : Colors.transparent,
                                      width: 3)))),
                  ]),
                  const SizedBox(height: 20),
                  const Text('Любимая игра', style: label),
                  const SizedBox(height: 8),
                  DropdownButtonFormField<String>(
                      initialValue: s.library.any((g) => g.id == favorite)
                          ? favorite
                          : '',
                      isExpanded: true,
                      items: [
                        const DropdownMenuItem(value: '', child: Text('Нет')),
                        for (final g in s.library)
                          DropdownMenuItem(
                              value: g.id,
                              child: Text(g.title,
                                  overflow: TextOverflow.ellipsis)),
                      ],
                      onChanged: (v) => setState(() => favorite = v ?? '')),
                  const SizedBox(height: 20),
                  Text('Игры на витрине (${games.length}/4)', style: label),
                  const SizedBox(height: 8),
                  if (s.library.isEmpty)
                    const Text('Библиотека пуста',
                        style: TextStyle(color: muted)),
                  Wrap(spacing: 8, runSpacing: 8, children: [
                    for (final g in s.library)
                      FilterChip(
                          label: Text(g.title),
                          selected: games.contains(g.id),
                          onSelected: (on) => setState(() {
                                if (!on) {
                                  games.remove(g.id);
                                } else if (games.length < 4) {
                                  games.add(g.id);
                                }
                              })),
                  ]),
                  const SizedBox(height: 20),
                  Text('Достижения на витрине (${achievements.length}/6)',
                      style: label),
                  const SizedBox(height: 8),
                  if (s.achievements.isEmpty)
                    const Text('Пока нет полученных достижений',
                        style: TextStyle(color: muted)),
                  Wrap(spacing: 8, runSpacing: 8, children: [
                    for (final a in s.achievements)
                      FilterChip(
                          avatar: Icon(Icons.emoji_events_rounded,
                              size: 16, color: tierColor(a.tier)),
                          label: Text(a.title),
                          selected:
                              achievements.contains('${a.gameId}/${a.key}'),
                          onSelected: (on) => setState(() {
                                final k = '${a.gameId}/${a.key}';
                                if (!on) {
                                  achievements.remove(k);
                                } else if (achievements.length < 6) {
                                  achievements.add(k);
                                }
                              })),
                  ]),
                  const SizedBox(height: 20),
                  const Text('Кто видит', style: label),
                  for (final e in const [
                    ('games', 'Игры и игровое время'),
                    ('achievements', 'Достижения'),
                    ('inventory', 'Инвентарь'),
                  ])
                    SwitchListTile(
                        contentPadding: EdgeInsets.zero,
                        title: Text(e.$2),
                        subtitle:
                            Text(privacy[e.$1]! ? 'Видно всем' : 'Только тебе'),
                        value: privacy[e.$1]!,
                        onChanged: (v) => setState(() => privacy[e.$1] = v)),
                  if (error != null)
                    Text(error!, style: const TextStyle(color: Kp.error)),
                ]))),
        actions: [
          TextButton(
              onPressed: saving ? null : () => Navigator.pop(context, false),
              child: const Text('Отмена')),
          FilledButton(
              onPressed: saving ? null : save,
              child: saving
                  ? const SizedBox(
                      width: 18,
                      height: 18,
                      child: CircularProgressIndicator(strokeWidth: 2))
                  : const Text('Сохранить')),
        ]);
  }
}
