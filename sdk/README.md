# Keep Pixel Game SDK v0.2 / protocol v1

Общий SDK для игр, запущенных из Keep Pixel. HTTP/JSON контракт не зависит от
движка. Друзья и общий UUID берутся из Necsoura; отдельная база друзей в игре не нужна.

| Возможность | Состояние |
| --- | --- |
| Профиль: UUID, username, имя, фото, описание Keep Pixel | реализовано |
| Принятые друзья, статус, ID и название текущей игры | реализовано через общий friends-service |
| Проверка владения запущенной игрой | реализовано, ответ boolean |
| Присутствие in_game / away | реализовано, ID игры закреплён за ключом |
| Панель Flutter: друзья, заявки, поиск, блокировки, профиль | реализовано в Windows runner для оконного режима / без рамки |
| UE5 Blueprint/C++ адаптер | исходники готовы, сборка UHT/UBT и packaged-game тест ещё нужны |
| Unity 2021.3+ адаптер | исходники готовы, сборка и запуск в Unity ещё нужны |
| Godot 4.x адаптер | проверен обмен с настоящим локальным SDK, Godot 4.6.3 headless |
| Python 3.9+ адаптер | проверен обмен с настоящим локальным SDK |
| Мультиплеер: лобби + Keep Pixel Relay (UDP), кнопка «Присоединиться» у друга | реализовано, протокол Keep Pixel Net v1 |
| Чат внутри игры, достижения, cloud saves | ещё не реализованы |
| Проверяемые игровым сервером auth tickets / античит / полноценный DRM | ещё не реализованы |
| Оверлей в эксклюзивном полном экране, Vulkan/DX injection | ещё не реализован |
| Установка и запуск игр лаунчером Linux/macOS | ещё не реализованы; контракт SDK переносимый |

Это первая интеграция платформы, а не полная реализация Steamworks.

## Как подключать игру

1. В каталоге должна быть опубликованная сборка с корректным SHA-256 и файлом запуска;
   игра должна находиться в библиотеке пользователя. Существующий установщик проверяет
   эти условия, размер, SHA-256 и пути архива.
2. Игру запускает лаунчер. Он поднимает HTTP сервер **только на 127.0.0.1**, на свободном
   порту, и передаёт дочернему процессу:
   - `KEEPPIXEL_SDK_URL=http://127.0.0.1:<порт>/v1`;
   - `KEEPPIXEL_SDK_TOKEN=<случайный ключ конкретной игры>`;
   - `KEEPPIXEL_GAME_ID=<числовой ID игры>`.
3. Адаптер читает эти значения из окружения. Не вписывай адрес сервера, пользовательский
   пароль, JWT или refresh token в игру. Не передавай ключ в аргументах командной строки,
   логи или публичные crash reports.
4. При завершении процесса, выходе из аккаунта, смене сервера или закрытии лаунчера
   ключ отзывается. Все ответы завершающихся запросов также проверяют поколение аккаунта.
5. Если у игры есть bootstrapper, который завершается до игрового процесса, укажи
   непосредственно игровой executable. Первая версия отслеживает PID запущенного
   процесса, а не произвольное дерево процессов. Это особенно важно для UE packaged builds.

SDK не даёт игре покупать/удалять игры, менять профиль, отправлять заявки или читать
login/email/токены. Такие действия пользователь выполняет в панели самого лаунчера.
Игра может читать принятых друзей и менять только свой игровой статус. Ключи находятся
в памяти; общий фиксированный TCP порт и сервер выдачи аккаунтного JWT не используются.

Локальный capability API не изолирует вредоносный код, запущенный от того же пользователя
ОС. Данные профиля и результат license нельзя использовать вместо серверной аутентификации
игрока в сетевом матче. Для этого нужен следующий этап: короткоживущие auth tickets с
проверкой audience и серверной верификацией. На отдельном ПК без лаунчера этот SDK не работает.

## Контракт

Все запросы: `Authorization: Bearer <KEEPPIXEL_SDK_TOKEN>`, `Accept: application/json`.
POST также требует `Content-Type: application/json`. Адрес берётся только из окружения,
а не с сайта. HTTP допустим здесь, поскольку соединение локальное; обращения лаунчера
к публичному серверу настраивай через HTTPS.

| Метод | Путь относительно SDK_URL | Результат / тело запроса |
| --- | --- | --- |
| GET | `/session` | protocol=1, game_id, title, features |
| GET | `/profile` | global_id (строка UUID), username, name, avatar, banner, bio |
| GET | `/friends` | массив global_id, username, name, avatar, presence, game_id, game_title |
| GET | `/license` | game_id, owned (boolean) |
| POST | `/presence` | `{"status":"in_game"}` либо `{"status":"away"}` |
| POST | `/overlay` | `{"visible":true}` / `{"visible":false}` |

`game_id` друга равен 0, если игра неизвестна/не запущена; название может быть пустым.
Действия с другим ID игры не принимаются. Profile UUID всегда строка, не int32.
Успех: `{"ok":true,"data":...}`. Ошибка: `{"ok":false,"error":{"code":"...","message":"..."}}`.
401 — ключ отозван, 403 — браузер/неверный Host, 404 — операция отсутствует,
429 — превышен лимит, 501 — панель недоступна, 503 — недоступен сервис.
Лимиты: 120 запросов/минуту на игру, 4 параллельных запроса, POST не больше 4096 байт.
Не опрашивай друзей каждый кадр: достаточно раз в 15–30 секунд.
Проверяй `features` и обрабатывай отказ, особенно для отсутствующего overlay.

Браузерные Origin/Sec-Fetch запросы отклоняются, CORS для SDK не открыт; веб-страница
не должна получать этот ключ. Для WebGL/HTML5 игр потребуется отдельная схема интеграции.

## UE5

Скопируй [ue5/KeepPixelPlugin](ue5/KeepPixelPlugin) в `<Project>/Plugins/KeepPixelPlugin/`,
перегенерируй файлы проекта и собери Development Editor. Включи плагин и перезапусти UE.
`Binaries/` и `Intermediate/` из старого архива не нужны.

Blueprint GameInstance Init: `Initialize From Launcher` → проверить bool и Error.
Далее `Get User Profile`, `Get Friends List`, `Check License`, `Set Presence`,
`Set Overlay Visible`. Каждый запрос асинхронный и вызывает Completed с Success/Error,
включая ошибку сети, отсутствие окружения и неожиданный JSON.

Новые структуры: `FKeepPixelProfile` и `FKeepPixelFriend`. Переподключи старые ноды:
в старом прототипе `ReceiveToken`, `CheckTokenAndLicense(Token, GameID)` и числовой UserID
относились к другому PHP API. Игре больше не нужен аккаунтный Token; ID игры берётся
из её сеанса. Поля XP, Money, Moder/Banned не выдаются SDK и не подставляются как выдуманные данные.
В UE editor без окружения лаунчера Initialize вернёт понятную ошибку. Начальный end-to-end
сценарий — packaged Development/Shipping build, запущенный из библиотеки Keep Pixel.

Проверка компиляции в Windows:

```powershell
& "$env:UE_ROOT\Engine\Build\BatchFiles\RunUAT.bat" BuildPlugin `
  "-Plugin=$PWD\sdk\ue5\KeepPixelPlugin\KeepPixelPlugin.uplugin" `
  "-Package=$PWD\build\KeepPixelPlugin" -TargetPlatforms=Win64
```

После компиляции проверь packaged игру, UUID/друзей, потерю связи, выход из аккаунта
и отзыв ключа после завершения. Заявленная совместимость конкретных версий UE требует
такого теста; исходники здесь не равны проверенному бинарному плагину.

## Unity, Godot, собственный движок

Unity: скопируй [unity/KeepPixelClient.cs](unity/KeepPixelClient.cs) в Assets/KeepPixel.
Пример из MonoBehaviour:

```csharp
var pixel = new Necsoura.KeepPixel.KeepPixelClient();
StartCoroutine(pixel.GetFriends(
    friends => Debug.Log($"Friends: {friends.Length}"),
    error => Debug.LogWarning(error.message)));
```

Godot: добавь [godot/keep_pixel_client.gd](godot/keep_pixel_client.gd) как Node:

```gdscript
var pixel = KeepPixelClient.new()
add_child(pixel)
var response = await pixel.get_friends()
if response.ok:
    for friend in response.data:
        print(friend.name, ": ", friend.presence)
```

Python: добавь sdk/python в путь импорта; [пример игры](examples/python_game.py).
Любой другой движок использует тот же HTTP контракт без DLL под конкретный движок.

## Мультиплеер: Keep Pixel Net v1

Игроки хостят матч у себя (listen server). Весь трафик между ними идёт через **Keep Pixel Relay**:
UDP-пересыльщик на сервере Keep Pixel. Все соединения исходящие (игрок → релей), поэтому порты
открывать не нужно, работает за любым NAT. Релей ничего не знает о движке и пересылает датаграммы как есть.

### Лобби (локальный SDK)

| Метод | Путь | Тело | `data` |
| --- | --- | --- | --- |
| POST | `/lobbies` | `{"max_players":2..16,"map":"…","name":"≤40","version":"…","visibility":"friends"\|"public"}` | лобби + `ticket` хоста |
| POST | `/lobbies/{id}/heartbeat` | `{"players":3,"status":"open"\|"racing"}` | лобби |
| DELETE | `/lobbies/{id}` | – | `{}` |
| GET | `/lobbies` | – | лобби этой игры: сначала друзей, потом публичные, до 50 |
| POST | `/lobbies/{id}/join` | `{"version":"…"}` | `{"lobby": …, "ticket": "…"}` |

Лобби: `id, host{global_id,username,name,avatar}, name, map, version, players, max_players, status,
visibility, relay{host,port}, friend`.

Правила:
- У хоста одно лобби: новое закрывает старое.
- Без heartbeat лобби исчезает через 45 с; шлите heartbeat раз в 15 с.
- Лаунчер закрывает лобби сам, когда процесс игры завершился.
- Ошибки join: `409 lobby_full`, `409 version_mismatch`, `403 not_allowed` (лобби для друзей), `403 not_owned`.
- Create и join: не чаще 10 раз в минуту.
- В `/friends` у друга есть `lobby_id`, если он хостит открытое лобби этой же игры: по нему кнопка «Присоединиться».
- В `/session` в `features` есть `lobbies: true` и `relay: true`.

Тикет: `base64url(JSON).base64url(HMAC-SHA256)`, живёт 120 с и нужен только для открытия сессии на релее.
Внутри `{"v":1,"lobby":"<uuid>","role":"host"|"client","uid":"<global_id>","game":"<id игры в каталоге>","exp":…}`.
`game` — строковый ID игры в каталоге (UUID), а не числовой `KEEPPIXEL_GAME_ID`; релей его не проверяет.

### Релей (UDP, порт 27900)

Адрес приходит в поле `relay` лобби (сейчас `keeppixel.necsoura.ru:27900`). Каждая датаграмма:
`"KPR1"` + тип (1 байт) + тело, числа big-endian.

| Тип | Пакет | Направление | Тело |
| --- | --- | --- | --- |
| 0x01 / 0x81 | HOST_HELLO / HOST_OK | хост ↔ релей | `u16 len` + тикет / `u16 сессия` |
| 0x02 / 0x82 | CLIENT_HELLO / CLIENT_OK | клиент ↔ релей | `u16 len` + тикет / `u16 client_id` |
| 0x8F | DENIED | релей → любой | `u8`: 1 плохой тикет, 2 истёк, 3 нет хоста, 4 полно, 5 лимит |
| 0x10 / 0x11 | C2R_DATA / R2H_DATA | клиент → релей → хост | данные / `u16 client_id` + данные |
| 0x12 / 0x13 | H2R_DATA / R2C_DATA | хост → релей → клиент | `u16 client_id` + данные / данные |
| 0x20 / 0x21 | KEEPALIVE / ACK | любой ↔ релей | пусто |
| 0x30 / 0x31 / 0x32 | CLIENT_JOINED / CLIENT_LEFT / HOST_LEFT | релей → хост / хост / клиент | `u16 client_id` / `u16` / пусто |
| 0x40 | BYE | любой → релей | пусто |

- Сессия привязана к адресу отправителя. Повторный HELLO с нового адреса переносит сессию: у хоста всегда побеждает последний адрес, клиент с тем же `uid` сохраняет свой `client_id`.
- Сессия умирает через 15 с тишины, поэтому KEEPALIVE шлите раз в 2 с. Ушёл хост — клиенты получают HOST_LEFT. Ушёл клиент — хост получает CLIENT_LEFT.
- Пакеты с незнакомых адресов молча отбрасываются.
- Лимиты:
  - данные до 1200 байт;
  - до 16 клиентов в лобби;
  - клиент: 400 пакетов/с и 256 КБ/с;
  - хост: 3200 пакетов/с и 2 МБ/с.
- Больше 20 HELLO с неверной подписью за минуту — IP блокируется на 5 минут.
- Локальная проверка без лаунчера: релей из `source/services/keeppixel/relay` в репозитории Necsoura,
  команда `npm run dev` (порт 27900), принимает тикеты `dev:<lobby>:<role>:<uid>`.

Адаптеры:
- **UE5:** `CreateLobby`, `HeartbeatLobby`, `CloseLobby`, `ListLobbies`, `JoinLobby` (Blueprint и C++).
- **Python:** `create_lobby`, `heartbeat_lobby`, `close_lobby`, `lobbies`, `join_lobby`, а также `relay_hello`, `relay_packet` и `relay_parse` для пакетов релея.

Агент релея, который пересылает UDP движка через релей, пишется на стороне игры: схема для UE (`IpNetDriver`, порт 7777) — в документации rivok.

## Панель Shift+Tab

Нужна новая Windows-сборка Flutter-клиента. Во время работы запущенной игры runner
регистрирует Shift+Tab только когда игра или панель находятся на переднем плане.
Панель переиспользует Flutter окно лаунчера и общие экраны друзей/профиля; Esc и кнопка
возвращают в игру. При закрытии восстанавливаются размер, стили окна и фокус.
Если сочетание занято, лаунчер показывает ошибку. SDK также может запросить панель;
Windows может отказать в переводе фокуса фоновому процессу — обработай ошибку.

Это окно поверх игры в оконном режиме / без рамки. Оно не встраивает Flutter в
графический pipeline игры и не обещает работу поверх exclusive fullscreen или античита.
Глобальный захват клавиатуры, внедрение DLL и обход античита не используются.

## Проверки

```bash
flutter analyze
flutter test
KEEP_PIXEL_TEST_ENGINE_ADAPTERS=1 flutter test test/game_sdk_test.dart
```

Последняя команда дополнительно запускает Python 3 и Godot 4, подключая их к реальному
локальному серверу SDK во Flutter-тесте. Протестированы закрытие ключей, изоляция
аккаунта, фильтрация данных, лимиты, game-bound license/presence и недопуск браузера.
Изолированная проверка UE5 и Unity остаётся обязательной; сам Windows GUI runtime
нужно проверить на реальной Windows-сборке.
