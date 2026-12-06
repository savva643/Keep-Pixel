import 'api.dart';
import 'game_overlay.dart';

class GameSdkHost {
  GameSdkHost(PixelApi api, GameOverlayController overlay);
  void Function(String gameId, String title, String description)? onAchievement;
  Future<Map<String, String>> create(String id, String title) async => {};
  void revoke(String id) {}
  void dispose() {}
}
