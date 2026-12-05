param(
    [Parameter(Mandatory=$true)][string]$Address,
    [Parameter(Mandatory=$true)][int]$Component,
    [string]$WorkDir = (Get-Location).Path
)
$ErrorActionPreference = 'Stop'
$pktmon = "$env:SystemRoot\System32\pktmon.exe"
$report = Join-Path $WorkDir 'pktmon-ip40-capture.txt'
$etl = Join-Path $WorkDir 'digibridge-ip40-headers.etl'
$pcap = Join-Path $WorkDir 'digibridge-ip40-headers.pcapng'
$ready = Join-Path $WorkDir 'pktmon-ip40-ready.txt'
$name = 'DigiBridge-TCI-header-capture'
if (Test-Path $ready) { throw 'Capture readiness marker already exists' }
if ((Test-Path $etl) -or (Test-Path $pcap) -or (Test-Path $report)) { throw 'Capture output already exists' }
'DigiBridge scoped packet-header capture' | Set-Content $report -Encoding UTF8
function Invoke-PktMon([string[]]$Arguments) {
    "pktmon $($Arguments -join ' ')" | Add-Content $report -Encoding UTF8
    $output = & $pktmon @Arguments 2>&1
    $result = $LASTEXITCODE
    $output | Out-File $report -Append -Encoding UTF8
    if ($result -ne 0) { throw "Packet Monitor failed ($result): $($Arguments -join ' ')" }
    return $output
}
$status = (Invoke-PktMon @('status')) -join "`n"
if ($status -notmatch 'Packet Monitor is not running') { throw 'An existing capture is active' }
$filters = (Invoke-PktMon @('filter', 'list')) -join "`n"
if ($filters -notmatch '(?m)^\s*None\s*$') { throw 'Existing packet filters must not be changed' }
$started = $false
$added = $false
try {
    Invoke-PktMon @('filter', 'add', $name, '-d', 'IPv4', '-t', 'TCP', '-i', $Address, '-p', '50001')
    $added = $true
    $ownedFilters = (Invoke-PktMon @('filter', 'list')) -join "`n"
    Invoke-PktMon @('start', '--capture', '--comp', "$Component", '--pkt-size', '40',
                   '--file-name', $etl, '--file-size', '64', '--log-mode', 'circular')
    $started = $true
    "READY $([DateTimeOffset]::UtcNow.ToString('O'))" | Set-Content $ready -Encoding UTF8
    Start-Sleep -Seconds 65
}
finally {
    if ($started) {
        Invoke-PktMon @('stop')
    }
    if ($added) {
        $currentFilters = (Invoke-PktMon @('filter', 'list')) -join "`n"
        if ($currentFilters -ne $ownedFilters) {
            throw 'Filters changed during capture; leaving them untouched'
        }
        Invoke-PktMon @('filter', 'remove')
    }
}
$conversion = (Invoke-PktMon @('etl2pcap', $etl, '--out', $pcap, '--component-id', "$Component")) -join "`n"
if ($conversion -notmatch 'Packets formatted:\s*[1-9][0-9]*') {
    throw 'Packet capture contains no packets; conversion is not diagnostic success'
}
'Capture converted and owned filter removed.' | Add-Content $report -Encoding UTF8
