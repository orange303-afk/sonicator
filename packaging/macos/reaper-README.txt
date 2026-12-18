ReaSonicator for REAPER

This folder is the copy the SONICATOR package installs. The installer already
connected it to the REAPER of the user who was logged in at the time. REAPER was
not found then in one of these cases: nobody was logged in, or REAPER was
installed afterwards.

To connect it now, run in Terminal:

  /bin/sh "/Library/Application Support/SONICATOR/REAPER/reaper-integration.sh" --install

That copies reaper_reasonicator.dylib into ~/Library/Application Support/REAPER/UserPlugins
without modifying Scripts/__startup.lua. Pass --with-startup if you also want a marked block
appended to Scripts/__startup.lua so the browser opens automatically when REAPER starts (this
is off by default in the installer under "Open automatically when REAPER starts"). Your own lines
in that file are kept; the first change leaves a .bak next to it.

  --status          report what is installed and where
  --install-startup add only the marked startup block
  --remove-startup  remove only the marked startup block (keep the extension)
  --uninstall       remove the copy and any marked startup block

Start REAPER again after the copy. Use a 64-bit REAPER; the extension is a
universal binary (arm64 and x86_64). The browser then appears in the Action List
as "ReaSonicator: Show/Hide browser" and in the Extensions menu.
