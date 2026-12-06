import 'dart:async';
import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'api.dart';
import 'game_overlay.dart';
import 'game_sdk.dart';
import 'installer.dart';
import 'library_prefs.dart';
import 'models.dart';

enum DownloadState { queued, downloading, complete, cancelled, failed }

class DownloadJob {
  final Game game;
  final GameInstaller installer;

  /// Library folder chosen for a new install; null means the default one.
  final String? library;
  DownloadState state = DownloadState.queued;
  double progress = 0;
  String? error;
  DownloadJob(this.game, this.installer, {this.library});
  bool get active =>
      state == DownloadState.queued || state == DownloadState.downloading;
  String get label => switch (state) {
        DownloadState.queued => 'В очереди',
        DownloadState.downloading => progress >= .8
            ? 'Установка…'
            : 'Загрузка ${(progress * 100).round()}%',
        DownloadState.complete => 'Установлено',
        DownloadState.cancelled => 'Отменено',
        DownloadState.failed => 'Ошибка загрузки'
      };
}

class DownloadsController extends ChangeNotifier {
  final PixelApi api;
  final overlay = GameOverlayController();
  late final GameSdkHost sdk;
  final GameInstaller Function() factory;
  final Map<String, DownloadJob> jobs = {};
  final prefs = LibraryPrefs();
  Map<String, String> installed = {};

  /// Folder of each installed game.
  Map<String, String> locations = {};

  /// Games being moved to another library, with progress.
  final moving = <String, double>{};
  bool _running = false, _disposed = false;
  final _runningGames = <String>{};

  /// Titles of running games, for the in-game overlay.
  final _titles = <String, String>{};
  final _startedAt = <String, DateTime>{};
  Timer? _overlayTimer;
  PixelProfile? _overlayProfile;
  Map<String, String>? _friendStatus;
  final _notices = <(int, String, String)>[];
  int _noticeId = 0;
  String? activeGameId;
  int _generation;
  DownloadsController(this.api, {GameInstaller Function()? factory})
      : factory = factory ?? GameInstaller.new,
        _generation = api.sessionGeneration {
    sdk = GameSdkHost(api, overlay);
    sdk.onAchievement = (gameId, title, description) {
      _notice('Достижение получено',
          description.isEmpty ? title : '$title — $description');
      unawaited(_feedOverlay());
    };
    api.addListener(_sessionChanged);
  }
  bool get supported => factory().supported;
  Iterable<DownloadJob> get active => jobs.values.where((j) => j.active);
  Future<void> initialize() async {
    unawaited(prefs.load());
    await refreshInstalls();
  }

  Future<void> refreshInstalls() async {
    final installer = factory();
    installed = await installer.installedGames();
    try {
      locations = await installer.installedLocations();
    } catch (_) {
      locations = {};
    }
    _notify();
  }

  void _notify() {
    if (!_disposed) notifyListeners();
  }

  void _sessionChanged() {
    if (_generation != api.sessionGeneration) {
      _generation = api.sessionGeneration;
      for (final id in _runningGames) {
        sdk.revoke(id);
        unawaited(overlay.unregister(gameKey(id)));
      }
      _runningGames.clear();
      _titles.clear();
      _startedAt.clear();
      _stopOverlayFeed();
      _overlayProfile = null;
      activeGameId = null;
      for (final j in jobs.values.where((j) => j.active)) {
        j.state = DownloadState.cancelled;
        j.installer.cancel();
      }
      _notify();
    }
  }

  bool isRunning(Game g) => _runningGames.contains(g.id);

  /// Started but no game window yet: the launcher offers «Отмена».
  bool isStarting(Game g) => _starting.contains(g.id);
  final _starting = <String>{};
  static const _window = MethodChannel('keep_pixel/window');

  /// Watches a started game until it shows a window (or for three minutes).
  Future<void> _watchStart(String id, int pid) async {
    _starting.add(id);
    _notify();
    for (var i = 0; i < 180 && _starting.contains(id) && !_disposed; i++) {
      bool shown;
      try {
        shown =
            await _window.invokeMethod<bool>('hasWindow', {'pid': pid}) ?? true;
      } catch (_) {
        shown = true; // No native check here: treat the game as running.
      }
      if (shown) break;
      await Future<void>.delayed(const Duration(seconds: 1));
    }
    if (_starting.remove(id)) _notify();
  }

  /// Cancels a start that is still loading, or closes a running game.
  Future<void> stop(Game g) async {
    if (!_runningGames.contains(g.id)) return;
    await factory().stop(g.id);
  }

  bool isCurrent(Game g) => installed[g.id] == g.version;
  bool hasInstall(Game g) => installed.containsKey(g.id);
  bool isBusy(Game g) =>
      _runningGames.contains(g.id) ||
      jobs[g.id]?.active == true ||
      moving.containsKey(g.id);
  void enqueue(Game g, {String? library}) {
    if (!supported || isBusy(g)) return;
    jobs[g.id] = DownloadJob(g, factory(), library: library);
    _notify();
    unawaited(_pump());
  }

  /// Takes finished, cancelled and failed downloads off the list.
  void clearFinished() {
    jobs.removeWhere((_, j) => !j.active);
    _notify();
  }

  void cancel(String id) {
    final j = jobs[id];
    if (j == null || !j.active) return;
    j.state = DownloadState.cancelled;
    j.installer.cancel();
    _notify();
  }

  Future<void> _pump() async {
    if (_running || _disposed) return;
    _running = true;
    try {
      while (!_disposed) {
        final waiting =
            jobs.values.where((j) => j.state == DownloadState.queued);
        if (waiting.isEmpty) break;
        final j = waiting.first;
        j.state = DownloadState.downloading;
        _notify();
        try {
          final manifest = await api.buildManifest(j.game.id);
          if (j.state == DownloadState.cancelled) continue;
          await j.installer.install(j.game.id, manifest, (p) {
            j.progress = p;
            _notify();
          }, library: j.library);
          if (j.state != DownloadState.cancelled) {
            installed[j.game.id] = '${manifest['version']}';
            j.state = DownloadState.complete;
            unawaited(refreshInstalls().catchError((_) {}));
          }
        } catch (e) {
          if (j.state != DownloadState.cancelled) {
            j.state = DownloadState.failed;
            j.error = '$e';
          }
        }
        _notify();
      }
    } finally {
      _running = false;
    }
  }

  Future<void> launch(Game g) async {
    if (_runningGames.contains(g.id)) throw const ApiError('Игра уже запущена');
    final generation = api.sessionGeneration;
    final manifest = await api.buildManifest(g.id);
    if (generation != api.sessionGeneration) return;
    if (moving.containsKey(g.id)) {
      throw const ApiError('Дождись окончания переноса');
    }
    _runningGames.add(g.id);
    activeGameId = g.id;
    try {
      final environment = await sdk.create(g.id, g.title);
      if (generation != api.sessionGeneration) {
        sdk.revoke(g.id);
        return;
      }
      await factory().launch(g.id, manifest, environment: environment,
          onStarted: (pid) {
        prefs.started(g.id);
        if (!_disposed && generation == api.sessionGeneration) {
          _titles[g.id] = g.title;
          _startedAt[g.id] = DateTime.now();
          unawaited(overlay.register(gameKey(g.id), g.title, pid,
              inject: g.metadata['overlay'] != false));
          _startOverlayFeed();
          unawaited(_watchStart(g.id, pid));
        }
      }, onExit: () {
        prefs.stopped(g.id);
        _reportPlaytime(g.id);
        _starting.remove(g.id);
        if (_disposed || generation != api.sessionGeneration) return;
        sdk.revoke(g.id);
        unawaited(overlay.unregister(gameKey(g.id)));
        _runningGames.remove(g.id);
        _titles.remove(g.id);
        if (_runningGames.isEmpty) _stopOverlayFeed();
        if (activeGameId == g.id) {
          activeGameId = _runningGames.isEmpty ? null : _runningGames.last;
        }
        if (api.signedIn) {
          unawaited(api
              .presence(
                  status: activeGameId == null ? 'online' : 'in_game',
                  gameId: activeGameId)
              .catchError((_) {}));
        }
        _notify();
      });
    } catch (_) {
      if (_disposed || generation != api.sessionGeneration) rethrow;
      sdk.revoke(g.id);
      unawaited(overlay.unregister(gameKey(g.id)));
      _runningGames.remove(g.id);
      if (activeGameId == g.id) {
        activeGameId = _runningGames.isEmpty ? null : _runningGames.last;
      }
      _notify();
      rethrow;
    }
    if (generation != api.sessionGeneration || !_runningGames.contains(g.id)) {
      return;
    }
    _notify();
    unawaited(api.presence(status: 'in_game', gameId: g.id).catchError((_) {}));
  }

  Future<void> uninstall(Game g) async {
    if (_runningGames.contains(g.id)) {
      throw const ApiError('Сначала завершите игру');
    }
    if (jobs[g.id]?.active == true) {
      throw const ApiError('Сначала отмените загрузку');
    }
    if (moving.containsKey(g.id)) {
      throw const ApiError('Дождись окончания переноса');
    }
    await factory().uninstall(g.id);
    installed.remove(g.id);
    locations.remove(g.id);
    jobs.remove(g.id);
    _notify();
  }

  /// Moves an installed game to another library folder.
  Future<void> move(Game g, String library) async {
    if (isBusy(g)) {
      throw const ApiError('Игра запущена или скачивается. Перенос недоступен');
    }
    moving[g.id] = 0;
    _notify();
    try {
      await factory().moveGame(g.id, library, (p) {
        if (moving.containsKey(g.id)) moving[g.id] = p;
        _notify();
      });
    } finally {
      moving.remove(g.id);
      await refreshInstalls().catchError((_) {});
    }
  }

  Future<void> openFolder(Game g) async {
    final dir = locations[g.id];
    if (dir == null) throw const ApiError('Игра не установлена');
    await factory().openFolder(dir);
  }

  // ---------------------------------------------------- in-game overlay feed

  void _startOverlayFeed() {
    if (_overlayTimer != null) return;
    _overlayTimer =
        Timer.periodic(const Duration(seconds: 10), (_) => _feedOverlay());
    unawaited(_feedOverlay());
  }

  void _stopOverlayFeed() {
    _overlayTimer?.cancel();
    _overlayTimer = null;
    _friendStatus = null;
  }

  /// Play time goes to the profile when the game exits.
  void _reportPlaytime(String id) {
    final started = _startedAt.remove(id);
    if (started == null || !api.signedIn) return;
    final minutes = DateTime.now().difference(started).inMinutes;
    if (minutes < 1) return;
    unawaited(api
        .reportPlaytime(id, minutes > 1440 ? 1440 : minutes)
        .catchError((_) {}));
  }

  void _notice(String title, String body) {
    _notices.add((++_noticeId, title, body));
    if (_notices.length > 20) _notices.removeAt(0);
  }

  /// Sends the player, friends and fresh notifications to each running game.
  Future<void> _feedOverlay() async {
    if (_disposed || _titles.isEmpty || !api.signedIn) return;
    final generation = api.sessionGeneration;
    try {
      _overlayProfile ??= await api.profile();
    } catch (_) {}
    var friends = <PixelFriend>[];
    try {
      friends = await api.friends();
    } catch (_) {}
    if (_disposed || generation != api.sessionGeneration) return;
    final previous = _friendStatus;
    if (previous != null) {
      for (final f in friends) {
        final before = previous[f.id];
        if (before == null || before == f.status) continue;
        if (f.status == 'in_game') {
          _notice(f.name, f.statusLabel);
        } else if (f.status == 'online' && before == 'offline') {
          _notice(f.name, 'Теперь в сети');
        }
      }
    }
    _friendStatus = {for (final f in friends) f.id: f.status};
    const order = {'in_game': 0, 'online': 1, 'away': 2, 'offline': 3};
    friends.sort((a, b) {
      final c = (order[a.status] ?? 4).compareTo(order[b.status] ?? 4);
      return c != 0 ? c : a.name.compareTo(b.name);
    });
    final profile = _overlayProfile;
    for (final entry in _titles.entries) {
      final text = OverlayState.build(
        player: profile?.name ?? 'Игрок',
        handle: profile?.username ?? '',
        game: entry.value,
        friends: [
          for (final f in friends.take(60)) (f.name, f.status, f.statusLabel)
        ],
        notifications: _notices,
      );
      unawaited(overlay.pushState(gameKey(entry.key), text));
    }
  }

  @override
  void dispose() {
    _disposed = true;
    _stopOverlayFeed();
    api.removeListener(_sessionChanged);
    prefs.dispose();
    sdk.dispose();
    unawaited(
        Future.wait(_runningGames.map((id) => overlay.unregister(gameKey(id))))
            .whenComplete(overlay.dispose));
    // Native cleanup is also performed when the runner window is destroyed.
    for (final j in jobs.values) {
      j.installer.cancel();
    }
    super.dispose();
  }
}
