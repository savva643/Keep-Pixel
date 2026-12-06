import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

/// The overlay over running games.
///
/// The Windows runner loads keep_pixel_overlay.dll into the game, which draws
/// the panel inside the game's own frames (DirectX 11/12) on Shift+Tab. Games
/// it cannot hook fall back to the launcher window shown above the game.
class GameOverlayController extends ChangeNotifier {
  static const channel = MethodChannel('keep_pixel/game_overlay');
  final Map<int, String> games = {};

  /// Games with the in-game overlay attached.
  final Set<int> attached = {};

  /// Games whose in-game panel is open right now.
  final Set<int> open = {};
  bool visible = false;
  int? gameId;
  String? error;
  bool get supported =>
      !kIsWeb && defaultTargetPlatform == TargetPlatform.windows;

  GameOverlayController() {
    if (supported) {
      channel.setMethodCallHandler((call) async {
        if (call.method == 'hotkeyError') {
          error =
              'Shift+Tab занят другой программой. Панель можно открыть из игры через SDK.';
          notifyListeners();
        }
        if (call.method == 'native') {
          final args = Map<Object?, Object?>.from(call.arguments as Map);
          final id = args['game_id'] as int?;
          if (id == null) return;
          switch (args['event']) {
            case 'attached':
              attached.add(id);
            case 'opened':
              open.add(id);
            case 'closed':
              open.remove(id);
          }
          notifyListeners();
        }
        if (call.method == 'changed') {
          final args = Map<Object?, Object?>.from(call.arguments as Map);
          visible = args['visible'] == true;
          gameId = args['game_id'] as int?;
          notifyListeners();
        }
      });
    }
  }

  /// [inject]: false for games that opt out of the in-game overlay.
  Future<void> register(int id, String title, int pid,
      {bool inject = true}) async {
    games[id] = title;
    if (!supported) return;
    try {
      await channel.invokeMethod<void>(
          'register', {'game_id': id, 'pid': pid, 'inject': inject});
      error = null;
    } on PlatformException catch (e) {
      error = e.message ?? 'Shift+Tab недоступен';
    } on MissingPluginException {
      error = 'Обновите Windows-клиент для игрового меню';
    }
    notifyListeners();
  }

  Future<void> request(int id, bool show) async {
    if (!supported || !games.containsKey(id)) {
      throw PlatformException(
          code: 'overlay_unavailable',
          message: 'Панель доступна для запущенной игры в Windows');
    }
    await channel
        .invokeMethod<void>('setVisible', {'game_id': id, 'visible': show});
  }

  /// What the in-game panel shows; see [OverlayState].
  Future<void> pushState(int id, String text) async {
    if (!supported || !games.containsKey(id)) return;
    try {
      await channel.invokeMethod<void>('state', {'game_id': id, 'text': text});
    } on PlatformException catch (_) {
    } on MissingPluginException catch (_) {}
  }

  Future<void> close() async {
    if (gameId != null && supported) {
      await channel.invokeMethod<void>(
          'setVisible', {'game_id': gameId, 'visible': false});
    }
  }

  Future<void> unregister(int id) async {
    games.remove(id);
    attached.remove(id);
    open.remove(id);
    if (supported) {
      try {
        await channel.invokeMethod<void>('unregister', {'game_id': id});
      } on PlatformException catch (_) {
        // The game may exit while the native window is already closing.
      } on MissingPluginException catch (_) {}
    }
    if (gameId == id) {
      visible = false;
      gameId = null;
    }
    notifyListeners();
  }

  @override
  void dispose() {
    if (supported) channel.setMethodCallHandler(null);
    super.dispose();
  }
}

/// Text the in-game overlay reads: one record per line, fields split by tabs.
///   P name handle          the player
///   G title                the game
///   F name status label    a friend (status: online, in_game, away, offline)
///   N id title body        a notification, shown once as a toast
class OverlayState {
  static String _clean(String s) =>
      s.replaceAll(RegExp(r'[\t\r\n]+'), ' ').trim();

  static String build({
    required String player,
    required String handle,
    required String game,
    required List<(String name, String status, String label)> friends,
    required List<(int id, String title, String body)> notifications,
  }) {
    final b = StringBuffer()
      ..writeln('P\t${_clean(player)}\t${_clean(handle)}')
      ..writeln('G\t${_clean(game)}');
    for (final f in friends) {
      b.writeln('F\t${_clean(f.$1)}\t${_clean(f.$2)}\t${_clean(f.$3)}');
    }
    for (final n in notifications) {
      b.writeln('N\t${n.$1}\t${_clean(n.$2)}\t${_clean(n.$3)}');
    }
    return b.toString();
  }
}
