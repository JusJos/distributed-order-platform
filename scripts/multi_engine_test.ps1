# Two engines, one shared Postgres queue; one engine is killed (no cleanup) mid-load.
# Passes when every order settles, the survivor took over the dead engine's in-flight sagas,
# nothing ran twice (one charge/reservation/shipment per order) and all invariants are 0.
# Requires the platform running with chaos:  .\run_platform.ps1 -Chaos   (engine-1 on :8080)
#   .\scripts\multi_engine_test.ps1 [-Orders 2000] [-Rate 150] [-KillAfter 5] [-ShippingLatencyMs 150] [-FailRate 0.1]
param([int]$Orders = 2000, [int]$Rate = 150, [int]$KillAfter = 5, [int]$ShippingLatencyMs = 150, [double]$FailRate = 0.1)
$ErrorActionPreference = 'Stop'
$Root  = Split-Path $PSScriptRoot -Parent
$PgBin = if ($env:PG_BIN) { $env:PG_BIN } else { 'C:\Users\Public\dopp\pgbin\pgsql\bin' }
$env:PGPASSWORD = if ($env:DB_PASSWORD) { $env:DB_PASSWORD } else { 'dopp_dev' }
$env:PATH = "C:\msys64\ucrt64\bin;$PgBin;$env:PATH"
function Invoke-Sql([string]$sql) { (& "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -tA -c $sql) -join "`n" }
function Set-Chaos([int]$port, [hashtable]$cfg) {
  $body = @{ fail_rate = 0; reject_rate = 0; latency_ms = 0; fail_next = 0 }
  foreach ($k in $cfg.Keys) { $body[$k] = $cfg[$k] }
  $body = $body | ConvertTo-Json -Compress
  Invoke-RestMethod "http://127.0.0.1:$port/chaos" -Method Post -Body $body -ContentType 'application/json' | Out-Null
}

# Second engine: same binary and database, its own id and port.
$exe = Join-Path $Root 'build\saga-engine\saga-engine.exe'
$env:SAGA_ENGINE_ID = 'engine-2'; $env:SERVICE_PORT = '8090'; $env:SAGA_WORKERS = '4'
$e2 = Start-Process $exe -WorkingDirectory (Split-Path $exe) -WindowStyle Hidden -PassThru `
  -RedirectStandardOutput "$Root\logs\saga-engine-2.log" -RedirectStandardError "$Root\logs\saga-engine-2.err.log"
Remove-Item env:SAGA_ENGINE_ID, env:SERVICE_PORT, env:SAGA_WORKERS
for ($i = 0; $i -lt 40; $i++) { try { Invoke-RestMethod http://127.0.0.1:8090/health | Out-Null; break } catch { Start-Sleep -Milliseconds 500 } }
$engines = Invoke-RestMethod http://127.0.0.1:8080/api/v1/engines   # assign first: PS 5 pipes a JSON array as one object
$alive = @($engines | Where-Object alive | ForEach-Object engine_id)
Write-Host "Engines alive: $($alive -join ', ')"
if ($alive.Count -lt 2) { Stop-Process -Id $e2.Id -Force -ErrorAction SilentlyContinue; throw 'engine-2 did not register' }

# Keep sagas in flight (slow courier) with some payment failures, and enough stock for the run.
Set-Chaos 8083 @{ latency_ms = $ShippingLatencyMs }
Set-Chaos 8082 @{ fail_rate = $FailRate }
Invoke-Sql "UPDATE inventory.stock_items SET quantity_on_hand = quantity_reserved + 1000000" | Out-Null
$since = Invoke-Sql "SELECT to_char(clock_timestamp(), 'YYYY-MM-DD HH24:MI:SS.US')"
$products = Invoke-Sql "SELECT string_agg(product_id::text, ',') FROM inventory.stock_items"

# Load goes through engine-1's API; both engines' workers drain the shared queue.
$load = Start-Job -ArgumentList "$Root\build\dopp-loadgen.exe", $Orders, $Rate, $products -ScriptBlock {
  param($lg, $n, $r, $p) & $lg --orders $n --threads 32 --rate $r --products $p --drain-timeout 300 2>&1 }
Start-Sleep -Seconds $KillAfter
$inflight = Invoke-Sql "SELECT count(*) FROM saga.saga_instances WHERE split_part(lease_owner, '/', 1) = 'engine-2' AND status IN ('STARTED','RUNNING','COMPENSATING') AND lease_expires_at > now()"
Stop-Process -Id $e2.Id -Force   # crash: no graceful shutdown, leases left behind
$killedAt = Invoke-Sql "SELECT to_char(clock_timestamp(), 'YYYY-MM-DD HH24:MI:SS.US')"
Write-Host "Killed engine-2 with $inflight saga(s) in flight; waiting for the run to settle..."
$out = Receive-Job $load -Wait -AutoRemoveJob
Set-Chaos 8083 @{}; Set-Chaos 8082 @{}

$w = "created_at >= '$since'"
Write-Host "`n--- loadgen ---"; $out | Select-Object -Last 6 | ForEach-Object { Write-Host "  $_" }
Write-Host "`n--- results ---"
$status = Invoke-Sql "SELECT string_agg(status || '=' || n, '  ') FROM (SELECT status, count(*) n FROM saga.saga_instances WHERE $w GROUP BY 1 ORDER BY 1) t"
$owners = Invoke-Sql "SELECT string_agg(o || '=' || n, '  ') FROM (SELECT split_part(lease_owner, '/', 1) o, count(*) n FROM saga.saga_instances WHERE $w GROUP BY 1 ORDER BY 1) t"
$takeover = Invoke-Sql ("SELECT count(DISTINCT e.saga_id) || ' saga(s), last one ' || coalesce(round(extract(epoch FROM max(e.created_at) - '$killedAt'::timestamptz)::numeric, 1), 0) || 's after the kill' " +
  "FROM saga.saga_events e JOIN saga.saga_instances s USING (saga_id) WHERE s.$w AND e.event_type = 'SAGA_RESUMED' AND e.created_at > '$killedAt' AND e.payload->>'worker' LIKE 'engine-1/%'")
$open = [int](Invoke-Sql "SELECT count(*) FROM saga.saga_instances WHERE $w AND status IN ('STARTED','RUNNING','COMPENSATING')")
# A step that ran twice shows up as a second reservation/shipment, or a completed order without exactly one of each.
$dupes = [int](Invoke-Sql ("SELECT count(*) FROM (SELECT s.status, " +
  "(SELECT count(*) FROM ledger.journal_entries j WHERE j.reference_id = s.saga_id::text) c, " +
  "(SELECT count(*) FROM inventory.stock_reservations r WHERE r.order_id = s.saga_id) r, " +
  "(SELECT count(*) FROM shipping.shipments h WHERE h.order_id = s.saga_id) h " +
  "FROM saga.saga_instances s WHERE s.$w) t WHERE r > 1 OR h > 1 OR (status = 'COMPLETED' AND (c <> 1 OR r <> 1 OR h <> 1))"))
$bad = [int](Invoke-Sql "SELECT sum(violations) FROM ($((Get-Content (Join-Path $PSScriptRoot 'invariants.sql') -Raw) -replace ';\s*$','')) t")
Write-Host "  Final status        $status"
Write-Host "  Finished by engine  $owners"
Write-Host "  Taken over          $takeover"
Write-Host "  Still open          $open"
Write-Host "  Ran twice           $dupes"
Write-Host "  Invariant failures  $bad"
$ok = ($open -eq 0) -and ($dupes -eq 0) -and ($bad -eq 0) -and ([int]$inflight -eq 0 -or $takeover -notmatch '^0 ')
if ($ok) { Write-Host "`nPASS: engine-2 died mid-load; engine-1 finished its work, nothing lost or duplicated" -ForegroundColor Green }
else { Write-Host "`nFAIL" -ForegroundColor Red; exit 1 }
