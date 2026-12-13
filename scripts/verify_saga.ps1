# End-to-end proof that every failure path ends consistent.
# Requires the platform running with CHAOS_ENABLED=1 (see run_platform.ps1 -Chaos).
# Orders are async (202 + poll), so each scenario keeps its fault injected until the saga is terminal.
$ErrorActionPreference = 'Stop'
$Root  = Split-Path $PSScriptRoot -Parent
$Api   = 'http://127.0.0.1:8080/api/v1/orders'
$PgBin = if ($env:PG_BIN) { $env:PG_BIN } else { 'C:\Users\Public\dopp\pgbin\pgsql\bin' }
$env:PGPASSWORD = if ($env:DB_PASSWORD) { $env:DB_PASSWORD } else { 'dopp_dev' }
$Ports = @{ inventory = 8081; payment = 8082; shipping = 8083; notification = 8084 }
$Terminal = 'COMPLETED', 'COMPENSATED', 'FAILED', 'TIMED_OUT'

function Set-Chaos([string]$svc, [double]$fail = 0, [double]$reject = 0, [int]$next = 0, [int]$latency = 0) {
  $body = @{ fail_rate = $fail; reject_rate = $reject; latency_ms = $latency; fail_next = $next } | ConvertTo-Json
  Invoke-RestMethod "http://127.0.0.1:$($Ports[$svc])/chaos" -Method Post -Body $body -ContentType 'application/json' | Out-Null
}
function Reset-Chaos { foreach ($s in $Ports.Keys) { Set-Chaos $s } }
function Invoke-Sql([string]$sql) { & "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -tA -c $sql }

function Submit-Order([int]$qty = 1, [string]$key = '') {
  $o = @{ customer_id = 'c0000000-0000-0000-0000-000000000001'; amount = 2499.00
          items = @(@{ product_id = 'b1000000-0000-0000-0000-000000000001'; quantity = $qty }) }
  $h = @{}; if ($key) { $h['Idempotency-Key'] = $key }
  try {
    $r = Invoke-WebRequest $Api -Method Post -Body ($o | ConvertTo-Json -Depth 4) -ContentType 'application/json' -Headers $h -UseBasicParsing
    [pscustomobject]@{ Code = [int]$r.StatusCode; Id = ($r.Content | ConvertFrom-Json).saga_id }
  } catch [System.Net.WebException] {
    [pscustomobject]@{ Code = [int]$_.Exception.Response.StatusCode; Id = $null }
  }
}
# Poll the saga until $until holds (default: terminal status) or the timeout passes.
function Wait-Saga([string]$id, [int]$timeoutSec = 60, [scriptblock]$until = { $_.status -in $Terminal }) {
  $deadline = (Get-Date).AddSeconds($timeoutSec)
  do {
    $s = Invoke-RestMethod "$Api/$id"
    if (@($s | Where-Object $until).Count) { return $s }
    Start-Sleep -Milliseconds 200
  } while ((Get-Date) -lt $deadline)
  $s
}

$results = @()
function Add-Result([string]$name, [string]$expect, [string]$got) {
  $script:results += [pscustomobject]@{ Scenario = $name; Expected = $expect; Got = $got; Pass = ($got -eq $expect) }
}
function Test-Case([string]$name, [string]$expect, [scriptblock]$setup, [int]$qty = 1) {
  Reset-Chaos; & $setup
  $s = Wait-Saga (Submit-Order $qty).Id
  # "+undo" = the failed step itself was compensated (UNKNOWN outcome). A clean 409 rejection must not need it.
  Add-Result $name $expect ("$($s.status)" + $(if ($s.compensate_failed_step) { "+undo" } else { "" }))
}

# --- failure paths -------------------------------------------------------------------------
Test-Case 'Happy path'                           'COMPLETED'   {}
Test-Case 'Out of stock (inventory rejects)'     'COMPENSATED' {} 100000000   # more than any restock
Test-Case 'Payment declined'                     'COMPENSATED' { Set-Chaos payment -reject 1 }
Test-Case 'Shipping rejects'                     'COMPENSATED' { Set-Chaos shipping -reject 1 }
Test-Case 'Notification rejects (last step)'     'COMPENSATED' { Set-Chaos notification -reject 1 }
Test-Case 'Shipping rejects + flaky rollbacks'   'COMPENSATED' { Set-Chaos shipping -reject 1; Set-Chaos payment -next 2; Set-Chaos inventory -next 2 }
Test-Case 'Payment blips twice (retry recovers)' 'COMPLETED'   { Set-Chaos payment -next 2 }

# Payment down: charge outcome is UNKNOWN, so the refund must run too, but payment is still down.
# The saga parks in COMPENSATING (lease = back-off timer) and finishes once payment recovers.
Reset-Chaos; Set-Chaos payment -fail 1
$id = (Submit-Order).Id
$parked = Wait-Saga $id 30 { $_.compensation_rounds -ge 1 }
Reset-Chaos
$s = Wait-Saga $id 90
Add-Result 'Payment down: parks, compensates on recovery' 'COMPENSATING>COMPENSATED|undo-failed-step' `
  "$($parked.status)>$($s.status)|$(if ($s.compensate_failed_step) { 'undo-failed-step' } else { 'skip-failed-step' })"

# --- idempotency ---------------------------------------------------------------------------
Reset-Chaos
$key = [guid]::NewGuid().ToString()
$a = Submit-Order -key $key
$b = Submit-Order -key $key
$s = Wait-Saga $a.Id
$charges = Invoke-Sql "SELECT count(*) FROM ledger.journal_entries WHERE reference_id = '$($a.Id)'"
Add-Result 'Same Idempotency-Key twice' '202/200 same saga, COMPLETED, 1 charge' `
  ("{0}/{1} {2} saga, {3}, {4} charge" -f $a.Code, $b.Code, $(if ($a.Id -eq $b.Id) { 'same' } else { 'DIFFERENT' }), $s.status, $charges)
Add-Result 'Same key, different body' '409' (Submit-Order -qty 2 -key $key).Code

# --- crash recovery ------------------------------------------------------------------------
# Kill the engine while the shipping call is in flight; the restarted engine must resume the
# saga from its last checkpoint and re-deliver the shipping step without duplicating anything.
Reset-Chaos; Set-Chaos shipping -latency 4000
$id = (Submit-Order).Id
$null = Wait-Saga $id 30 { $_.status -eq 'RUNNING' -and $_.current_step_index -ge 2 }
Start-Sleep -Milliseconds 800
Get-Process saga-engine | Stop-Process -Force
& (Join-Path $Root 'run_platform.ps1') -Only saga-engine | Out-Null
$s = Wait-Saga $id 60
$counts = Invoke-Sql ("SELECT (SELECT count(*) FROM saga.saga_events WHERE saga_id = '$id' AND event_type = 'SAGA_RESUMED') || '/' ||" +
  " (SELECT count(*) FROM ledger.journal_entries WHERE reference_id = '$id') || '/' ||" +
  " (SELECT count(*) FROM inventory.stock_reservations WHERE order_id = '$id') || '/' ||" +
  " (SELECT count(*) FROM shipping.shipments WHERE order_id = '$id')")
Add-Result 'Engine killed mid-step (resumed/charges/reservations/shipments)' 'COMPLETED 1/1/1/1' "$($s.status) $counts"
Reset-Chaos

$results | Format-Table -AutoSize -Wrap
Write-Host 'Invariants (all must be 0):'
& "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -P footer=off -f (Join-Path $PSScriptRoot 'invariants.sql')
$bad = (& "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -d order_platform -tA -c "SELECT sum(violations) FROM ($(Get-Content (Join-Path $PSScriptRoot 'invariants.sql') -Raw | ForEach-Object { $_ -replace ';\s*$','' })) t")
$failed = @($results | Where-Object { -not $_.Pass }).Count
if ($failed -or [int]$bad) { Write-Host "FAIL: $failed scenario(s), $bad invariant violation(s)" -ForegroundColor Red; exit 1 }
Write-Host 'PASS: all scenarios ended consistent' -ForegroundColor Green
