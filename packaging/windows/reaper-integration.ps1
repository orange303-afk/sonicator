# ReaSonicator: the REAPER side of the extension's installation.
#
# The MSI carries reaper_reasonicator.dll under SONICATOR\REAPER and runs this script from a deferred,
# impersonated custom action, so the copy lands in the installing user's own REAPER folder rather than
# in the SYSTEM profile. The same script runs by hand when the automatic step was skipped: a silent
# install has no user context, and a REAPER installed after SONICATOR was not there to find. It is
# also the single place that owns the __startup.lua block and its markers.
#
#   -Action Install       copy the extension into UserPlugins (and optionally add the startup block)
#   -Action Uninstall     remove the copy and any startup block; the rest of the file stays
#   -Action RemoveStartup remove only the startup block; keep the extension copy
#   -Action Status        report what is there; changes nothing
#
# Exit code 0 means "nothing went wrong", including "REAPER is not installed for this user": that is a
# state to report, not an installer failure. A non-zero exit means a real error.
param(
    [ValidateSet('Install', 'Uninstall', 'RemoveStartup', 'Status')][string]$Action = 'Status',
    # Tests pass their own tree; the MSI and the application leave it to the running user.
    [string]$ReaperRoot = '',
    # The packaged layout keeps them next to this script, which is also the manual-copy layout.
    [string]$Source = '',
    # Opt-in: add the marked auto-open block to Scripts\__startup.lua.
    [switch]$AddStartup,
    # Marker file deployed by the optional MSI startup feature.
    [string]$StartupMarker = ''
)
$ErrorActionPreference = 'Stop'
function New-Utf8NoBom() { return New-Object System.Text.UTF8Encoding($false) }

$BeginMarker = '-- ReaSonicator startup begin'
$EndMarker = '-- ReaSonicator startup end'
# REAPER runs the Action List command by its registered name, so the block keeps working when REAPER
# renumbers commands; without the extension loaded the lookup returns 0 and the block does nothing.
$StartupBlock = @"
$BeginMarker
-- Added by the SONICATOR installer: opens the browser when REAPER starts. Delete this block to stop
-- that and keep the rest of the file. The extension itself loads from UserPlugins on its own.
local function reasonicator_show_browser()
  local command = reaper.NamedCommandLookup("_REASONICATOR_SHOW")
  if command == 0 then command = reaper.NamedCommandLookup("_REASONICATOR_BROWSER") end
  if command ~= 0 then reaper.Main_OnCommand(command, 0) end
end
reaper.defer(reasonicator_show_browser)
$EndMarker
"@

if (!$ReaperRoot) { $ReaperRoot = Join-Path ([Environment]::GetFolderPath('ApplicationData')) 'REAPER' }
if (!$Source) { $Source = Join-Path $PSScriptRoot 'reaper_reasonicator.dll' }
$UserPlugins = Join-Path $ReaperRoot 'UserPlugins'
$InstalledDll = Join-Path $UserPlugins 'reaper_reasonicator.dll'
$StartupScript = Join-Path $ReaperRoot 'Scripts/__startup.lua'
$StartupBackup = "$StartupScript.bak"

function Read-Text([string]$Path) { return [IO.File]::ReadAllText($Path) }
function Write-Text([string]$Path, [string]$Text) {
    [IO.File]::WriteAllText($Path, $Text, (New-Utf8NoBom))
}
# Appending a CRLF block to an LF file would mix endings in a script the user reads and edits, so the
# block takes the file's own ending and a file without one starts with CRLF (REAPER on Windows).
function Get-LineEnding([string]$Text) {
    if ($Text -and $Text.Contains("`r`n")) { return "`r`n" }
    if ($Text -and $Text.Contains("`n")) { return "`n" }
    return "`r`n"
}
function Get-StartupBlockText([string]$Text) { return ($StartupBlock -replace "`r`n", (Get-LineEnding $Text)) + (Get-LineEnding $Text) }
function Test-BlockPresent([string]$Text) { return $Text.Contains($BeginMarker) }

function Remove-StartupBlock {
    if (!(Test-Path $StartupScript -PathType Leaf)) { return 'absent' }
    $text = Read-Text $StartupScript
    if (!(Test-BlockPresent $text)) { return 'absent' }
    if (!$text.Contains($EndMarker)) {
        # A half-written block is left alone rather than guessed at, so a file the user has
        # already edited never loses their lines.
        return 'warning=startup-block-end-missing'
    }
    $pattern = '(?ms)^[ \t]*' + [regex]::Escape($BeginMarker) + '.*?' + [regex]::Escape($EndMarker) + '[ \t]*\r?\n?'
    $remaining = [regex]::Replace($text, $pattern, '')
    if ($remaining -ne $text) {
        Write-Text $StartupScript $remaining
        return 'removed'
    }
    return 'warning=startup-block-not-removed'
}

function Install-Extension {
    if (!(Test-Path $ReaperRoot -PathType Container)) {
        Write-Output "state=reaper-not-found root=$ReaperRoot"
        return
    }
    if (!(Test-Path $Source -PathType Leaf)) { throw "Extension file is missing: $Source" }
    New-Item -ItemType Directory -Force $UserPlugins | Out-Null
    Copy-Item $Source $InstalledDll -Force
    $text = if (Test-Path $StartupScript -PathType Leaf) { Read-Text $StartupScript } else { '' }
    $wantStartup = $AddStartup.IsPresent -or ($StartupMarker -and (Test-Path $StartupMarker -PathType Leaf))
    if (!$wantStartup) {
        $blockState = if (Test-BlockPresent $text) { 'present' } else { 'skipped' }
        Write-Output "state=installed block=$blockState"
        return
    }
    if (Test-BlockPresent $text) {
        Write-Output "state=installed block=present"
        return
    }
    New-Item -ItemType Directory -Force (Split-Path $StartupScript) | Out-Null
    # The user's own startup script is never rewritten from a copy: one backup of what was there before
    # the first change, and after that only the marked block is added or removed.
    if ((Test-Path $StartupScript -PathType Leaf) -and !(Test-Path $StartupBackup)) {
        Copy-Item $StartupScript $StartupBackup
    }
    $separator = ''
    if ($text -and !$text.EndsWith("`n")) { $separator = Get-LineEnding $text }
    Write-Text $StartupScript ($text + $separator + (Get-StartupBlockText $text))
    Write-Output "state=installed block=added"
}

function Remove-StartupOnly {
    if (!(Test-Path $ReaperRoot -PathType Container)) {
        Write-Output "state=reaper-not-found root=$ReaperRoot"
        return
    }
    $blockResult = Remove-StartupBlock
    if ($blockResult -eq 'removed') {
        Write-Output 'state=removed block'
        return
    }
    if ($blockResult.StartsWith('warning=')) {
        Write-Output $blockResult
    }
    Write-Output 'state=not-installed'
}

function Uninstall-Extension {
    $removed = @()
    if (Test-Path $InstalledDll -PathType Leaf) {
        Remove-Item $InstalledDll -Force
        $removed += 'dll'
    }
    $blockResult = Remove-StartupBlock
    if ($blockResult -eq 'removed') {
        $removed += 'block'
    } elseif ($blockResult.StartsWith('warning=')) {
        Write-Output $blockResult
    }
    if ($removed.Count -eq 0) { Write-Output 'state=not-installed'; return }
    Write-Output ("state=removed " + ($removed -join ','))
}

function Show-Status {
    $reaper = Test-Path $ReaperRoot -PathType Container
    $dll = Test-Path $InstalledDll -PathType Leaf
    $block = (Test-Path $StartupScript -PathType Leaf) -and (Test-BlockPresent (Read-Text $StartupScript))
    Write-Output "state=$([int]$reaper)$([int]$dll)$([int]$block) reaper=$reaper dll=$dll block=$block root=$ReaperRoot"
}

switch ($Action) {
    'Install' { Install-Extension }
    'Uninstall' { Uninstall-Extension }
    'RemoveStartup' { Remove-StartupOnly }
    'Status' { Show-Status }
}
