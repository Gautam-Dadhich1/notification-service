FROM ubuntu:24.04 AS build
RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ cmake make libboost-dev libhiredis-dev libgtest-dev
WORKDIR /app
COPY . .
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j && ctest --test-dir build

FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends libhiredis1.1.0
COPY --from=build /app/build/notifier /usr/local/bin/notifier
USER nobody
EXPOSE 8081
CMD ["notifier"]
