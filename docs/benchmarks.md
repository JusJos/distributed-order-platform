# Benchmarks

All five services, Postgres 17 and Redis on one laptop: AMD Ryzen 7 4800H (8 cores / 16 threads), 8 GB RAM, NVMe SSD, Windows 11.
Postgres runs with `fsync=on` and `synchronous_commit=on`, so every acknowledged write is durable.
Engine settings: 48 saga workers and 16 HTTP threads per service.
Reproduce with `scripts/load_test.ps1`; the parameters for each run are listed with it.

## Results

| Run | Orders | Load | Faults injected | Outcome | End-to-end latency | Invariant violations |
|---|---|---|---|---|---|---|
| Max throughput under faults | 10,000 | as fast as possible (32 clients) | 20% of participant calls: 7,052 × 503 + 2,280 × 409 | 7,841 completed, 2,159 compensated; **130 sagas/s** | queue-dominated (overload) | **0** |
| Latency, no faults | 3,000 | 100 orders/s | none | 3,000 completed | **p50 51 ms · p95 62 ms · p99 72 ms** | **0** |
| Latency under faults | 6,000 | 100 orders/s | 20% of participant calls: 4,345 × 503 + 1,451 × 409 | 4,627 completed, 1,373 compensated | **p50 167 ms · p95 547 ms · p99 938 ms** | **0** |

Notes:
- **"20% of participant calls"** means every call to inventory, payment, shipping and notification, compensations included, has a 15% chance of an HTTP 503 and a 5% chance of an HTTP 409 rejection.
- **Submit latency** (`POST /orders` → 202) at 100 orders/s is p50 7 ms and p99 14 ms. Orders are durable at that point and execute asynchronously.
- **End-to-end** means from the order being accepted to its terminal state, measured from Postgres timestamps. Each latency run starts with a 1,000-order warm-up, and only orders after it are measured.
- **Unknown outcomes.** In the 10k run, 73 sagas exhausted their retries with the outcome unknown. The engine compensated the uncertain step as well, and the ledger still balanced.

### Invariants checked after every run ([scripts/invariants.sql](../scripts/invariants.sql))

Every check below must return 0:
- every journal entry balances (debits = credits)
- no product has more stock reserved than on hand
- each product's reserved counter matches its pending reservations
- a compensated order holds no stock, no posted charge and no active shipment
- every completed order has a posted charge
- no saga is stuck in a non-terminal state

## What moved the numbers

Under the same 5% + 2% fault mix, throughput went from 80 to 135 sagas/s. Going from 16 to 48 workers on its own added only ~6%; the rest came from:

| Change | Effect |
|---|---|
| Keep-alive HTTP connections, one per worker thread per service | Stopped ephemeral-port churn from a new TCP connection per call |
| `TCP_NODELAY` on the HTTP client | cpp-httplib writes headers and body separately, so Nagle + delayed ACK added up to about 200 ms to calls |
| Saga events written in the same transaction as the state checkpoint (one multi-row insert) | Commits per saga roughly halved. The event log can no longer disagree with the saga state. |
| Checkpoints per saga cut from 6 to 4: RUNNING is written with the first step, and the last step with COMPLETED | Fewer WAL flushes. A crash in between only re-runs an idempotent step. |
| Postgres WAL tuning (`wal_buffers`, `max_wal_size`, `wal_compression`, `shared_buffers`) | Fewer `WALWrite` lock waits. Durability settings unchanged. |

**The bottleneck now is Postgres commit throughput.** A saga needs about 10 durable commits (submit, claim, 4 checkpoints, 3 participant transactions), so on this machine roughly 1,300 commits/s caps throughput at ~130 sagas/s. Adding more workers makes no difference. The next steps would be:
- batch the checkpoints of several sagas into one commit, or
- move participants to their own databases, as they would be in production.

## Failover: two engines, one killed

`scripts/multi_engine_test.ps1`: engine-1 and engine-2 (4 workers each) share one Postgres queue. 2,000 orders at 150/s through engine-1's API, courier slowed to 150 ms and 10% of payment calls failing, so orders are in flight when engine-2 is killed (`Stop-Process -Force`, no cleanup) 5 s in.

| | |
|---|---|
| Final status | 1,999 COMPLETED, 1 COMPENSATED (payment outcome unknown after retries) |
| Finished by | engine-1: 1,986 · engine-2: 14 (before it died) |
| In flight on engine-2 when killed | 4 |
| Taken over by engine-1 | 4, the last 14.9 s after the kill (lease 15 s) |
| Still open / ran twice / invariant violations | 0 / 0 / 0 |

Takeover time is bounded by the lease. Leases can be short because the engine heartbeat (every 2 s) renews the leases of orders it is executing, so a slow step never loses its lease while its engine is alive.
