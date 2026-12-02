# SenTwin 静态环境资源与离线 IBL 预计算

2026-11-30：[HDR 导入、绑定状态与重试](pbr-foundation-workflow.md#hdr-环境怎么配置)补充 Editor 工作流；未改变 RGBE、后台预计算和四产物协议。

2026-11-08：[最终自动收尾](pbr-final-acceptance.md)补充原导入器的Release实测。Standard固定
cube128/diffuse16/LUT64/samples128，两个自有RGBE样本各3次新进程、源刚写入（OS缓存热），输出1,880,048字节且max half=4。
512×256准备2092–2287ms、峰值工作集41.00–41.36MiB；4096×2048准备2974–3054ms、峰值工作集130.91–131.25MiB。
这是**整个诊断进程**峰值，含运行库/发布，不是精确预计算堆或GPU显存；解码RGB float分别1.5/96MiB。
未测OS冷缓存或最大质量档，不保证任意HDR内容耗时；仍只有每Project一个有界显式离线导入，不在运行帧卷积。
原哈希/算法参数版本/共享LUT/取消/token/原子根发布规则不变；失败保留旧有效集合，不伪造产物。
GPU正式Cube/LUT采样、环境切换/缺失/退休和Player包闭包本轮通过定向测试，人工验收仍待反馈。

2026-11-04 后续：GPU Cube上传、正式Scene/Game/Player采样、环境配置/包根收集和固定材质球IBL已接入，见[IBL渲染记录](ibl-rendering.md)。
下面“未接GPU/Scene配置”的表述是本资源子批交付时的历史边界，不能覆盖后续测试证据。

日期：2026-11-04。范围仅资源、预计算、持久化依赖和 Player 收集；**没有接入 Scene/Game/Player 的 IBL 采样或 Sky**。
不修改用户 Scene，不清理 Library，不删除 `.meta`，不重新导入模型。不将此前空 Scene FPS 问题视为解决。

## 1. 实现入口与边界

源码：`src/assets/environment/EnvironmentAsset.*`、`EnvironmentImportJob.*`、原 `ModelArtifact`、原 Registry/Player 收集器。
显式离线工具：

```powershell
.\build\sentwin\Debug\SenTwinEnvironmentCompiler.exe 'D:\Test\Test.project' 'Environments\studio.hdr' standard
```

路径相对于该 Project 的 AssetsRoot，不是进程工作目录。`preview` 为低成本预计算质量档，不是 AssetPreviewService 请求。
工具在该 Project Editor 关闭时使用；本批没有实现跨进程同时编辑 Registry 的协议，也没有添加 Inspector 假开关或自动 Reimport。
正常 `.hdr` 源身份沿原 Texture source `.meta`/UUID；已有 `.meta` 不改写，首次显式导入按原服务生成。
`EnvironmentImportJob` 使用原 AssetLoadTicket / `std::async` / cancel / ready-to-commit / drain 协议，worker 只读取文件、构造私有不可变结果，
不改活 Registry。导入调用者在非绘制提交边界传入当前 Project、operation token 和 request generation。
同一个 job 只允许一次 start、一次成功 publish；新请求使用新 job/Generation。Project 切换/关闭先 cancel，再 drain。

本批选择新的 **`.environment` Artifact 索引**，而不是把派生集合偷偷附在普通 Texture 上：复用原二进制容器、UUID、
Texture Artifact、Registry 与依赖图，不增加可编辑环境源格式、数据库、TextureManager 或 GPU 所有者。
这替代早期方案的“源 Texture optional metadata”设想：普通 Texture v3 和现有 CPU/GPU 贴图读取均保持不变。
AssetType 在原枚举末尾追加 Environment，Artifact 类型码 7、payload v1；旧 Player 对新类型明确拒绝，不静默当普通贴图加载。
原资产类型数值、Scene/材质/托管 ABI 不变。

## 2. 首批源格式与预算

仅 Radiance RGBE：`#?RADIANCE`、`FORMAT=32-bit_rle_rgbe`、`-Y height +X width`，2:1，全景 row0 为北极。
支持现代逐扫描线 RLE；宽度小于8时支持 raw RGBE，不支持旧 run 变体、XYZE、EXR、任意方向排列。
仅接受空行、注释、SOFTWARE metadata；EXPOSURE/COLORCORR/PRIMARIES 等变体明确拒绝，不猜测其含义。
约定作者提供线性 Rec.709/sRGB primaries RGB 辐射值，不执行色域转换、sRGB decode、曝光或 tone map。
RGBE mantissa 直接 `ldexp(mantissa, exponent-136)` 到 float，**不经8位 RGBA 中转**。

| 预算 | 上限/策略 |
| --- | --- |
| 源文件 | 64 MiB；算源 hash 前先准入 |
| 头 | 16 KiB，总行长各≤1024 |
| 解码 | ≤4096×2048 RGB float，约96 MiB，另有单行工作缓冲；无整文件像素副本 |
| radiance/specular face | power-of-two 2..256 |
| diffuse face | power-of-two 2..32 |
| LUT | power-of-two 2..128，RGBA16F（RG有效） |
| 每 texel 样本 | 32..1024，Hammersley确定序列 |
| 总计算 | `(cube²×8+diffuse²×6+lut²)×samples ≤200,000,000`；超限拒绝 |
| Standard | cube128/diffuse16/LUT64/samples128 |
| Preview quality | cube32/diffuse8/LUT32/samples64 |
| 输出数据 | 最大约7.2 MiB，含6面完整 specular Mip；每个任务有界 |

调用者每个 Project 只运行一个环境导入操作；不提供不受控自动任务队列。完成结果仅由调用者持有，取消/失败释放局部准备数据。
内存不是 GPU 上传/驻留预算，本批不提交 GPU、不增加运行帧资源分配；日后 GPU 准入仍须接原上传预算，不能把此表当成已完成上传支持。
RGBE 不编码负值；CPU 输入预计算 API 拒绝负值、NaN/Infinity、超范围。解码时 >65504 饱和到65504并记录 clamped_channels，
工具汇总一次；保留正常 >1 的 HDR。无非法值伪造成功产物。

## 3. 方向、能量和 BRDF 契约

Cube 面序 +X,-X,+Y,-Y,+Z,-Z。面内 `(u,v)` 为左上(-1,-1)到右下(+1,+1)：

```text
+X=(1,-v,-u)  -X=(-1,-v,u)  +Y=(u,1,v)
-Y=(u,-1,-v)  +Z=(u,-v,1)   -Z=(-u,-v,-1)
```

所有方向先归一化；equirect `(atan2(z,x)/(2π)+.5, acos(y)/π)`，水平 wrap、极点 clamp，双线性采样。
所有 Cube 都从同一个连续方向函数生成；共边方向相等，不额外独立翻面。首版有限样本在粗糙预滤面界仍可能有 Monte Carlo 误差；
没有做 Cube border stitching，真实 GPU Cube seam 视觉验证留给采样接线阶段。

- Radiance：6面 RGBA16F、单Mip，保存原线性辐射，不烘焙显示/曝光。
- Diffuse：保存 **`D(N)=E(N)/π=∫Li(L)NoL dω/π`**。cosine-weighted 样本均值直接得到它。
  常量C得到D=C；将来采样用 `diffuseWeight × BaseColor × D × AO`，**不要再除π**。
  这与早期设计存 E 的选择不同；通过明确角色命名、v1算法与常量测试固定，不能混用。
- Specular：N=V=输出方向，GGX importance-sample H，L=reflect(-V,H)，对 NoL>0 的 Li 按 NoL加权并归一化。
  `r=mip/(mipCount-1)`、`r_eff=max(r,.04)`、`alpha=r_eff²`、NDF中使用alpha²，与正式直接光一致。
  每面完整 Mip 链到1×1；常量环境所有Mip仍为C。mip0为.04近镜面，非0粗糙度delta。
  首版直接采全景双线性，不实现基于PDF的源Mip/亮点降噪；高对比小太阳仍可能有采样噪声，不冒充离线高品质生产烘焙。
- LUT：x=NoV、y=perceptual roughness，texel中心采样。精确 separable Smith G1，与正式 BRDF 一致。
  `Gvis=G1(NoV)*G1(NoL)*VoH/(NoH*NoV)`，`Fc=(1-VoH)^5`；RG=`mean((1-Fc)*Gvis), mean(Fc*Gvis)`。
  不可见样本贡献0但计入总样本分母；B=0、A=1。将来镜面重建 `prefiltered*(F0*LUT.r+LUT.g)`。
  0端点用小正NoV，r最低.04；算法/最小粗糙度改变必须升算法版本。

不计算Irradiance多重散射、动态探针、box projection、实时GI或场景捕获；不改变局部光衰减、材质、LOD或Chunk需求。

## 4. 身份、缓存和发布

环境根稳定身份 `environment-<source UUID>`；源变化不换根。根保存 source UUID/AssetsRoot相对路径/source hash、settings、
参数版本1/算法版本1和4个Texture UUID。路径仅诊断/编辑时找源，不是运行时身份。
源 hash 复用原导入的 FNV-1a-64，是缓存变化检测，不声称加密完整性；Artifact Section 复用 CRC 校验，Player包仍用原SHA-256。
派生Texture UUID按源身份+hash+参数版本得到**不可变内容代际身份**；旧环境根在新代际完整前继续指向旧数据。
这是本批为多文件原子边界作的选择，不会改源UUID或为Scene建立新权威。物理路径再hash，并检查已有文件的真实UUID，碰撞拒绝覆盖。
LUT UUID只依赖算法版本、参数版本、LUT尺寸、样本数，不依赖环境/源/其他Cube尺寸，同一Project Library共享。
命中缓存仍验证完整Texture格式、角色、尺寸、Mip/byte范围、CRC和half有限值，不把Registry/文件存在当成正确证明。

提交顺序：

1. worker完成有界CPU准备；同目录唯一临时子目录写Texture，关闭、校验。
2. 各派生Texture独立flush+原子替换（Windows MoveFileExW，POSIX rename）；旧根尚不变。
3. 校验四个依赖完整，写/校验根。保存旧根备份；检查token/Generation/cancel及源UUID/hash后原子替换根。
4. 在原PersistentArtifactRegistry的私有候选上更新6个identity/fingerprint，不扫描无关项目文件；原Registry原子save。
5. Registry失败恢复旧根，新根首次创建则撤销它；活Registry只在成功后替换。回滚若失败，保留旧根备份路径并明确报告。

多文件不具有整体事务原子性。中断可能留下未被根引用的有效Texture，作为原Registry的可恢复/可清理Artifact，不删除用户源。
root已发布、Registry未提交的进程崩溃，由既有完整修复/后台verify读取Environment根重建依赖/所有权。
既有完整启动索引保持完整；原来不完整的索引不能因为新增6个文件就被伪标记完整。
Project关闭/代际过期结果不发布；已提交GPU安全问题本批不触碰，因为无GPU提交。

源移动/改名时 `.meta` 同行，UUID保持；原源Registry按UUID找当前路径，verify修复owner，Player预检不依赖旧诊断路径。
未重新执行环境导入时源内容变化，旧完整产物保留，但发布新Player需显式重新预计算。

## 5. Player与验证

PlayerDependencyCollector识别Environment及4个Texture真实依赖（即使缺依赖缓存也能从Artifact解码）。
当前尚无Scene环境设置，因此构建请求提供显式 `environment_asset_uuids` 资源根用于本阶段发布测试；
以后Scene配置再接同一个收集入口，不往Scene写不存在的开关。包内只需要`.environment`与`.texture`，不复制源HDR、`.meta`或开发绝对路径。
Player仅链接CPU资源读写共享定义，不链接EnvironmentImportJob/Compiler，不执行预计算、修复或写入安装目录。
本批未扩展原GpuTexture的RGBA8/2D上传限制，**不能宣称RGBA16F Cube已在正式GPU显示**。

### 本批验证证据

- `SenTwinEnvironmentTests`：常量HDR `(4,2,1)` 全部面/所有预滤Mip保持能量；解析的方向场检验6面与漫反射2/3系数；共边方向与经度接缝。
  GGX Mip对比度随粗糙度降低；LUT有限值、normal-incidence锚点，并独立对正式双精度CPU BRDF做hemisphere积分对照。
  输入/计算预算、算法/参数版本拒绝、超亮值计数、CPU准备中取消、过期generation/Project拒绝、缓存/共享LUT均覆盖。
- 真实临时文件：缺失/损坏HDR、源准备后变化、损坏派生Texture、UTF-8中文/空格路径和保留`.meta`的移动。
  Registry路径被目录阻塞导致真实保存失败时，根hash和旧活Registry保持不变；修复索引和无变化二次核对通过，完整启动索引不被窄导入失效。
- 真实原PlayerDataBuilder，使用当前编译SPIR-V和字体，收集1个Environment+4个Texture（另有空Scene）；
  移走隔离项目原Assets/Library后，包完整性校验及全部Environment/Texture读取仍通过，不含HDR/.meta。
  这是包内资源闭包/读盘验证，**不是Player GPU IBL视觉验收**。
- **相关CTest 17/17通过**，36.53秒，0跳过：Environment、ModelArtifact、AssetRegistry、RegistryStartup、
  PlayerDependencyCollector/DataBuilder/BuildPreflight/BuildService/Startup/SceneSession/ManagedLifecycle、TextureColorSpace、PbrLighting，
  以及Player Help/Version/InvalidArguments/MissingPackage。不是全仓库CTest结论。
- 最终Environment回归连续5次通过，共9.02秒；单次约1.8秒只代表小型测试夹具，不是实际HDR或生产预计算性能基准。
- SenTwinEditor Debug、SenTwinPlayer Debug、SenTwinEnvironmentCompiler Debug、CompileShaders及相关测试目标构建成功；
  SenTwin.ScriptCore/ScriptHost/ScriptCompiler/ScriptTests Debug依赖构建成功，0警告/错误。工具无参数usage/退出码2烟雾验证通过。

日志：`build/sentwin/environment-delivery-build.log`、`environment-final-import-build.log`、
`environment-delivery-ctest.log`、`environment-repeat-ctest.log`。较早日志保留了已修正的接线/测试夹具失败，不算最终通过证据。
`git diff --check`检查本批路径无空白错误，未暂存、未提交。

**未测/未交付**：真实GPU Cube上传、采样、接缝像素、Vulkan Validation、正式场景/材质球IBL、独立Player IBL画面；
真实大型HDR预计算耗时/峰值内存/Release测量、跨驱动/跨平台、故障注入的进程崩溃与断电持久性、多个进程并发导入。
没有用此前PBR的GPU回归冒充本批环境GPU验证。Windows真实文件保存失败/回滚与异步取消测试，不等于全部故障时序已穷尽。
本步骤无需手动验收，完成后停在资源/预计算边界。
