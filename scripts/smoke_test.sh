#!/usr/bin/env bash
# End-to-end smoke test against a running stack (docker compose up). Used by CI.
# The full failure-injection suite is scripts/verify_saga.ps1; load test is scripts/load_test.ps1.
set -euo pipefail
API=${API:-http://localhost:8080/api/v1/orders}
PSQL=${PSQL:-"docker compose exec -T postgres psql -U dopp -d order_platform -tA"}

order() {   # order <quantity> [idempotency-key]
  curl -sS -X POST "$API" -H 'Content-Type: application/json' ${2:+-H "Idempotency-Key: $2"} \
    -d "{\"customer_id\":\"c0000000-0000-0000-0000-000000000001\",\"amount\":49.99,\"items\":[{\"product_id\":\"b1000000-0000-0000-0000-000000000001\",\"quantity\":$1}]}"
}
wait_terminal() {   # orders are async (202): poll until a terminal status
  for _ in $(seq 1 100); do
    s=$(curl -sS "$API/$1" | jq -r .status)
    case $s in COMPLETED|COMPENSATED|FAILED|TIMED_OUT) echo "$s"; return;; esac
    sleep 0.3
  done
  echo TIMEOUT
}
fail=0
check() { if [ "$2" == "$3" ]; then echo "PASS  $1"; else echo "FAIL  $1: expected $2, got $3"; fail=1; fi; }

id=$(order 1 | jq -r .saga_id)
check "happy path completes" COMPLETED "$(wait_terminal "$id")"

id=$(order 99999 | jq -r .saga_id)
check "out of stock is compensated" COMPENSATED "$(wait_terminal "$id")"

key=$(cat /proc/sys/kernel/random/uuid)
a=$(order 1 "$key" | jq -r .saga_id)
b=$(order 1 "$key" | jq -r .saga_id)
check "same Idempotency-Key returns the same saga" "$a" "$b"
check "that saga completes" COMPLETED "$(wait_terminal "$a")"
check "and charges exactly once" 1 "$($PSQL -c "SELECT count(*) FROM ledger.journal_entries WHERE reference_id = '$a'")"
code=$(curl -s -o /dev/null -w '%{http_code}' -X POST "$API" -H 'Content-Type: application/json' \
  -H "Idempotency-Key: $key" -d '{"customer_id":"someone-else","items":[]}')
check "same key with a different body is refused" 409 "$code"

# Two orchestrator replicas share one queue. Orders sent to engine-2 must finish even though
# engine-2 is then stopped (SIGTERM): it completes in-flight work, deregisters, engine-1 covers the rest.
ENGINES=http://localhost:8080/api/v1/engines
check "two engines alive" 2 "$(curl -sS $ENGINES | jq '[.[] | select(.alive)] | length')"
ids=(); for _ in $(seq 1 20); do ids+=("$(API=http://localhost:8090/api/v1/orders order 1 | jq -r .saga_id)"); done
docker compose stop -t 30 saga-engine-2 >/dev/null 2>&1
check "engine-2 shut down gracefully" 1 "$(docker compose logs saga-engine-2 | grep -c 'stopped cleanly')"
check "engine-2 deregistered" 1 "$(curl -sS $ENGINES | jq 'length')"
ok=0; for id in "${ids[@]}"; do [ "$(wait_terminal "$id")" == COMPLETED ] && ok=$((ok + 1)); done
check "all 20 orders sent to engine-2 completed" 20 "$ok"

violations=$($PSQL -c "SELECT sum(violations) FROM ($(sed 's/;[[:space:]]*$//' scripts/invariants.sql)) t")
check "business invariants hold" 0 "$violations"
exit $fail
