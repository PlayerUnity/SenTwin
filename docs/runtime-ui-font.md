# Runtime UI text and fonts

Runtime UI text uses an ImGui-independent CPU font face and bounded R8 glyph atlas in
`src/runtime/ui/RuntimeFont.*`. `UITextComponent` stores UTF-8 text, a project font
UUID, pixel size, color, horizontal/vertical alignment, wrapping, and clipping.
Scene/Prefab snapshots preserve those fields; Inspector edits use component property
commands. The Game View renderer builds glyph commands from UIRect layout, uploads
changed atlas pages on the render thread, and draws them after the scene with the
Runtime UI overlay. This is simple glyph layout, not rich text or text entry.

The Editor resolves fonts through `EditorRuntimeContext::font_root` and the project
asset registry, never through the process working directory. `Inter-Regular.otf`
is the development default. `NotoSansSC-Regular.otf` in the same resource root is
preferred for CJK fallback; on Windows development installations, the system
`simhei.ttf` is used if it is absent. The Windows font is not a SenTwin distributable
asset. Project `.ttf`/`.otf` files have stable AssetUuid identities and can be
selected in the Inspector. A missing or unreadable referenced font keeps its UUID
in the Scene and displays with the default face. Font file changes invalidate
affected atlas glyphs and text draw cache. Loading a visible project font currently
happens on the render thread and may cause a one-time stall for large font files.

UTF-8 decoding replaces malformed sequences with U+FFFD. Missing glyphs fall back
to U+FFFD or `?`. The atlas generates glyphs on demand and invalidates evicted
handles by page generation. Each frame-in-flight slot owns its sampled atlas images
and descriptors; upload staging survives until that slot's fence is reused. No GPU
resource or ImGui atlas pointer is stored in the CPU font cache. An unusually large
simultaneously visible character set may exceed the page budget and omit glyphs
until a later frame.

Packaging: CMake already copies Inter and `Inter-OFL.txt` from
`assets/editor/fonts` to `Hub/Resources/fonts`. For portable Chinese rendering,
bundle a suitably licensed CJK font with its license, or use a project font by
AssetUuid. Do not redistribute the Windows system font.
