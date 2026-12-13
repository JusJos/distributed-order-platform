# Load test with failure injection: the numbers quoted in the README come from this script.
#   .\scripts\load_test.ps1                                   10,000 orders, max rate, 5% transient + 2% reject per call
#   .\scripts\load_test.ps1 -Orders 5000 -Rate 100            fixed arrival rate (latency below saturation)
# Resets the database, restarts the platform with chaos enabled, runs tools/loadgen, then reports
# outcomes, end-to-end latency (from Postgres timestamps), throughput and the business invariants.
param([int]$Orders = 10000, [int]$Threads = 32, [double]$Rate = 0,
      [double]$FailRate = 0.05, [double]$RejectRate = 0.02, [int]$Workers = 16, [int]$HttpThreads = 8, [int]$Warmup = 1000)
$ErrorActionPreference = 'Stop'
$Root  = Split-Path $PSScriptRoot -Parent
$PgBin = if ($env:PG_BIN) { $env:PG_BIN } else { 'C:\Users\Public\dopp\pgbin\pgsql\bin' }
$env:PGPASSWORD = if ($env:DB_PASSWORD) { $env:DB_PASSWORD } else { 'dopp_dev' }
$env:PATH = "C:\msys64\ucrt64\bin;$env:PATH"
function Invoke-Sql([string]$sql, [switch]$Raw) {
  if ($Raw) { & "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -tA -c $sql }
  else      { & "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -P footer=off -c $sql }
}
New-Item -ItemType Directory -Force (Join-Path $Root 'logs') | Out-Null
$Report = Join-Path $Root ("logs\load_{0:yyyyMMdd_HHmmss}.txt" -f (Get-Date))
function Out-Report { process { $_ | Tee-Object -FilePath $Report -Append } }

# 1. Clean slate: empty DB, stock that never runs out (rejections then come only from chaos).
& "$Root\run_platform.ps1" -Stop | Out-Null
& "$PSScriptRoot\reset_db.ps1" | Out-Null
Invoke-Sql "UPDATE inventory.stock_items SET quantity_on_hand = 1000000, quantity_reserved = 0" -Raw | Out-Null
$env:SAGA_WORKERS = "$Workers"; $env:HTTP_THREADS = "$HttpThreads"
& "$Root\run_platform.ps1" -Chaos | Out-Null

# 2. Fault injection on every participant call (compensations included).
$chaos = @{ fail_rate = $FailRate; reject_rate = $RejectRate; latency_ms = 0; fail_next = 0 } | ConvertTo-Json
foreach ($p in 8081..8084) { Invoke-RestMethod "http://127.0.0.1:$p/chaos" -Method Post -Body $chaos -ContentType 'application/json' | Out-Null }

"DOPP load test  $(Get-Date -Format s)" | Out-Report
"config: orders=$Orders threads=$Threads rate=$(if ($Rate) { "$Rate/s" } else { 'max' }) saga_workers=$Workers http_threads=$HttpThreads fail_rate=$FailRate reject_rate=$RejectRate (per participant call)" | Out-Report

# 3. Load.
$products = Invoke-Sql "SELECT string_agg(product_id::text, ',') FROM inventory.stock_items" -Raw
# Warm-up: services open their DB connections lazily (one per thread; a new Postgres backend
# process each on Windows). Run some load first and measure only what comes after it.
if ($Warmup -gt 0) {
  & "$Root\build\dopp-loadgen.exe" --orders $Warmup --threads $Threads --rate $(if ($Rate) { $Rate } else { 0 }) --products $products | Out-Null
}
$Since = Invoke-Sql "SELECT now()" -Raw
$inj0 = foreach ($p in 8081..8084) { Invoke-RestMethod "http://127.0.0.1:$p/chaos" }
"measuring sagas created after the $Warmup-order warm-up" | Out-Report
& "$Root\build\dopp-loadgen.exe" --orders $Orders --threads $Threads --rate $Rate --products $products | Out-Report

# 4. Report.
$inj = foreach ($p in 8081..8084) { Invoke-RestMethod "http://127.0.0.1:$p/chaos" }
$f = ($inj | Measure-Object injected_failures -Sum).Sum - ($inj0 | Measure-Object injected_failures -Sum).Sum
$r = ($inj | Measure-Object injected_rejections -Sum).Sum - ($inj0 | Measure-Object injected_rejections -Sum).Sum
"injected faults (measured run): $f transient (503), $r rejections (409)" | Out-Report
foreach ($p in 8081..8084) { Invoke-RestMethod "http://127.0.0.1:$p/chaos" -Method Post -Body '{}' -ContentType 'application/json' | Out-Null }

Invoke-Sql @"
SELECT COALESCE(status, 'ALL') AS outcome, count(*) AS sagas,
       round(percentile_cont(0.50) WITHIN GROUP (ORDER BY ms)::numeric) AS p50_ms,
       round(percentile_cont(0.95) WITHIN GROUP (ORDER BY ms)::numeric) AS p95_ms,
       round(percentile_cont(0.99) WITHIN GROUP (ORDER BY ms)::numeric) AS p99_ms,
       round(max(ms)::numeric) AS max_ms
FROM (SELECT status, extract(epoch FROM updated_at - created_at) * 1000 AS ms FROM saga.saga_instances WHERE created_at >= '$Since') t
GROUP BY ROLLUP(status) ORDER BY status NULLS LAST
"@ | Out-Report
Invoke-Sql @"
SELECT round(count(*) / extract(epoch FROM max(updated_at) - min(created_at))::numeric, 1) AS sagas_per_s,
       count(*) FILTER (WHERE (state->>'compensate_failed_step')::boolean) AS unknown_outcomes_undone,
       (SELECT count(*) FROM saga.saga_events WHERE event_type = 'COMPENSATION_DEFERRED' AND created_at >= '$Since') AS deferred_compensations,
       (SELECT count(*) FROM saga.saga_events WHERE event_type = 'SAGA_RESUMED' AND created_at >= '$Since') AS resumed
FROM saga.saga_instances WHERE created_at >= '$Since'
"@ | Out-Report

"invariants (all must be 0):" | Out-Report
& "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -P footer=off -f (Join-Path $PSScriptRoot 'invariants.sql') | Out-Report
$bad = Invoke-Sql "SELECT sum(violations) FROM ($((Get-Content (Join-Path $PSScriptRoot 'invariants.sql') -Raw) -replace ';\s*$','')) t" -Raw
if ([int]$bad) { "FAIL: $bad invariant violation(s)" | Out-Report; exit 1 }
"PASS: 0 invariant violations. Report: $Report" | Out-Report
