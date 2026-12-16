# TMOS tray support

The Top Bar App Grid extension includes the D-Bus AppIndicator / KStatusNotifierItem implementation from:
https://github.com/ubuntu/gnome-shell-extension-appindicator

Upstream source and license information is retained in `Extension/topbar-appgrid@local/appindicator/SOURCE.txt` and `LICENSE`.

TMOS initializes the D-Bus watcher and indicator icons only. It does not initialize Shell.TrayManager or the XEmbed backend, and does not install X11 or Xwayland for tray support. Applications must publish an AppIndicator / StatusNotifierItem over the user session bus. XEmbed-only applications are unsupported.

Icons appear on the right of the existing top bar, which is visible only in App Grid. Left click activates the application; right click opens a TMOS menu containing only “ปิดแอป”. The original application menu is not attached. Closing requests normal application quit when GNOME can identify the application; otherwise SIGTERM is sent to the process identified by the D-Bus connection. No forced SIGKILL is used.

Indicator settings are compiled inside the extension under `schemas/` using the private schema `org.gnome.shell.extensions.tmos.tray`. The GNOME and installed-system package lists are unchanged by this feature.

The implementation has been built and staged into the ISO. A graphical tray application has not yet been tested in the VM.
