# SenTwin Runtime 局部光示例

将 `RuntimeLightDemo.cs` 拷贝到测试Project的 `Assets/Scripts`，由现有脚本编译流程生成元数据与程序集。
在点光对象上挂 `PointLightMotion`，在聚光对象上挂 `SpotLightPulse`；保留各自已有的Transform和灯组件。
不需要灯光脚本服务，不创建线程、计时器或第二个Update循环。

Play中点光缓慢沿父级局部X轴移动，聚光使用蓝色并改变相对强度；Spot角为全角/度。
Pause停止Update与变化，Step仅推进一个Tick；Stop恢复原作者Transform、颜色、强度与锥角。
示例本身被托管测试项目编译，但交互效果留待后续集中验收，本阶段不另外要求手动测试。

接口、队列、身份校验及实际构建/测试边界见 [Runtime脚本接线](../../docs/local-lighting-script.md)。
点光和聚光仍不产生阴影，World Space Canvas仍默认无光照。
