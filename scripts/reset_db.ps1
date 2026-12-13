# Recreate the order_platform database from schema + seed (for clean test runs).
# Stop the services first (run_platform.ps1 -Stop); DROP ... WITH (FORCE) cuts any leftover connections.
$PgBin = if ($env:PG_BIN) { $env:PG_BIN } else { 'C:\Users\Public\dopp\pgbin\pgsql\bin' }
$env:PGPASSWORD = if ($env:DB_PASSWORD) { $env:DB_PASSWORD } else { 'dopp_dev' }
$psql = { & "$PgBin\psql.exe" -h 127.0.0.1 -U postgres -v ON_ERROR_STOP=1 -q @args }
& $psql -d postgres -c 'DROP DATABASE IF EXISTS order_platform WITH (FORCE)' -c 'CREATE DATABASE order_platform'
foreach ($f in 'init_db.sql', 'seed_data.sql') { & $psql -d order_platform -f (Join-Path $PSScriptRoot $f) | Out-Null }
Write-Host 'order_platform reset.'
