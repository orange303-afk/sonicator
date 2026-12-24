# Destructive to THIS product's installation: run only on a disposable GitHub runner.
param([Parameter(Mandatory=$true)][string]$Msi,
      [Parameter(Mandatory=$true)][string]$UpgradeMsi,
      [Parameter(Mandatory=$true)][string]$Pluginval,
      [Parameter(Mandatory=$true)][string]$LogDir,
      [switch]$RequireOnnx)
$ErrorActionPreference = 'Stop'
if ($env:GITHUB_ACTIONS -ne 'true') { throw 'Installer smoke test requires a disposable GitHub Actions runner' }
$Msi = (Resolve-Path $Msi).Path
$UpgradeMsi = (Resolve-Path $UpgradeMsi).Path
New-Item -ItemType Directory -Force $LogDir | Out-Null
$LogDir = (Resolve-Path $LogDir).Path
$App = "$env:ProgramFiles/SONICATOR/SONICATOR.exe"
$Plugin = "$env:CommonProgramFiles/VST3/SONICATOR.vst3"
$Play = "$env:CommonProgramFiles/VST3/SONICATOR Play.vst3"
$Library = "$env:APPDATA/Sonicator"
$Counter = 0
function Invoke-Msi([string[]]$Arguments) {
    $script:Counter++
    $Log = "$LogDir/msi-$script:Counter.log"
    $Process = Start-Process msiexec.exe -ArgumentList ($Arguments + @('/qn', '/norestart', '/l*v', "`"$Log`"")) -PassThru -Wait
    if ($Process.ExitCode -notin @(0, 3010)) {
        if (Test-Path $Log) { Get-Content $Log -Tail 60 | Write-Host }
        throw "msiexec failed $($Process.ExitCode); see $Log"
    }
}
function Assert-Features([bool]$Application, [bool]$Vst3, [bool]$Reaper, [bool]$PlaySelected = $false) {
    if ((Test-Path $App) -ne $Application) { throw "Application selection mismatch ($Application)" }
    if ((Test-Path "$Plugin/Contents/x86_64-win/SONICATOR.vst3") -ne $Vst3) { throw "VST3 selection mismatch ($Vst3)" }
    if ((Test-Path "$Play/Contents/x86_64-win/SONICATOR Play.vst3") -ne $PlaySelected) { throw "Play selection mismatch ($PlaySelected)" }
    if ($RequireOnnx -and $Application -and !(Test-Path "$(Split-Path $App)/onnxruntime.dll")) { throw 'Missing installed app runtime' }
    if ($RequireOnnx -and $Vst3 -and !(Test-Path "$Plugin/Contents/x86_64-win/onnxruntime.dll")) { throw 'Missing installed plugin runtime' }
    if ((Test-Path "$(Split-Path $App)/REAPER/reaper_reasonicator.dll") -ne $Reaper) { throw "REAPER extension selection mismatch ($Reaper)" }
    # The extension is useless without the step that connects it, and the step is the file the MSI runs.
    if ($Reaper -and !(Test-Path "$(Split-Path $App)/REAPER/reaper-integration.ps1")) {
        throw 'The installed REAPER folder has no integration script'
    }
}
# The MSI copies the extension into the installing user's own REAPER folder from a deferred,
# impersonated custom action. A disposable runner has no REAPER, so the test provides one first:
# without it the action correctly does nothing and this behaviour would go unchecked.
$UserReaper = "$env:APPDATA/REAPER"
$UserStartup = "$UserReaper/Scripts/__startup.lua"
$OwnStartupLine = '-- the user owns this line'
function Assert-ReaperConnected([bool]$ExpectStartup = $false) {
    if (!(Test-Path "$UserReaper/UserPlugins/reaper_reasonicator.dll" -PathType Leaf)) {
        throw 'The installer did not connect the extension to REAPER'
    }
    $Text = Get-Content $UserStartup -Raw
    $Count = ($Text -split 'ReaSonicator startup begin').Count - 1
    if ($ExpectStartup) {
        if ($Count -ne 1) { throw 'The startup block is not present exactly once' }
        if (!(Test-Path "$UserStartup.bak" -PathType Leaf)) { throw 'The first change left no backup of the startup script' }
    } else {
        if ($Count -ne 0) { throw 'The default install unexpectedly added the startup block' }
    }
    if (!$Text.Contains($OwnStartupLine)) { throw 'The installer rewrote the user startup script' }
}
function Assert-ReaperDisconnected {
    if (Test-Path "$UserReaper/UserPlugins/reaper_reasonicator.dll") { throw 'The extension copy survived uninstall' }
    if ((Get-Content $UserStartup -Raw).Contains('ReaSonicator startup begin')) { throw 'The startup block survived uninstall' }
    if (!(Get-Content $UserStartup -Raw).Contains($OwnStartupLine)) { throw 'Uninstall removed the user startup line' }
}
$ActiveMsi = $Msi
try {
    New-Item -ItemType Directory -Force "$UserReaper/Scripts", "$UserReaper/UserPlugins" | Out-Null
    [IO.File]::WriteAllText($UserStartup, "$OwnStartupLine`r`n", (New-Object Text.UTF8Encoding($false)))
    Invoke-Msi -Arguments @('/i', "`"$Msi`"")
    Assert-Features $true $true $true
    Assert-ReaperConnected
    # The Start-menu shortcut is not advertised, so Windows takes its icon from the executable.
    # Both the shortcut and the embedded icon have to survive packaging.
    $Shortcut = "$env:ProgramData/Microsoft/Windows/Start Menu/Programs/SONICATOR.lnk"
    if (!(Test-Path $Shortcut -PathType Leaf)) { throw "Missing Start Menu shortcut: $Shortcut" }
    Add-Type -AssemblyName System.Drawing
    $Associated = [System.Drawing.Icon]::ExtractAssociatedIcon($App)
    if ($null -eq $Associated) {
        throw 'The installed executable carries no icon'
    }
    if ($Associated.Width -lt 32) {
        throw "The installed executable icon is too small: $($Associated.Width)px"
    }
    # ExtractAssociatedIcon can quietly return a generic fallback. Asking the shell for each size
    # proves the executable really carries the branded images Explorer, the taskbar and Alt+Tab use.
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class SonicatorIconSizes {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern uint PrivateExtractIcons(string file, int index, int cx, int cy,
        IntPtr[] icons, uint[] ids, uint count, uint flags);
    [DllImport("user32.dll")] public static extern bool DestroyIcon(IntPtr icon);
}
"@
    foreach ($Size in @(16, 32, 48, 256)) {
        $Handles = New-Object IntPtr[] 1
        $Ids = New-Object uint32[] 1
        $Count = [SonicatorIconSizes]::PrivateExtractIcons($App, 0, $Size, $Size, $Handles, $Ids, 1, 0)
        if ($Count -ne 1 -or $Handles[0] -eq [IntPtr]::Zero) {
            throw "The installed executable has no $Size px icon"
        }
        $null = [SonicatorIconSizes]::DestroyIcon($Handles[0])
    }
    $Shell = New-Object -ComObject WScript.Shell
    $Link = $Shell.CreateShortcut($Shortcut)
    if ((Resolve-Path $Link.TargetPath).Path -ne (Resolve-Path $App).Path) {
        throw "Start Menu shortcut targets '$($Link.TargetPath)', expected $App"
    }
    $IconPath = [Environment]::ExpandEnvironmentVariables(($Link.IconLocation -replace ',\d+$', ''))
    if ($IconPath -and !(Test-Path $IconPath)) {
        throw "Start Menu shortcut icon is missing: $($Link.IconLocation)"
    }
    # This smoke test is about installation, not answering the first-launch consent dialog.
    # Windows WM_CLOSE is correctly ignored while another modal component is active.
    # Seed a fresh disposable profile with sharing OFF, never an owner's existing settings.
    if (Test-Path "$Library/settings.json") { throw 'Expected a fresh disposable application profile' }
    New-Item -ItemType Directory -Force $Library | Out-Null
    $ConsentVersion = [int][regex]::Match((Get-Content "$PSScriptRoot/../../core/settings/AppSettings.h" -Raw),
        'currentContributionConsentVersion\s*=\s*(\d+)').Groups[1].Value
    if ($ConsentVersion -le 0) { throw 'Cannot determine consent version for fixture profile' }
    $Settings = @{ contributionConsentVersion = $ConsentVersion; contributeTrainingData = $false } | ConvertTo-Json
    [IO.File]::WriteAllText("$Library/settings.json", $Settings)
    # A real window proves exe and dependency loading; this is not audio-device/DAW acceptance.
    $Process = Start-Process $App -PassThru
    $Ready = $false
    for ($Attempt = 0; $Attempt -lt 30; $Attempt++) {
        Start-Sleep -Milliseconds 500
        $Process.Refresh()
        if ($Process.HasExited) { throw "Installed app exited early: $($Process.ExitCode)" }
        if ($Process.MainWindowHandle -ne 0) { $Ready = $true; break }
    }
    if (!$Ready) { $Process.Kill(); throw 'Installed app did not create its window' }
    # The window must carry its icon itself: WM_GETICON proves the peer received WM_SETICON, which
    # is what the title bar and taskbar show before Explorer refreshes its icon cache. Pinning
    # itself is a manual shell check (docs/RELEASE_INSTALLERS.md).
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class SonicatorIconProbe {
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern IntPtr GetClassLongPtr(IntPtr hWnd, int index);
}
"@
    $BigIcon = [SonicatorIconProbe]::SendMessage($Process.MainWindowHandle, 0x007F, [IntPtr]1, [IntPtr]::Zero)
    $SmallIcon = [SonicatorIconProbe]::SendMessage($Process.MainWindowHandle, 0x007F, [IntPtr]0, [IntPtr]::Zero)
    if ($BigIcon -eq [IntPtr]::Zero) {
        $BigIcon = [SonicatorIconProbe]::GetClassLongPtr($Process.MainWindowHandle, -14)
    }
    if ($SmallIcon -eq [IntPtr]::Zero) {
        $SmallIcon = [SonicatorIconProbe]::GetClassLongPtr($Process.MainWindowHandle, -34)
    }
    if ($BigIcon -eq [IntPtr]::Zero) { throw 'The running window has no large icon' }
    if ($SmallIcon -eq [IntPtr]::Zero) { throw 'The running window has no small icon' }
    $StartEntry = Get-StartApps | Where-Object { $_.Name -eq 'SONICATOR' }
    if ($null -ne $StartEntry) { Write-Host "Start entry AppID: $($StartEntry.AppID)" }
    $null = $Process.CloseMainWindow()
    if (!$Process.WaitForExit(15000)) { $Process.Kill(); throw 'Installed app did not shut down cleanly' }
    if ($Process.ExitCode -ne 0) { throw "Installed app exit: $($Process.ExitCode)" }
    New-Item -ItemType Directory -Force "$Library/exports" | Out-Null
    [IO.File]::WriteAllText("$Library/exports/installer-test.wav", 'project media sentinel')
    $Saved = @{}
    foreach ($File in @("$Library/sonicator.sqlite", "$Library/settings.json", "$Library/exports/installer-test.wav")) {
        if (!(Test-Path $File)) { throw "Application did not create expected file: $File" }
        $Saved[$File] = (Get-FileHash $File -Algorithm SHA256).Hash
    }
    function Assert-UserData {
        foreach ($File in $Saved.Keys) {
            if (!(Test-Path $File) -or (Get-FileHash $File -Algorithm SHA256).Hash -ne $Saved[$File]) {
                throw "Installer changed user data: $File"
            }
        }
    }
    # The host is outside the plugin directory; no build path or CWD can rescue DLL loading.
    # Start-Process reports the raw process exit code and stderr, unlike $LASTEXITCODE.
    function Invoke-Pluginval([string]$PluginPath, [string]$Label) {
        $Slug = $Label -replace '[^A-Za-z0-9]+', '-'
        $Out = "$LogDir/pluginval-$Slug.out.txt"
        $Err = "$LogDir/pluginval-$Slug.err.txt"
        $Process = Start-Process $Pluginval -NoNewWindow -Wait -PassThru `
            -WorkingDirectory $env:RUNNER_TEMP `
            -RedirectStandardOutput $Out -RedirectStandardError $Err `
            -ArgumentList @('--strictness-level', '10', '--skip-gui-tests',
                            '--output-dir', "`"$LogDir`"", '--validate', "`"$PluginPath`"")
        Get-Content $Out -Tail 4 | Write-Host
        if ((Test-Path $Err) -and (Get-Item $Err).Length -gt 0) { Get-Content $Err -Tail 20 | Write-Host }
        Write-Host "pluginval [$Label] exit code: $($Process.ExitCode)"
        return $Process.ExitCode
    }
    $InstalledCode = Invoke-Pluginval $Plugin 'installed VST3'
    $BuiltCode = Invoke-Pluginval (Resolve-Path 'build/plugin/SonicatorPlugin_artefacts/Release/VST3/SONICATOR.vst3').Path 'build-tree VST3'
    & $Pluginval --version | Write-Host
    Get-ChildItem "$env:LOCALAPPDATA/CrashDumps" -ErrorAction SilentlyContinue |
        Select-Object Name, Length, LastWriteTime | Out-String | Write-Host
    Get-WinEvent -FilterHashtable @{ LogName = 'Application'; StartTime = (Get-Date).AddMinutes(-20) } -ErrorAction SilentlyContinue |
        Where-Object { $_.ProviderName -match 'Application Error|Windows Error Reporting|Application Hang' } |
        Select-Object ProviderName, TimeCreated, Message | Out-String | Write-Host
    if ($InstalledCode -ne 0 -or $BuiltCode -ne 0) {
        throw "Installed VST3 validation exit $InstalledCode; build-tree VST3 exit $BuiltCode"
    }
    Invoke-Msi -Arguments @('/fvomus', "`"$Msi`"")
    Assert-Features $true $true $true
    # A repair runs the connection again; the block must stay single and the user's line intact.
    Assert-ReaperConnected
    Assert-UserData
    Invoke-Msi -Arguments @('/i', "`"$UpgradeMsi`"")
    $ActiveMsi = $UpgradeMsi
    Assert-Features $true $true $true
    Assert-ReaperConnected
    Assert-UserData
    Invoke-Msi -Arguments @('/x', "`"$UpgradeMsi`"")
    Assert-Features $false $false $false
    Assert-ReaperDisconnected
    Assert-UserData
    # Exercise AppSearch with a custom path and no INSTALLFOLDER on upgrade.
    $DefaultApp = $App
    $CustomDirectory = Join-Path $env:ProgramFiles "Sonicator upgrade test $([guid]::NewGuid())"
    $App = Join-Path $CustomDirectory 'SONICATOR.exe'
    $ActiveMsi = $Msi
    Invoke-Msi -Arguments @('/i', "`"$Msi`"", "INSTALLFOLDER=`"$CustomDirectory`"", 'ADDLOCAL=AppFeature')
    Assert-Features $true $false $false
    Invoke-Msi -Arguments @('/i', "`"$UpgradeMsi`"", 'ADDLOCAL=AppFeature')
    $ActiveMsi = $UpgradeMsi
    Assert-Features $true $false $false
    if (Test-Path $DefaultApp) { throw 'Upgrade also installed a default copy' }
    Invoke-Msi -Arguments @('/x', "`"$UpgradeMsi`"")
    Assert-Features $false $false $false
    $App = $DefaultApp
    foreach ($Feature in @('AppFeature', 'Vst3Feature', 'PlayFeature', 'ReaperFeature')) {
        $ActiveMsi = $Msi
        Invoke-Msi -Arguments @('/i', "`"$Msi`"", "ADDLOCAL=$Feature")
        Assert-Features ($Feature -eq 'AppFeature') ($Feature -eq 'Vst3Feature') ($Feature -eq 'ReaperFeature') ($Feature -eq 'PlayFeature')
        if ($Feature -eq 'PlayFeature' -and (Invoke-Pluginval $Play 'installed Play VST3') -ne 0) {
            throw 'Installed SONICATOR Play VST3 failed validation'
        }
        # Only the extension feature carries the REAPER connection.
        if ($Feature -eq 'ReaperFeature') { Assert-ReaperConnected $false } else { Assert-ReaperDisconnected }
        Assert-UserData
        Invoke-Msi -Arguments @('/x', "`"$Msi`"")
        Assert-Features $false $false $false
        Assert-ReaperDisconnected
        Assert-UserData
    }
    $ActiveMsi = $Msi
    Invoke-Msi -Arguments @('/i', "`"$Msi`"", 'ADDLOCAL=ReaperFeature,ReaperStartupFeature')
    Assert-Features $false $false $true
    Assert-ReaperConnected $true
    Invoke-Msi -Arguments @('/fvomus', "`"$Msi`"")
    Assert-ReaperConnected $true
    Assert-UserData
    Invoke-Msi -Arguments @('/x', "`"$Msi`"")
    Assert-Features $false $false $false
    Assert-ReaperDisconnected
    Assert-UserData
    Write-Host 'PASS: installed window, pluginval, repair, major upgrade, feature selections, REAPER connection, uninstall and user-data preservation'
} finally {
    # Only our MSI's registered product; never recursively delete Program Files or user media.
    $null = Start-Process msiexec.exe -ArgumentList @('/x', "`"$ActiveMsi`"", '/qn', '/norestart') -PassThru -Wait
}
