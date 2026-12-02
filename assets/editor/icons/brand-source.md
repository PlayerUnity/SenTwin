# Editor window branding

`application.ico` is derived from the user-supplied
`C:/Users/HongMilo/Desktop/icon.png` (2026-10-19), using
`tools/ConvertWindowIcon.ps1`. It contains transparent, aspect-preserving
16/24/32/48/64/128/256-pixel variants. Original artwork is not altered.
The executable embeds it as GLFW_ICON and resource 101 for the window caption,
taskbar and Explorer. No Desktop path is read at runtime.
The visible Editor window name is SenTwin; SenTwinEditor.exe and internal APIs
retain their existing names. Hub sidebar branding is independent and unchanged.
