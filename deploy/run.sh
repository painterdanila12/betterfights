#!/bin/sh
# Собирает сервер матчей из этой папки и запускает его вместо прежнего.
# Настройки: BOTS (по умолчанию 3), MIN_PLAYERS (2), PORT (4517).
set -eu
cd "$(dirname "$0")/.."

secret="$PWD/deploy/secrets/password.txt"
if [ ! -s "$secret" ]; then
    echo "Нет пароля матча: запишите его первой строкой в deploy/secrets/password.txt" >&2
    exit 1
fi

# Сборка идёт до остановки: если она не удастся, прежний сервер продолжит работать.
docker build -t betterfights-server .
docker rm -f betterfights >/dev/null 2>&1 || true
docker run -d --name betterfights --restart unless-stopped \
    --read-only --cap-drop ALL --security-opt no-new-privileges \
    --memory 128m --pids-limit 64 \
    --log-opt max-size=5m --log-opt max-file=2 \
    -p "${PORT:-4517}:4517" \
    -v "$secret:/run/password.txt:ro" \
    betterfights-server --password-file /run/password.txt \
    --bots "${BOTS:-3}" --min-players "${MIN_PLAYERS:-2}" >/dev/null

sleep 2
docker logs betterfights
[ "$(docker inspect -f '{{.State.Running}}' betterfights)" = true ] || { echo "Сервер не запустился" >&2; exit 1; }
echo "Готово, порт ${PORT:-4517}"
