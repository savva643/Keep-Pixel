/// Number for the native overlay and the game SDK, whose protocol uses numeric
/// ids. Numeric catalog ids stay as they are; UUIDs get a stable hash.
int gameKey(String id) {
  final numeric = int.tryParse(id);
  if (numeric != null) return numeric;
  var hash = 0x811c9dc5;
  for (final unit in id.codeUnits) {
    hash = ((hash ^ unit) * 0x01000193) & 0x7fffffff;
  }
  return hash == 0 ? 1 : hash;
}

class Game {
  final String id;
  final String title, description, genre, version, cover, banner, company;
  final double price;
  final List<String> platforms;
  final Map<String, dynamic> metadata;
  final bool owned;
  final Map<String, dynamic> details;
  const Game(
      {required this.id,
      required this.title,
      this.description = '',
      this.genre = '',
      this.version = '',
      this.cover = '',
      this.banner = '',
      this.company = '',
      this.price = 0,
      this.platforms = const [],
      this.metadata = const {},
      this.owned = false,
      this.details = const {}});
  factory Game.fromJson(Map<String, dynamic> j) => Game(
        details: j,
        id: '${j['id']}',
        title: '${j['title'] ?? j['game'] ?? ''}',
        description: '${j['description'] ?? j['opica'] ?? ''}',
        genre: '${j['genre'] ?? ''}',
        version: '${j['version'] ?? ''}',
        cover: '${j['img'] ?? ''}',
        banner: '${j['imggame'] ?? j['img'] ?? ''}',
        company: '${j['company'] ?? ''}',
        price: _price(j['price']),
        platforms: (j['platforms'] as List? ??
                (j['metadata'] is Map
                    ? j['metadata']['platforms'] as List?
                    : null) ??
                [])
            .map((x) => '$x')
            .toList(),
        metadata: Map<String, dynamic>.from(j['metadata'] as Map? ?? {}),
        owned:
            j['typeuser'] == true || j['typeUser'] == 1 || j['owned'] == true,
      );
  static double _price(dynamic value) {
    final parsed = double.tryParse('$value');
    return parsed != null && parsed.isFinite && parsed >= 0 ? parsed : -1;
  }

  bool get released => (metadata['release_status'] ?? 'released') == 'released';

  /// Early access: playable, but the developer marks it as a beta.
  bool get beta => metadata['early_access'] == true;

  /// Transparent logo drawn over the hero instead of the title text.
  String get logo => _text(metadata['logo']);

  /// Square icon for lists, the tray and the overlay; the cover if none.
  String get icon =>
      _text(metadata['icon']).isNotEmpty ? _text(metadata['icon']) : cover;

  /// The studio's picture next to the developer's name.
  String get studioAvatar => _text(metadata['studio_avatar']);
  static String _text(Object? v) => v is String ? v.trim() : '';

  // The beta badge sits next to the price, so the label stays plain.
  String get priceLabel => !released
      ? 'В разработке'
      : price < 0
          ? 'Цена пока не указана'
          : price == 0
              ? 'Бесплатно'
              : '${price.toStringAsFixed(price == price.roundToDouble() ? 0 : 2)} ₽';
}

class PixelProfile {
  final String id, login, username;
  final Map<String, String> fields, account;
  final Map<String, dynamic> overrides;
  const PixelProfile(
      {required this.id,
      required this.login,
      required this.username,
      required this.fields,
      required this.account,
      required this.overrides});
  factory PixelProfile.fromJson(Map<String, dynamic> j) => PixelProfile(
        id: '${j['global_id']}',
        login: '${j['login'] ?? ''}',
        username: '${j['username'] ?? ''}',
        fields: {for (final k in presentationFields) k: '${j[k] ?? ''}'},
        account: {
          for (final k in presentationFields)
            k: '${(j['account'] as Map? ?? {})[k] ?? ''}'
        },
        overrides: Map<String, dynamic>.from(j['overrides'] as Map? ?? {}),
      );
  static const presentationFields = ['display_name', 'avatar', 'banner', 'bio'];
  String get name =>
      fields['display_name']!.isEmpty ? 'Игрок' : fields['display_name']!;
  bool get customized => overrides.isNotEmpty;
}

String? _gameId(dynamic value) {
  final id = '${value ?? ''}';
  return id.isEmpty || id == '0' ? null : id;
}

class PixelFriend {
  final String? gameId;

  /// An open lobby the friend hosts, and its game (Keep Pixel Net).
  final String? lobbyId, lobbyGameId;
  final String gameTitle;
  final String id,
      relationId,
      name,
      username,
      avatar,
      status,
      direction,
      relationship;
  const PixelFriend(
      {required this.id,
      this.gameId,
      this.gameTitle = '',
      this.lobbyId,
      this.lobbyGameId,
      this.relationId = '',
      this.name = 'Игрок',
      this.username = '',
      this.avatar = '',
      this.status = 'unknown',
      this.direction = '',
      this.relationship = 'none'});
  factory PixelFriend.fromJson(Map<String, dynamic> j) => PixelFriend(
        id: '${j['global_id'] ?? j['friend_id'] ?? ''}',
        gameId: _gameId(j['game_id']),
        gameTitle: '${j['game_title'] ?? ''}',
        lobbyId: j['lobby_id'] is String ? j['lobby_id'] as String : null,
        lobbyGameId:
            j['lobby_game_id'] == null ? null : '${j['lobby_game_id']}',
        relationId: '${j['relation_id'] ?? j['id'] ?? ''}',
        name: '${j['name'] ?? 'Игрок'}',
        username: '${j['username'] ?? ''}',
        avatar: '${j['avatar'] ?? ''}',
        status: '${j['presence'] ?? 'unknown'}',
        direction: '${j['direction'] ?? ''}',
        relationship: '${j['relationship'] ?? j['status'] ?? 'none'}',
      );
  String get statusLabel => switch (status) {
        'online' => 'В сети',
        'in_game' => gameTitle.isEmpty ? 'В игре' : 'Играет в $gameTitle',
        'away' => 'Отошёл',
        'offline' => 'Не в сети',
        _ => 'Статус недоступен'
      };
}
