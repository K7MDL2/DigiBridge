param(
    [string]$WorkDir = (Get-Location).Path
)
$ErrorActionPreference = 'Stop'
$report = Join-Path $WorkDir 'pktmon-inspect.txt'
if (Test-Path -LiteralPath $report) { throw 'Inspection report already exists' }
'DigiBridge read-only packet monitor inspection' | Set-Content $report -Encoding UTF8
foreach ($arguments in @(@('status'), @('filter', 'list'), @('list', '--all'))) {
    "pktmon $($arguments -join ' ')" | Add-Content $report -Encoding UTF8
    & "$env:SystemRoot\System32\pktmon.exe" @arguments 2>&1 | Out-File $report -Append -Encoding UTF8
    "Exit code: $LASTEXITCODE" | Add-Content $report -Encoding UTF8
    if ($LASTEXITCODE -ne 0) {
        throw "Packet Monitor inspection failed: $($arguments -join ' ')"
    }
}
