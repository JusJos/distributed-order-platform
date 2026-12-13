# Distributed Order Processing Platform

[![CI](https://github.com/JusJos/distributed-order-platform/actions/workflows/ci.yml/badge.svg)](https://github.com/JusJos/distributed-order-platform/actions/workflows/ci.yml)

A saga orchestrator in **C++17** for one order spread across four services: inventory, payment, shipping and notification.
It is built to stay correct when those services fail, time out, or the orchestrator itself crashes.

**Measured on a laptop** (details in [docs/benchmarks.md](docs/benchmarks.md)):
- **10,000 orders with 20% of all service calls failing** (HTTP 503s and rejections): **0 invariant violations**. Ledgers balance, no stock is oversold, nothing is left half-done.
- **130 orders/s** sustained under that fault rate. Each order is 4 service calls plus about 10 durable Postgres commits.
- **p99 end-to-end latency of 72 ms** at 100 orders/s without faults, and 938 ms with 20% faults (retry backoff dominates).
- **Crash test:** the orchestrator is killed mid-step and restarted. The order resumes and completes, with exactly one charge, one reservation and one shipment.
- **Failover:** two engines share the load and one is killed mid-run (2,000 orders). The survivor takes over its 4 in-flight orders within the 15 s lease: 0 lost, 0 run twice, 0 invariant violations.

![Demo: the courier refuses after payment, so the charge is refunded and the item restocked](docs/demo.png)

## The problem

Placing an order changes four services, each with its own data, so no single database transaction can cover it all. If payment succeeds and shipping then fails, the customer must not stay charged and the stock must not stay reserved.

A **saga** runs the steps in order and, when one fails, runs **compensations** for the earlier steps in reverse:

```mermaid
flowchart LR
    A[Reserve stock] --> B[Charge payment] --> C[Schedule shipment] --> D[Send notification] --> OK([COMPLETED])
    B -. fails .-> R1[Release stock]
    C -. fails .-> R2[Refund] -.-> R1
    D -. fails .-> R3[Cancel shipment] -.-> R2
    R1 -.-> X([COMPENSATED])
```

The diagram is the easy part. The hard part is what happens under real failures, and the design below is mostly about those.

## Design: what can go wrong, and what handles it

| Failure | Handling |
|---|---|
| **Client retries a POST** (timeout, double click) | An `Idempotency-Key` header is stored in the same transaction as the order. The same key returns the same order (`200`, `Idempotent-Replayed: true`). The same key with a different body is refused (`409`). Keys live 24 h and are then purged. |
| **Orchestrator crashes mid-order** | Postgres is the work queue. Orders are accepted durably (`202`) and claimed by workers with `FOR UPDATE SKIP LOCKED` plus a time-limited **lease**. State is checkpointed after every step. If the lease expires, any worker resumes the order from its last checkpoint. |
| **Several orchestrator replicas, one dies** | Any number of engines share the Postgres queue. Each registers and sends a heartbeat every 2 s that also renews the leases of the orders it is executing, so leases stay short (15 s): a dead engine's orders move to a live one within 15 s, yet a slow step never loses its lease. Two live engines can't share an id (startup waits for the old heartbeat to go stale, or refuses). `SIGTERM` finishes in-flight orders, hands back leases and deregisters. |
| **The same step is delivered twice** (retry, resumed saga, two workers after a lease expiry) | Every participant action is **idempotent per order**: a transaction-scoped advisory lock serializes work on one order, and a repeat returns the existing reservation, charge or shipment. |
| **A late step arrives after its compensation** | Compensations write a **fence** row. A forward step that finds the fence is rejected instead of re-reserving stock or re-charging. |
| **Service is down or slow** | Status codes form a contract: `2xx` success, `409` business rejection (not retried), `5xx`/timeout transient (retried with exponential backoff and jitter, behind a circuit breaker). |
| **Outcome unknown** (retries exhausted after a timeout: did the charge happen?) | The step is treated as possibly done, so **it is compensated too**. Its refund is a safe no-op if the charge never happened. |
| **Compensation target is down** | The saga parks in `COMPENSATING`, and its lease doubles as a back-off timer (2 s → 60 s). It completes when the service returns, and only becomes `FAILED` (human needed) after 20 rounds. |
| **Event log disagrees with state** | Saga events are written in the same transaction as the state checkpoint (one multi-row insert), so the audit trail never records a step the state doesn't reflect. |

The result is at-least-once delivery made effectively-once by idempotent participants. That is the same contract as Stripe-style idempotency keys and Temporal-style durable execution, built here from Postgres primitives.

## How it's verified

The proof is in three scripts. Each finishes by checking the [business invariants](scripts/invariants.sql), which must all be 0.

- **[`scripts/verify_saga.ps1`](scripts/verify_saga.ps1):** 11 scenarios using fault injection (`POST /chaos` on each service):
  - each step rejecting
  - flaky rollbacks
  - payment blipping, and payment down then recovering
  - duplicate and conflicting idempotency keys
  - killing the orchestrator mid-step
- **[`scripts/multi_engine_test.ps1`](scripts/multi_engine_test.ps1):** starts a second engine, runs 2,000 orders across both, kills one mid-load, and checks that the survivor took over and nothing ran twice.
- **[`scripts/load_test.ps1`](scripts/load_test.ps1):** a C++ load generator ([tools/loadgen](tools/loadgen/main.cpp)) driving thousands of orders with random faults. It reports throughput, latency percentiles (from Postgres timestamps) and the invariants.
- **[`scripts/smoke_test.sh`](scripts/smoke_test.sh):** runs in **CI** against the Docker images (`.github/workflows/ci.yml`), with two engine replicas. It also stops one with `SIGTERM` mid-run and checks it shut down cleanly while its orders still completed.

The invariants catch: unbalanced journal entries, oversold or drifted stock, compensated orders still holding stock, money or a shipment, completed orders without a charge, and stuck sagas.

Building it this way turned up real bugs:
- A refund that never worked.
- A web-framework quirk that silently turned every `422` into a `500`, so business rejections were being retried.
- A header define that silently enabled TLS.
- Nagle + delayed-ACK stalls that cost up to 200 ms per call.
- A hard-coded port that let a second engine silently share port 8080 (Windows allowed both to bind).

The fixes and their measured effect are in [docs/benchmarks.md](docs/benchmarks.md).

## Run it

```bash
docker compose up --build                      # Postgres, Redis, 4 services, 2 orchestrators (:8080, :8090)
curl -i -X POST localhost:8080/api/v1/orders -H "Content-Type: application/json" \
     -H "Idempotency-Key: $(uuidgen)" -d @order.json        # -> 202 Accepted + Location
curl localhost:8080/api/v1/orders/<saga_id>                  # poll: STARTED -> RUNNING -> COMPLETED
curl localhost:8080/api/v1/events/<saga_id>                  # step-by-step audit trail
```

Fault injection: `CHAOS_ENABLED=1 docker compose up`, then
`curl -X POST localhost:8082/chaos -d '{"fail_rate":0.2}'` makes 20% of payment calls fail.

**Windows, without Docker:** build with CMake + Ninja (MinGW-w64 UCRT64), run `.\run_platform.ps1 -Chaos`, then `.\scripts\verify_saga.ps1`.

**Demo UI:** `cd frontend && npm install && npm run dev`, then open http://localhost:3000 (backend started with `-Chaos`). Pick what breaks (no stock, card declined, courier refuses, payment glitch, payment down), place an order, and watch each step run and roll back in plain language. Switch on *Internals* to see the raw saga events. With no backend reachable (e.g. a static host), the UI replays real runs recorded by `node scripts/record_demo.mjs`.

## API

| Endpoint | Purpose |
|---|---|
| `POST /api/v1/orders` | Accept an order: `202` + `Location`. Optional `Idempotency-Key` header. |
| `GET /api/v1/orders/{id}` | Saga state: status, current step, per-step results |
| `GET /api/v1/orders?status=COMPENSATED&limit=20` | List sagas |
| `GET /api/v1/events/{id}` | Event history of one saga |
| `GET /api/v1/dashboard/summary` | Count of sagas per status |
| `GET /api/v1/engines` | Orchestrator replicas: liveness, heartbeat age, orders each holds |
| `POST :808x/chaos` | Fault injection on a participant: `fail_rate`, `reject_rate`, `latency_ms`, `fail_next` |

## Stack

C++17 · Crow (HTTP server) · cpp-httplib (HTTP client) · PostgreSQL via libpqxx · Redis via redis-plus-plus (state cache) · nlohmann/json · spdlog · CMake · Docker Compose · GitHub Actions

```
saga-engine/      orchestrator: API, workers, leases, retries, compensation, event log
services/         inventory · payment (double-entry ledger) · shipping · notification
common/           config, Postgres client (connection per thread), HTTP client, circuit breaker, chaos, idempotency guards
scripts/          schema, seed, invariants, verification, load and smoke tests
tools/loadgen/    load generator
docs/             benchmarks
```

## Trade-offs and next steps

- **Shared Postgres instance.** Participants use separate schemas on one Postgres instance, which keeps local setup simple. Nothing in the protocol depends on this: each service only touches its own schema, so splitting into one database per service changes configuration, not code.
- **Commit-bound throughput.** About 10 commits per order is the ceiling. Batching checkpoints of several sagas into one commit is the next lever.
- **Notifications aren't compensatable.** You can't unsend an email, so notification runs last. A real system would publish it through an outbox to a broker.
- **A hung worker keeps its lease.** The heartbeat renews leases while the process lives, so a thread stuck forever (not crashed) would hold its order. A per-step deadline would release it.
- **Not production-hardened yet.** There is no auth, no TLS between services and no tracing; OpenTelemetry would be the first addition.
- **Next: generic sagas.** Steps are defined in C++ today. Loading saga definitions from JSON would turn this into a reusable workflow engine.
