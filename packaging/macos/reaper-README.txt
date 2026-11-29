ReaSonicator for REAPER

This folder is the copy the SONICATOR package installs. The installer already
connected it to the REAPER of the user who was logged in at the time. REAPER was
not found then in one of these cases: nobody was logged in, or REAPER was
installed afterwards.

To connect it now, run in Terminal:

  /bin/sh "/Library/Application Support/SONICATOR/REAPER/reaper-integration.sh" --install

That copies reaper_reasonicator.dylib into
~/Library/Application Support/REAPER/UserPlugins and appends one marked block to
Scripts/__startup.lua, which opens the browser when REAPER starts. Your own lines
in that file are kept; the first change leaves a .bak next to it.

  --status      report what is installed and where
  --uninstall   remove the copy and exactly that marked block

Start REAPER again after the copy. Use a 64-bit REAPER; the extension is a
universal binary (arm64 and x86_64). The browser then appears in the Action List
as "ReaSonicator: Show/Hide browser" and in the Extensions menu.
