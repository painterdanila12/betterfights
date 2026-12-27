# Сервер BetterFights на netcup

Игроки → TCP-порт 4517 → контейнер `betterfights`, rootless Docker отдельного пользователя. Все команды выполняются на сервере, рассчитаны на Debian.

Туннель и прокси Cloudflare здесь не подходят: игра общается по своему протоколу, а не по HTTP. Поэтому порт открыт напрямую, и IP сервера виден игрокам.

## 1. Пользователь и Docker

С root:

```sh
apt install -y uidmap dbus-user-session slirp4netns iptables systemd-container curl git
adduser --disabled-password --gecos "" betterfights
loginctl enable-linger betterfights      # контейнер работает и после перезагрузки, без входа
machinectl shell betterfights@           # именно так, а не через su
```

Дальше от имени `betterfights`:

```sh
curl -fsSL https://get.docker.com/rootless | FORCE_ROOTLESS_INSTALL=1 sh
echo 'export PATH=$HOME/bin:$PATH DOCKER_HOST=unix:///run/user/$(id -u)/docker.sock' >> ~/.profile && . ~/.profile
docker info | grep -i rootless           # должно быть «rootless»
```

## 2. Пароль и запуск

```sh
git clone https://github.com/painterdanila12/betterfights.git
cd betterfights
mkdir -m 700 deploy/secrets
nano deploy/secrets/password.txt         # пароль матча, одна строка
chmod 644 deploy/secrets/password.txt
./deploy/run.sh
```

Права 644 нужны, потому что сервер внутри контейнера работает от `nobody`. Другие пользователи файл не прочитают: папка `secrets` закрыта.

Пароль идёт по сети без шифрования. Придумай отдельный, который больше нигде не используешь.

Число ботов и игроков для старта задаётся при запуске: `BOTS=5 MIN_PLAYERS=2 ./deploy/run.sh`.

## 3. Порт

Открой TCP 4517 везде, где включён файрвол: на самом сервере и в панели netcup. Для `ufw`, с root:

```sh
ufw status                               # если inactive, ничего делать не нужно
ufw allow 4517/tcp
```

Проверка с Mac:

```sh
nc -vz -G 5 <IP сервера> 4517            # succeeded
```

## 4. Имя вместо IP, по желанию

Cloudflare → DNS → запись `A`: имя `play`, адрес сервера, режим **DNS only** (серое облако). С оранжевым облаком игра не подключится.

## 5. Подключиться

В стартовом окне игры: адрес `play.<домен>` или IP, пароль матча, **Подключиться**. Порт указывать не нужно, если он 4517.

## Обновление

```sh
machinectl shell betterfights@           # с root
cd ~/betterfights && git pull && ./deploy/run.sh
```

Идущий матч при этом прервётся. Если в новой версии изменился протокол, игрокам тоже нужно обновиться: игра сама скажет, что версии не совпадают.

Сменил пароль в файле - снова запусти `./deploy/run.sh`.

## Если что-то не так

| Что видно | Что проверить |
|---|---|
| «Сервер не отвечает» | открыт ли порт, `docker ps`, серое ли облако в Cloudflare |
| «Неверный пароль» | первую строку `password.txt`, нет ли пробела в конце |
| «Версии игры и сервера не совпадают» | обновить игру или сервер |
| Контейнер перезапускается | `docker logs betterfights` |

Вернуться на прошлую версию: `git log --oneline`, затем `git checkout <коммит>` и `./deploy/run.sh`. Обратно на свежую: `git checkout main`.

Остановить: `docker stop betterfights`. Удалить: `docker rm -f betterfights`.
