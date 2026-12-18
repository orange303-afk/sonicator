ReaSonicator for REAPER - the SONICATOR browser inside REAPER
============================================================

REAPER loads an extension from its own UserPlugins folder, so the installer connects ReaSonicator for
the user who ran it: it copies reaper_reasonicator.dll into %APPDATA%\REAPER\UserPlugins.
Adding the auto-open block to %APPDATA%\REAPER\Scripts\__startup.lua is optional and off by default
("Open automatically when REAPER starts" under ReaSonicator for REAPER in the installer).

When that did not happen - a silent install from another account, REAPER installed after SONICATOR,
or a portable REAPER - run the same step yourself:

    powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\reaper-integration.ps1" -Action Install

Add -AddStartup if you also want the marked block added to Scripts\__startup.lua so the browser
opens automatically when REAPER starts:

    powershell -NoProfile -ExecutionPolicy Bypass -File "<this folder>\reaper-integration.ps1" -Action Install -AddStartup

The script keeps your own lines: the first change leaves __startup.lua.bak next to the file, later
runs only add or remove the block between "ReaSonicator startup begin" and "ReaSonicator startup end".

To remove only the startup block while keeping ReaSonicator installed, run with -Action RemoveStartup.
To undo the entire installation, run the same command with -Action Uninstall; it removes the copy
and any startup block. -Action Status reports what is there and changes nothing.

A portable REAPER keeps its files in its own folder. Put reaper_reasonicator.dll into that
installation's UserPlugins folder by hand, and copy the marked block from reaper-integration.ps1 into
the portable Scripts\__startup.lua if you want the browser opened with it.

REAPER must be 64-bit: the extension is x64, like the application.
