SenTwinHub @PROJECT_VERSION@ — Linux @SENTWIN_PACKAGE_ARCHITECTURE@

Run Hub/SenTwinHub from a Linux desktop session. Install a matching Linux Editor
ZIP through Hub, or locate an unpacked Editors/<version> directory.

Hub needs OpenGL 3.3. Editor needs a Vulkan-capable driver. glibc, X11/Wayland,
OpenGL and Vulkan drivers are provided by the target system. VMware software
Vulkan is suitable for functional checks, not hardware performance measurement.

File dialogs use kdialog, with zenity as a fallback; clipboard support uses
xclip (X11) or wl-copy (Wayland).
X11 window activation uses xdotool. Install these utilities through your system
package manager if they are missing.

Editor carries a private .NET 10 runtime and compiler. No system .NET SDK is
required to use an installed Editor. Linux standalone Player export is not yet
available; run projects with Editor Play mode.

On systems using KYSEC execution control, allow the supplied applications under
your local system policy. ZIP extraction preserves executable bits but does not
transfer security labels or bypass system execution policy.

Licenses are supplied in each component's Licenses directory and beside fonts.
