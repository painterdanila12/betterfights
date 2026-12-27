# Сервер матчей BetterFights для Linux.
#   docker build -t betterfights-server .
#   docker build --target test .        сборка со всеми проверками
FROM debian:13-slim AS source
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/*
WORKDIR /game
COPY Makefile ./
COPY src ./src
COPY tests ./tests

FROM source AS test
RUN make -j4 server tests
RUN ./build/test_core && ./build/test_match

FROM source AS build
RUN make -j4 server

FROM debian:13-slim
COPY --from=build /usr/lib/*-linux-gnu/libstdc++.so.6 /usr/lib/
COPY --from=build /game/build/betterfights-server /usr/local/bin/
USER nobody
EXPOSE 4517
ENTRYPOINT ["betterfights-server"]
