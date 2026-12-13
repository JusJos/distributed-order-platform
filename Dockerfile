# One build stage compiles all five services once; each service image copies only its binary.
#   docker compose up --build        (compose selects the per-service target below)

FROM gcc:13 AS build
RUN apt-get update && apt-get install -y --no-install-recommends cmake ninja-build libpq-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    && cmake --build build --target saga-engine inventory-service payment-service shipping-service notification-service

FROM debian:bookworm-slim AS runtime
RUN apt-get update && apt-get install -y --no-install-recommends libpq5 ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --no-create-home dopp
USER dopp

FROM runtime AS saga-engine
COPY --from=build /src/build/saga-engine/saga-engine /usr/local/bin/
EXPOSE 8080
CMD ["saga-engine"]

FROM runtime AS inventory-service
COPY --from=build /src/build/services/inventory/inventory-service /usr/local/bin/
EXPOSE 8081
CMD ["inventory-service"]

FROM runtime AS payment-service
COPY --from=build /src/build/services/payment/payment-service /usr/local/bin/
EXPOSE 8082
CMD ["payment-service"]

FROM runtime AS shipping-service
COPY --from=build /src/build/services/shipping/shipping-service /usr/local/bin/
EXPOSE 8083
CMD ["shipping-service"]

FROM runtime AS notification-service
COPY --from=build /src/build/services/notification/notification-service /usr/local/bin/
EXPOSE 8084
CMD ["notification-service"]
