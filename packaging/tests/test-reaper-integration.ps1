# Behaviour tests for packaging/windows/reaper-integration.ps1.
#
# The script is the only place that copies the extension into a user's REAPER folder and edits
# __startup.lua, both from the MSI's deferred custom action and by hand. Every case below runs against
# a throw-away REAPER tree under the temp folder: never the operator's own %APPDATA%\REAPER.
param([string]$Extension = '')
$ErrorActionPreference = 'Stop'
$Repo = (Resolve-Path "$PSScriptRoot/../..").Path
$Script = "$PSScriptRoot/../windows/reaper-integration.ps1"
if (!(Test-Path $Script -PathType Leaf)) { throw "Missing $Script" }
if (!$Extension) {
    # Any file stands in for the DLL: the script moves bytes and never reads them.
    $Extension = Join-Path ([IO.Path]::GetTempPath()) ('reasonicator-fixture-' + [guid]::NewGuid() + '.dll')
    [IO.File]::WriteAllBytes($Extension, [byte[]](1..64))
    $RemoveFixture = $true
}
$Failures = 0
function Check([string]$Name, [scriptblock]$Test) {
    try { & $Test; Write-Host "PASS: $Name" }
    catch { $script:Failures++; Write-Host "FAIL: $Name -- $($_.Exception.Message)" }
}
function Invoke-Integration([string]$Root, [string]$Action) {
    # The script runs in this process, so its failure is $? rather than $LASTEXITCODE.
    $output = & $Script -Action $Action -ReaperRoot $Root -Source $Extension 2>&1
    if (!$?) { throw "$Action failed: $($output -join ' ')" }
    return ($output -join "`n")
}
function New-Tree([string]$Name) {
    $root = Join-Path $env:TEMP ((('reasonicator-test-' + $Name + '-') + [guid]::NewGuid()).Replace(' ', '-'))
    New-Item -ItemType Directory -Force "$root/REAPER/Scripts" | Out-Null
    return "$root/REAPER"
}
$Cases = @()
try {
    Check 'a user startup script keeps its content and ending, and gets one backup' {
        $reaper = New-Tree 'keep'
        $Cases += $reaper
        $original = "-- my own scripts`nreaper.ShowConsoleMsg('hi')`n"
        [IO.File]::WriteAllText("$reaper/Scripts/__startup.lua", $original, (New-Object Text.UTF8Encoding($false)))
        $result = Invoke-Integration $reaper 'Install'
        if ($result -notmatch 'state=installed') { throw "unexpected output: $result" }
        $text = [IO.File]::ReadAllText("$reaper/Scripts/__startup.lua")
        if (!$text.StartsWith($original)) { throw 'the original lines were not kept first' }
        if ($text -notmatch '(?m)^-- ReaSonicator startup begin') { throw 'the block is not on its own line' }
        if ($text -match "`r`n") { throw 'a CRLF block was appended to an LF file' }
        if (!(Test-Path "$reaper/Scripts/__startup.lua.bak" -PathType Leaf)) { throw 'no backup of the original' }
        if ([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua.bak") -ne $original) { throw 'the backup is not the original' }
        if (!(Test-Path "$reaper/UserPlugins/reaper_reasonicator.dll" -PathType Leaf)) { throw 'the extension was not copied' }
    }
    Check 'installing twice adds one block and never a second backup' {
        $reaper = New-Tree 'idempotent'
        $Cases += $reaper
        $original = "-- mine`r`n"
        [IO.File]::WriteAllText("$reaper/Scripts/__startup.lua", $original)
        $null = Invoke-Integration $reaper 'Install'
        $first = [IO.File]::ReadAllText("$reaper/Scripts/__startup.lua")
        [IO.File]::WriteAllText("$reaper/Scripts/__startup.lua.bak", "sentinel backup")
        $second = Invoke-Integration $reaper 'Install'
        if ($second -notmatch 'block=present') { throw "second install reported: $second" }
        if ([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua") -ne $first) { throw 'the file changed on a repeat install' }
        if ([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua.bak") -ne 'sentinel backup') { throw 'the existing backup was overwritten' }
    }
    Check 'uninstall removes the copy and exactly the block' {
        $reaper = New-Tree 'uninstall'
        $Cases += $reaper
        $original = "-- my own scripts`nreaper.ShowConsoleMsg('hi')`n"
        [IO.File]::WriteAllText("$reaper/Scripts/__startup.lua", $original, (New-Object Text.UTF8Encoding($false)))
        $null = Invoke-Integration $reaper 'Install'
        $result = Invoke-Integration $reaper 'Uninstall'
        if ($result -notmatch 'state=removed dll,block') { throw "unexpected output: $result" }
        if ((Test-Path "$reaper/UserPlugins/reaper_reasonicator.dll")) { throw 'the extension copy survived uninstall' }
        $text = [IO.File]::ReadAllText("$reaper/Scripts/__startup.lua")
        if ($text -ne $original) { throw "the script was not restored: [$text]" }
        if ([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua.bak") -ne $original) { throw 'the backup was disturbed' }
        $again = Invoke-Integration $reaper 'Uninstall'
        if ($again -notmatch 'state=not-installed') { throw "second uninstall reported: $again" }
    }
    Check 'a missing Scripts folder is created, and the block is removed with it' {
        $reaper = New-Tree 'noscripts'
        $Cases += $reaper
        Remove-Item "$reaper/Scripts" -Recurse -Force
        $null = Invoke-Integration $reaper 'Install'
        if (!(Test-Path "$reaper/Scripts/__startup.lua" -PathType Leaf)) { throw 'no startup script was created' }
        if (!(Test-Path "$reaper/UserPlugins/reaper_reasonicator.dll")) { throw 'no UserPlugins copy' }
        $null = Invoke-Integration $reaper 'Uninstall'
        if ((Test-Path "$reaper/UserPlugins/reaper_reasonicator.dll")) { throw 'the copy survived' }
        if (([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua")).Contains('ReaSonicator startup')) { throw 'the block survived' }
    }
    Check 'a REAPER folder that does not exist is reported, not created' {
        $reaper = Join-Path $env:TEMP (('reasonicator-absent-' + [guid]::NewGuid()).Replace(' ', '-'))
        $result = Invoke-Integration $reaper 'Install'
        if ($result -notmatch 'state=reaper-not-found') { throw "unexpected output: $result" }
        if (Test-Path $reaper) { throw 'the script created a REAPER folder' }
    }
    Check 'a block without its end marker is never edited' {
        $reaper = New-Tree 'broken'
        $Cases += $reaper
        $broken = "-- mine`n-- ReaSonicator startup begin`nreaper.ShowConsoleMsg('x')`n"
        [IO.File]::WriteAllText("$reaper/Scripts/__startup.lua", $broken)
        New-Item -ItemType Directory -Force "$reaper/UserPlugins" | Out-Null
        [IO.File]::WriteAllText("$reaper/UserPlugins/reaper_reasonicator.dll", 'stale')
        $result = Invoke-Integration $reaper 'Uninstall'
        if ([IO.File]::ReadAllText("$reaper/Scripts/__startup.lua") -ne $broken) { throw 'the half-written block was rewritten' }
        if ($result -notmatch 'startup-block-end-missing') { throw "no warning was reported: $result" }
        if ((Test-Path "$reaper/UserPlugins/reaper_reasonicator.dll")) { throw 'the copy was not removed' }
    }
    Check 'status reports each part without changing anything' {
        $reaper = New-Tree 'status'
        $Cases += $reaper
        $before = Invoke-Integration $reaper 'Status'
        if ($before -notmatch 'reaper=True dll=False block=False') { throw "empty tree: $before" }
        $null = Invoke-Integration $reaper 'Install'
        $after = Invoke-Integration $reaper 'Status'
        if ($after -notmatch 'reaper=True dll=True block=True') { throw "installed tree: $after" }
        if (Test-Path "$reaper/Scripts/__startup.lua.bak") { throw 'status created a backup' }
    }
} finally {
    foreach ($case in $Cases) { if (Test-Path $case) { Remove-Item (Split-Path $case) -Recurse -Force } }
    if ($RemoveFixture -and (Test-Path $Extension)) { Remove-Item $Extension -Force }
}
if ($Failures -ne 0) { Write-Host "$Failures check(s) failed"; exit 1 }
Write-Host 'PASS: ReaSonicator integration script'
