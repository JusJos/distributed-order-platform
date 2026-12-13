# DOPP local launcher (PowerShell). Usage:  .\run_platform.ps1        start everything
#                                           .\run_platform.ps1 -Stop  stop services (+ Redis)
#                                           .\run_platform.ps1 -Only saga-engine   (re)start one service
param([switch]$Stop, [switch]$Chaos, [string]$Only)
if ($Chaos) { $env:CHAOS_ENABLED = '1' }   # enables POST /chaos fault injection on participants

$Root   = $PSScriptRoot
$PgBin  = if ($env:PG_BIN)   { $env:PG_BIN }   else { 'C:\Users\Public\dopp\pgbin\pgsql\bin' }
$PgData = if ($env:PG_DATA)  { $env:PG_DATA }  else { 'C:\Users\Public\dopp\pgdata' }
$Redis  = if ($env:REDIS_DIR){ $env:REDIS_DIR }else { Join-Path $Root 'redis' }
$Logs   = Join-Path $Root 'logs'
$Svcs   = [ordered]@{
  'inventory-service'    = 'build\services\inventory'
  'payment-service'      = 'build\services\payment'
  'shipping-service'     = 'build\services\shipping'
  'notification-service' = 'build\services\notification'
  'saga-engine'          = 'build\saga-engine'
}

if ($Stop) {
  Get-Process ($Svcs.Keys + 'redis-server') -ErrorAction SilentlyContinue | Stop-Process -Force
  Write-Host 'Stopped DOPP services and Redis.'; return
}

# 12-factor config for every service (override any of these before running)
foreach ($kv in @{ DB_HOST='127.0.0.1'; DB_PORT='5432'; DB_NAME='order_platform'; DB_USER='postgres'; DB_PASSWORD='dopp_dev'; REDIS_HOST='127.0.0.1'; REDIS_PORT='6379'; SAGA_ENGINE_ID='engine-1' }.GetEnumerator()) {
  if (-not [Environment]::GetEnvironmentVariable($kv.Key)) { Set-Item "env:$($kv.Key)" $kv.Value }
}
# cmd.exe-free popen for PostgreSQL tools on machines where System32\cmd.exe is missing
if (-not (Test-Path $env:ComSpec)) { $env:ComSpec = 'C:\Windows\SysWOW64\cmd.exe' }
New-Item -ItemType Directory -Force $Logs | Out-Null
# runtime DLLs: MinGW (libstdc++ etc.) + libpq the services were linked against
$LibPq = if ($env:LIBPQ_DIR) { $env:LIBPQ_DIR } else { $PgBin }
$env:PATH = "C:\msys64\ucrt64\bin;$LibPq;$env:PATH"

Write-Host '[1/3] PostgreSQL'
$env:PGPASSWORD = $env:DB_PASSWORD
& "$PgBin\pg_isready.exe" -h 127.0.0.1 -p $env:DB_PORT -q
if ($LASTEXITCODE -ne 0) {
  Start-Process "$PgBin\pg_ctl.exe" -ArgumentList "-D `"$PgData`" -l `"$Logs\postgres.log`" -o `"-p $env:DB_PORT`" start" -WindowStyle Hidden
  for ($i = 0; $i -lt 20 -and $LASTEXITCODE -ne 0; $i++) { Start-Sleep -Milliseconds 500; & "$PgBin\pg_isready.exe" -h 127.0.0.1 -p $env:DB_PORT -q }
}

Write-Host '[2/3] Redis'
if (-not (Get-Process redis-server -ErrorAction SilentlyContinue)) {
  Start-Process (Join-Path $Redis 'redis-server.exe') -WorkingDirectory $Redis -WindowStyle Hidden `
    -RedirectStandardOutput "$Logs\redis.log" -RedirectStandardError "$Logs\redis.err.log"
}

Write-Host '[3/3] Services'
foreach ($name in $Svcs.Keys) {
  if ($Only -and $name -ne $Only) { continue }
  Get-Process $name -ErrorAction SilentlyContinue | Stop-Process -Force
  $dir = Join-Path $Root $Svcs[$name]
  Start-Process (Join-Path $dir "$name.exe") -WorkingDirectory $dir -WindowStyle Hidden `
    -RedirectStandardOutput "$Logs\$name.log" -RedirectStandardError "$Logs\$name.err.log"
  if ($name -eq 'notification-service' -and -not $Only) { Start-Sleep -Seconds 2 }  # participants up before the orchestrator
}

foreach ($p in 8080..8084) {   # wait up to ~20s per service for /health
  $ok = $false
  for ($i = 0; $i -lt 40 -and -not $ok; $i++) {
    try { $ok = (Invoke-WebRequest "http://127.0.0.1:$p/health" -UseBasicParsing -TimeoutSec 2).StatusCode -eq 200 }
    catch { Start-Sleep -Milliseconds 500 }
  }
  if ($ok) { Write-Host "  :$p  UP" } else { Write-Host "  :$p  DOWN  (see logs\)" -ForegroundColor Red }
}
