SONICATOR — application, browser plug-ins, SONICATOR Play and ReaSonicator

On macOS 10.15 (Catalina) use the x86_64-10.15 package: it carries the same
application and plugins for Intel Macs that cannot run newer systems.

ReaSonicator for REAPER is the browser docked inside REAPER. The installer
copies it into the logged-in user's
~/Library/Application Support/REAPER/UserPlugins. Choose Open automatically
when REAPER starts to add the startup script entry. If REAPER is not found
(no user logged in, or REAPER installed later), run this after installing
REAPER:

  /bin/sh "/Library/Application Support/SONICATOR/REAPER/reaper-integration.sh" --install

The same script takes --status to report what is there and --uninstall to
remove the copy and exactly that block; the rest of your startup script stays.

This installer is unsigned and is not notarized by Apple. Its application and
plugins carry ad-hoc signatures, not a Developer ID signature.

macOS may block the installer itself. After attempting to open it, use System
Settings > Privacy & Security > Open Anyway if macOS offers that option, and
confirm that you trust this download. Organization security policy may prohibit
unsigned software. This installer does not change global security settings.

After you approve installation, the selected components have their quarantine
attribute removed automatically. No Terminal command is normally needed for
the installed application/plugins. This is not a guarantee of approval by all
macOS or DAW security policies.

Quit SONICATOR and your DAWs before upgrading. Use Customize to select components.
Select SONICATOR Play (VST3) or SONICATOR Play (Audio Unit) to install the sampler.
The application owns the library: run it first to create/update the catalog,
then open the plugin in your DAW. Restart/rescan the DAW after installation.

The installer does not delete your library, settings or exported audio.
