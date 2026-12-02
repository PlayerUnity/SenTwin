# Windows 构建与安装工作流修正（2026-10-20）

历史记录：2026-10-23 已将日常预设菜单精简为 Debug/Release 两项，下面的 all/install/RelWithDebInfo
预设描述为当时状态；现有显式构建目标仍保留，当前用法见 development-guide.md。

## 已确认问题

- VS原来的F5前置命令是 `cmake --build build --config Release`，实际构建
  `ALL_BUILD`，没有限定Editor，也未显式指定并行数。
- `BUILD_TESTING=ON` 时大量测试EXE默认参与ALL_BUILD；这些不是Editor运行依赖。
- 磁盘记录显示最后失败的是 `INSTALL`，并非Editor编译目标；原安装前缀是
  `C:/Program Files (x86)/SenTwin`。该目录需要注意写权限。
- 原通用安装不会主动准备 `managed-package/<Config>`，首次安装可能缺少托管发布文件。
- 原始VS错误文本未取得：本轮电脑锁屏，computer-use停止UI操作。不能认定权限或
  缺少托管文件就是该次失败的确切原因。本轮验证的是修正后的完整链路。

## 修改

- 三个日常Build Preset指定 `SenTwinEditor`、jobs=6。
- `SENTWIN_BUILD_TESTS_BY_DEFAULT=OFF`：原生测试EXE默认EXCLUDE_FROM_ALL；
  保留CTest注册、单目标构建和 `SenTwinAllTestsBuild`，不删除测试。
- `*-all` 预设显式构建产品及全部原生测试；不自动运行测试。
- `*-install` 预设准备Hub及 `SenTwinEditorInstall`；后者依赖Editor、Player、
  Shader、ManagedDistribution，再安装Editor组件。托管build/publish串行，避免共用
  MSBuild中间目录冲突。原 `SenTwinManaged` 中已有的托管测试增量构建仍保留。
- Windows预设安装到 `build/install/<configurePreset>`，不再默认写Program Files。
  配置共享build树，安装前必须选中/配置对应预设，不同时用VS和命令行生成同一build树。
- 补充开发/打包文档和 `SenTwinBuildWorkflowTests`（Python，无需编译C++）。

## 本机结果

| 验证 | 结果 |
| --- | --- |
| Release日常增量构建 | Exit 0，10.45秒 |
| Debug日常增量构建 | Exit 0，6.39秒 |
| Release专用安装预设 | Exit 0，16.91秒，Editor组件布局通过 |
| Release通用INSTALL目标 | Exit 0，7.51秒，Hub/Editor组件布局通过 |
| Release相关CTest | 9/9通过，含构建图/预设3项规则检查 |
| VS真实F5 | 未验证，锁屏；不能用命令行成功替代UI验收 |

上述时间是现有缓存、目标大多已编译时的实测，不是首次全量编译速度保证。
生成图确认ALL_BUILD不引用测试EXE，而SenTwinAllTestsBuild仍依赖完整原生测试集合。
没有为本轮重新编译/运行全部测试，也没有继续sx1 GPU性能验收。

日志：`build/build-workflow-{debug,release,release-install,vs-install,ctest}.log`。

## 用户确认

1. 解锁VS，等待CMake自动重新加载；必要时重新打开工程，不删除build缓存。
2. 选择Windows Release配置和 `Editor Release (daily)` Build Preset。
3. 若使用安装版启动项，改选 `Install Editor Release (no native tests)`。
4. 启动项仍选SenTwinEditor，按F5；输出不应批量出现原生 `*Tests.vcxproj`。
5. 确认Editor窗口能正常打开。若仍失败，保存输出窗口末尾的原始错误，不以
  “生成失败”摘要代替诊断。
