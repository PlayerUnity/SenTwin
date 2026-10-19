# UI icon resources

Independent startup splash brand only (Hub sidebar keeps its previous embedded logo): `hub-brand.png`, copied without image
alteration from the user's `C:/Users/HongMilo/Desktop/icon.png` on 2026-10-19.
Preserve its aspect ratio and alpha. Runtime resolves the installed Hub Resources
directory, never the user's Desktop. Supplied/authorized by user; no Infernux art.

Supplied by the user from C:/Users/HongMilo/Desktop/图标. These PNGs are used by the Hub image icons, with original RGBA pixels and aspect ratios.

- projects.png ← 深色项目图标白色@2x.png
- settings.png ← 设置深色白@2x.png
- open-project.png ← 打开项目深色对应图标@2x.png
- open-project-light.png ← 打开项目浅色对应图标 拷贝@2x.png
- create-project.png ← 创建项目浅色对应的图标@2x.png
- launch.png ← 用户提供的 微信图片_20261014181452_60_412.png（31x31 透明底白色启动符号，2026-10-16）
- import.png ← 导入白色图标@2x.png
- scan.png ← 扫描图标深色对应的@2x.png
- search.png ← 搜索深色适用图标@2x.png
- search-empty.png ← 没有符合条件图标深色适应@2x.png
- manage.png ← 管理白色图标@2x.png
- close.png ← 关闭按钮白色@2x.png
- chevron.png ← 下拉箭头白色@2x.png
- checked.png ← Shape@2x.png

HubIconImages.h embeds these PNGs, including installs.png, for packaged execution. HubIcons.h draws their textures at the current DPI-aware layout size.

## Current brand image

hub-brand.png is the user-provided globe logo 微信图片_20261016171804_234_412.png (2026-10-16),
replaced by request independently of the live brand text. Original RGBA pixels,
including any background/artwork markings, are retained without retouching.
HubBrandImage.h embeds an aspect-preserving 96x96 RGBA thumbnail so packaged Hub
startup does not depend on the Desktop path. The full-resolution source is preserved
in hub-brand.png. The older hub-brand.jpg and hub-mark.png are not active.
