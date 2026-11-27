"""Keep Pixel native SDK v1. Python 3.9+, no external dependencies."""
import http.client
import json
import os
import re
from urllib.parse import urlsplit


class KeepPixelError(RuntimeError):
    def __init__(self, code, message, status=0):
        super().__init__(message)
        self.code, self.status = code, status


class KeepPixelClient:
    def __init__(self, environment=None):
        env = os.environ if environment is None else environment
        url = urlsplit(env.get('KEEPPIXEL_SDK_URL', ''))
        token = env.get('KEEPPIXEL_SDK_TOKEN', '')
        game = env.get('KEEPPIXEL_GAME_ID', '')
        if (url.scheme != 'http' or url.hostname != '127.0.0.1' or url.path != '/v1'
                or url.username or url.password or url.query or url.fragment
                or not url.port or not re.fullmatch(r'[A-Za-z0-9_-]{43}', token)
                or not re.fullmatch(r'[1-9][0-9]{0,8}', game)):
            raise KeepPixelError('not_initialized', 'Start this game from Keep Pixel')
        self._port, self._token, self.game_id = url.port, token, int(game)

    def _request(self, path, body=None, method=None):
        connection = http.client.HTTPConnection('127.0.0.1', self._port, timeout=8)
        try:
            headers = {'Authorization': 'Bearer ' + self._token, 'Accept': 'application/json'}
            if body is not None:
                headers['Content-Type'] = 'application/json'
            connection.request(method or ('GET' if body is None else 'POST'), '/v1/' + path,
                               None if body is None else json.dumps(body), headers)
            response = connection.getresponse()
            raw = response.read(1024 * 1024 + 1)
            if len(raw) > 1024 * 1024:
                raise KeepPixelError('invalid_response', 'SDK response exceeds limit')
            data = json.loads(raw)
            if response.status != 200 or data.get('ok') is not True:
                error = data.get('error') or {}
                raise KeepPixelError(error.get('code', 'request_failed'),
                                     error.get('message', 'SDK request failed'), response.status)
            return data['data']
        except (OSError, ValueError, KeyError, TypeError) as exc:
            raise KeepPixelError('launcher_unavailable', 'Invalid response or Keep Pixel unavailable') from exc
        finally:
            connection.close()

    def session(self): return self._request('session')
    def profile(self): return self._request('profile')
    def friends(self): return self._request('friends')
    def license(self): return self._request('license')
    def presence(self, status='in_game'):
        if status not in ('in_game', 'away'):
            raise ValueError('Use in_game or away')
        return self._request('presence', {'status': status})
    def overlay(self, visible=True):
        if not isinstance(visible, bool):
            raise ValueError('visible must be bool')
        return self._request('overlay', {'visible': visible})

    # Keep Pixel Net v1 lobbies. The game ID comes from the launcher key.
    def create_lobby(self, max_players, map_name, name, version, visibility='friends'):
        if visibility not in ('friends', 'public'):
            raise ValueError('visibility is friends or public')
        return self._request('lobbies', {'max_players': int(max_players), 'map': map_name,
                                         'name': name, 'version': version, 'visibility': visibility})

    def heartbeat_lobby(self, lobby_id, players, status='open'):
        if status not in ('open', 'racing'):
            raise ValueError('status is open or racing')
        return self._request('lobbies/%s/heartbeat' % _lobby(lobby_id), {'players': int(players), 'status': status})

    def close_lobby(self, lobby_id):
        return self._request('lobbies/%s' % _lobby(lobby_id), method='DELETE')

    def lobbies(self):
        return self._request('lobbies')

    def join_lobby(self, lobby_id, version):
        return self._request('lobbies/%s/join' % _lobby(lobby_id), {'version': version})


def _lobby(lobby_id):
    if not re.fullmatch(r'[0-9a-fA-F-]{36}', str(lobby_id)):
        raise ValueError('Invalid lobby id')
    return lobby_id


# Keep Pixel Relay packets (protocol v1, big-endian): "KPR1" + type + body.
RELAY = {'HOST_HELLO': 0x01, 'HOST_OK': 0x81, 'CLIENT_HELLO': 0x02, 'CLIENT_OK': 0x82, 'DENIED': 0x8F,
         'C2R_DATA': 0x10, 'R2H_DATA': 0x11, 'H2R_DATA': 0x12, 'R2C_DATA': 0x13, 'KEEPALIVE': 0x20,
         'KEEPALIVE_ACK': 0x21, 'CLIENT_JOINED': 0x30, 'CLIENT_LEFT': 0x31, 'HOST_LEFT': 0x32, 'BYE': 0x40}


def relay_packet(kind, body=b''):
    return b'KPR1' + bytes([RELAY[kind]]) + body


def relay_hello(role, ticket):
    raw = ticket.encode('ascii')
    return relay_packet('HOST_HELLO' if role == 'host' else 'CLIENT_HELLO', len(raw).to_bytes(2, 'big') + raw)


def relay_parse(datagram):
    """(type name, body) or None for anything that is not a relay packet."""
    if len(datagram) < 5 or datagram[:4] != b'KPR1':
        return None
    names = {v: k for k, v in RELAY.items()}
    return names.get(datagram[4]), datagram[5:]
