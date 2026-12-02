# sx1 首次 FBX 转换热点优化（2026-10-21）

## 范围与结论

本轮先测量，再只优化一个已证实的重复热点：`generate_texture_mips` 对 RGBA8
sRGB 源通道的重复传递函数计算。使用 256 项只读解码表，仍使用原公式生成表；
输出编码、采样顺序、边缘处理、Alpha 平均和法线重归一化均不变。
没有更改 Assimp flags、三角化、绕序修复、Bounds/LOD/Meshlet 算法、校验、
Artifact 格式、UUID 规则、资源发布或 GPU 生命周期；没有增加并行线程。

## 测量方法

- Ryzen 7 5800H，8 核/16 线程，Windows，MSVC Release。
- 独立副本 `build/model-measurement-20261019/Assets/models/sx1.fbx`。
- 源文件 SHA256：`11185F840522FDD0DCC3AC5E799AC7FA180DF9CF6FA9DC26BE8C7C6927E131BA`。
- `ModelImportService` 的默认 `MeshImportSettings`，每次新进程、新临时项目；不修改原项目。
- 各三次连续样本，采样期间无 Editor、无并行编译；随后旧/新二进制各补一次确认。
- `SenTwinModelArtifactTests --profile-import <source>` 走真实依赖处理与 FBX 转换，
  但不进行 Artifact 事务写入/校验/发布。因此本报告不是端到端导入或首显收益。
- 开启 `SENTWIN_IMPORT_PROFILE_ATTRIBUTES=1` 才做逐顶点法线/切线属性计时，
  前后均开启；普通运行不承担逐顶点读时钟开销。
- 操作系统文件缓存未清空、CPU 频率和其他进程不完全受控；报告范围而不隐藏波动。
- 进程私有内存/峰值工作集以 100ms 轮询记录，不等价于瞬时分配峰值或 VRAM。

原始数据（每个目录包含 stdout、stderr、imports.json、二进制/源文件哈希）：

| 用途 | `build/model-measurement-20261019/Measurements/` 下目录 |
|---|---|
| 修改前 3 次 | `Release-import-profile-20261021-102718` |
| 修改后 3 次 | `Release-import-profile-20261021-103136` |
| 旧二进制补测 | `Release-import-profile-20261021-103307` |
| 新二进制补测 | `Release-import-profile-20261021-103357` |

重测命令：`./tools/MeasureImportBaseline.ps1 -ProfileOnly -Runs 3`。
旧二进制保存在 `build/Release/import-profile-before-20261021.exe`，可用 `-Executable` 指定。

## 计时边界与结果

以下为三次运行中位数，单位 ms。包含关系不能相加：Service 包含依赖处理、Parse、
Convert、复制及最终验证；Convert 包含 Mesh 与 Material；Mesh 包含 Optimization；
Optimization 包含 LOD、Meshlet 和部分 Bounds；Material 包含纹理读取、解码、Mip。
Bounds 汇总多个调用点并跨越父阶段，不能再次加到 Mesh 或 Convert 上。

| 阶段 | 修改前 | 修改后 | 说明 |
|---|---:|---:|---|
| Service（含子阶段） | 29096.20 | 18993.10 | 降低 34.72%，不含 Artifact 事务 |
| Assimp ReadFile / Parse | 3332.25 | 3542.16 | 无修改，包含 Assimp 内部后处理 |
| Convert（含子阶段） | 23513.50 | 13442.40 | 降低 42.83% |
| Mesh 转换（含优化） | 6256.21 | 5944.36 | 无算法修改，变化视为波动 |
| 法线/切线属性转换 | 262.27 | 261.03 | SenTwin 坐标变换及修复，不是 Assimp 内部生成 |
| Bounds 已标记调用点 | 49.32 | 49.12 | 不包括 Chunk 初建内所有零碎 Bounds 计算 |
| Mesh 优化（含子阶段） | 4420.98 | 4160.90 | 无算法修改 |
| LOD | 2535.51 | 2307.94 | 无算法修改 |
| Meshlet | 1258.31 | 1255.79 | 无算法修改 |
| Material 转换（含纹理） | 17241.80 | 7484.86 | 收益来自其 Mip 子阶段 |
| 外部贴图解析/打开/读取 | 16.36 | 14.64 | 嵌入贴图不经过外部文件读取 |
| 贴图解码（含输出复制） | 2259.64 | 2027.78 | 无算法修改 |
| 贴图 Mip 生成 | 14381.00 | 4946.26 | 降低 65.61%，本轮唯一性能改动 |
| 依赖发现与复制 | 1567.33 | 1512.92 | 包含 FBX 依赖发现的额外 Assimp 读取 |

Parse 中 Assimp 法线/切线生成没有单独拆出；未为计时改变 Assimp 流程，
不得把 SenTwin 属性转换时间宣称为全部法线/切线生成时间。
未归属部分保留在父阶段内，包括验证、节点/动画/骨骼处理、路径/UUID 解析、
容器操作及未单列 Bounds；未伪造互斥计时分区。

| 范围（3 次） | 修改前 | 修改后 |
|---|---:|---:|
| Mip | 13.693–14.867 s | 4.755–5.848 s |
| Convert | 22.234–24.161 s | 12.679–15.809 s |
| Service | 27.372–29.241 s | 17.383–21.245 s |
| 进程完整墙钟（含输出哈希/退出清理等） | 29.071–30.954 s | 18.970–23.239 s |
| 峰值私有内存 | 1891.10–1891.98 MiB | 1890.46–1892.06 MiB |
| 峰值工作集 | 1756.34–1757.09 MiB | 1755.86–1756.88 MiB |

内存基本不变，不声称内存优化。补测旧/新 Mip 为 12.862/4.831 s，
Convert 为 20.744/12.777 s，Service 为 25.412/17.488 s；
不同时间点确有 CPU 波动，但单热点收益再次出现。

## 输出一致性与实现位置

所有 8 次导入均成功且规模相同：13625 Nodes、7161 Meshes、7193 Chunks、8247 LODs、
72597 Meshlets、2452841 Vertices、5533533 Indices、1738 Materials、385 Textures。
纹理解码尝试 472 次、缓存命中 1222 次，前后未改变请求数量。
全部贴图数据共 1109034316 字节；按输出顺序 FNV-1a 哈希均为
`15279738069281619317`。这是字节一致性证据，不替代真实显示验收，亦不是密码学证明。
UUID 取决于临时源路径，本次不比较不同临时项目的 UUID。

- `TextureMipGenerator.cpp::srgb_decode_table / generate_texture_mips`：性能改动，
  仅 1KiB 只读 float 表，C++ 局部 static 初始化受语言保证线程安全。
- `AssimpMeshImporter.cpp::decode_texture / ImportConverter`：转换分项计时与命中计数。
- `MeshOptimizer.cpp::optimize_mesh_and_build_chunks`：LOD/Meshlet/Bounds 计时。
- `ModelImportService.cpp::import_model`：依赖阶段计时。
- `ImportTypes.h::ImportStatistics`：每次导入独立的值统计，不增加共享锁或全局采样容器。
- `ModelArtifactTests.cpp`、`MeasureImportBaseline.ps1`：独立转换测量入口。
- `TextureColorSpaceTests.cpp`：独立原始 pow 参考实现，覆盖全部 256 输入值、
  固定随机字节、透明 Alpha、奇数/窄/单像素尺寸、完整多级链和线性格式字节一致性；
  保留 sRGB 平均、法线重归一化及 Vulkan 格式回归。

## 未同时优化的疑点

材质/几何 UUID 生成存在重复路径规范化，依赖发现存在额外 FBX 读取；
纹理身份缓存已生效，但语义不同的纹理仍需独立处理。没有证据表明这些比 Mip 更大，
本轮不改其缓存键/身份/生命周期。不新增全局锁，不并行第三方解码或整个 Mesh 循环。
Mip 输出编码仍有 pow 计算，Mesh 优化及 Parse 也仍是主要工作；本轮到此为止。

## 构建与验证

Debug `SenTwinEditor`、`SenTwinAssetImportTests`、`SenTwinTextureColorSpaceTests`、
`SenTwinModelArtifactTests` 构建成功，日志 `build/import-conversion-debug-build.log`。
Release 测量程序与颜色空间测试构建成功，日志 `build/import-profile-after-build.log`。

- Debug CTest：上述 3 个测试全部通过（`build/import-conversion-debug-ctest.log`）。
- Release CTest：颜色空间与 Model Artifact 2/2 通过（`build/import-conversion-release-ctest.log`）。
- `git diff --check` 本轮涉及的源文件通过。
- 所有 8 次真实 sx1 转换成功，输出规模与全部贴图数据哈希一致。

未启动 Editor 做真实 UI/画面验收；
本次没有修改 GPU 路径，不把纯转换测试当作 GPU Validation 或显示验收。
