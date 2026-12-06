/// The player profile: level, play time, achievements, inventory, showcase.
library;

int _int(Object? v) => v is int ? v : (v is num ? v.toInt() : 0);
String _text(Object? v) => v == null ? '' : '$v';
DateTime? _date(Object? v) => v is String ? DateTime.tryParse(v) : null;
List<Map<String, dynamic>> _list(Object? v) => v is List
    ? v.whereType<Map>().map((m) => Map<String, dynamic>.from(m)).toList()
    : const [];

class GameRef {
  final String id, title, img, icon, logo;
  final int playtimeMinutes;
  final DateTime? lastPlayed;
  const GameRef(
      {required this.id,
      required this.title,
      this.img = '',
      this.icon = '',
      this.logo = '',
      this.playtimeMinutes = 0,
      this.lastPlayed});
  factory GameRef.fromJson(Map<String, dynamic> j) => GameRef(
      id: _text(j['id']),
      title: _text(j['title']),
      img: _text(j['img']),
      icon: _text(j['icon']),
      logo: _text(j['logo']),
      playtimeMinutes: _int(j['playtime_minutes']),
      lastPlayed: _date(j['last_played']));
  String get thumb => icon.isNotEmpty ? icon : img;
}

class Achievement {
  final String gameId, gameTitle, key, title, description, icon;
  final bool hidden;
  final DateTime? unlockedAt;

  /// Percent of the game's owners who have it.
  final double rarity;
  const Achievement(
      {this.gameId = '',
      this.gameTitle = '',
      required this.key,
      required this.title,
      this.description = '',
      this.icon = '',
      this.hidden = false,
      this.unlockedAt,
      this.rarity = 0});
  factory Achievement.fromJson(Map<String, dynamic> j, {String gameId = ''}) =>
      Achievement(
          gameId: j['game_id'] == null ? gameId : _text(j['game_id']),
          gameTitle: _text(j['game_title']),
          key: _text(j['key']),
          title: _text(j['title']),
          description: _text(j['description']),
          icon: _text(j['icon']),
          hidden: j['hidden'] == true,
          unlockedAt: _date(j['unlocked_at']),
          rarity: (j['rarity'] as num?)?.toDouble() ?? 0);
  bool get unlocked => unlockedAt != null;

  /// Rare (under 10%) and legendary (under 3%) achievements get a frame.
  String get tier => !unlocked
      ? 'locked'
      : rarity < 3
          ? 'legendary'
          : rarity < 10
              ? 'rare'
              : rarity < 35
                  ? 'uncommon'
                  : 'common';
}

class InventoryItem {
  final String id, name, type, rarity, gameTitle, image;
  final String? gameId;
  final int quantity;
  const InventoryItem(
      {required this.id,
      required this.name,
      this.type = '',
      this.rarity = 'common',
      this.gameId,
      this.gameTitle = '',
      this.image = '',
      this.quantity = 1});
  factory InventoryItem.fromJson(Map<String, dynamic> j) => InventoryItem(
      id: _text(j['id']),
      name: _text(j['name']),
      type: _text(j['type']),
      rarity: j['rarity'] == null ? 'common' : _text(j['rarity']),
      gameId: j['game_id'] == null ? null : _text(j['game_id']),
      gameTitle: _text(j['game_title']),
      image: _text(j['image']),
      quantity: _int(j['quantity']).clamp(1, 1 << 30));
}

class ShowcaseAchievementRef {
  final String gameId, key;
  const ShowcaseAchievementRef(this.gameId, this.key);
  Map<String, dynamic> toJson() => {'game_id': gameId, 'key': key};
}

class PlayerStats {
  final String id;
  final bool self;
  final int xp, level, levelXp, nextLevelXp;
  final String motto, accent;
  final GameRef? favorite;
  final List<GameRef> showcaseGames, recent, library;
  final List<Achievement> showcaseAchievements, achievements;
  final List<InventoryItem> inventory;

  /// Sections the owner hid from others.
  final Set<String> hidden;

  /// Own privacy settings: section → visible to others.
  final Map<String, bool> privacy;
  final int? games, playtimeMinutes, achievementCount, items;
  const PlayerStats({
    required this.id,
    this.self = false,
    this.xp = 0,
    this.level = 1,
    this.levelXp = 0,
    this.nextLevelXp = 100,
    this.motto = '',
    this.accent = '',
    this.favorite,
    this.showcaseGames = const [],
    this.recent = const [],
    this.library = const [],
    this.showcaseAchievements = const [],
    this.achievements = const [],
    this.inventory = const [],
    this.hidden = const {},
    this.privacy = const {},
    this.games,
    this.playtimeMinutes,
    this.achievementCount,
    this.items,
  });
  factory PlayerStats.fromJson(Map<String, dynamic> j) {
    final showcase = Map<String, dynamic>.from(j['showcase'] as Map? ?? {});
    final stats = Map<String, dynamic>.from(j['stats'] as Map? ?? {});
    return PlayerStats(
      id: _text(j['id']),
      self: j['self'] == true,
      xp: _int(j['xp']),
      level: _int(j['level']).clamp(1, 1 << 30),
      levelXp: _int(j['level_xp']),
      nextLevelXp: _int(j['next_level_xp']).clamp(1, 1 << 30),
      motto: _text(showcase['motto']),
      accent: _text(showcase['accent']),
      favorite: showcase['favorite'] is Map
          ? GameRef.fromJson(Map<String, dynamic>.from(showcase['favorite']))
          : null,
      showcaseGames: _list(showcase['games']).map(GameRef.fromJson).toList(),
      showcaseAchievements:
          _list(showcase['achievements']).map(Achievement.fromJson).toList(),
      recent: _list(j['recent']).map(GameRef.fromJson).toList(),
      library: _list(j['library']).map(GameRef.fromJson).toList(),
      achievements: _list(j['achievements']).map(Achievement.fromJson).toList(),
      inventory: _list(j['inventory']).map(InventoryItem.fromJson).toList(),
      hidden: {for (final h in (j['hidden'] as List? ?? const [])) '$h'},
      privacy: {
        for (final e in (j['privacy'] as Map? ?? const {}).entries)
          '${e.key}': e.value == true
      },
      games: stats['games'] as int?,
      playtimeMinutes: stats['playtime_minutes'] as int?,
      achievementCount: stats['achievements'] as int?,
      items: stats['items'] as int?,
    );
  }
  double get levelProgress =>
      nextLevelXp <= 0 ? 0 : (levelXp / nextLevelXp).clamp(0, 1).toDouble();
}

/// "12 ч 30 мин", "45 мин".
String formatPlaytime(int minutes) {
  if (minutes < 60) return '$minutes мин';
  final h = minutes ~/ 60, m = minutes % 60;
  return m == 0 ? '$h ч' : '$h ч $m мин';
}
