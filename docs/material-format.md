# Material 资源格式

Material 以独立 JSON 文件保存，扩展名为 `.mat`。

格式版本 1 对应当前运行时使用的 `MaterialAsset` 数据结构：

```json
{
    "asset_type": "Material",
    "format_version": 1,
    "uuid": "6f011c3d-6cb2-9d22-5f9b-0000f6e50140",
    "name": "Default Material",
    "material": {
        "base_color": [1.0, 1.0, 1.0],
        "roughness": 0.5,
        "metallic": 0.0,
        "texture_slot": ""
    }
}
```

## 字段说明

- `asset_type`：新文件写入 `Material`；读取时兼容旧的 `Nexus.Material`。
- `format_version`：整数格式版本，当前为 `1`。
- `uuid`：稳定资源 UUID，供 Scene 和编辑器资源引用使用。
- `name`：在编辑器中显示的材质名称。
- `material.base_color`：由三个浮点数组成的 RGB 基础颜色。
- `material.roughness`：浮点粗糙度。
- `material.metallic`：浮点金属度。
- `material.texture_slot`：可选纹理引用槽；空字符串表示未绑定纹理。

## 兼容规则

- Loader 必须拒绝 `asset_type` 不匹配的文件。
- Loader 必须拒绝不支持的 `format_version`，不得静默猜测格式。
- 版本 1 中的必需字段必须显式存在；字段缺失应当加载失败，使损坏资源尽早暴露。
- Scene 应通过 Material UUID 保存资源引用；缺失资源时由运行时使用默认材质并记录明确日志。
