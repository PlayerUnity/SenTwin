#pragma once

#include <string_view>
#include <utility>

// UI-only translations. Stable ComponentType, asset UUID, command and ImGui
// window identities remain English; no translated text is serialized.
namespace nexus::editor::i18n {

enum class Locale { English, ChineseSimplified };
inline Locale current_locale = Locale::ChineseSimplified;

inline void set_locale(Locale locale) { current_locale = locale; }
inline Locale locale() { return current_locale; }

inline const char* text(const char* key) {
    if (current_locale == Locale::English) return key;
    static constexpr std::pair<std::string_view, const char*> translations[] = {
        {"File", "文件"}, {"Edit", "编辑"}, {"View", "视图"},
        {"Language", "语言"},
        {"New Scene", "新建场景"}, {"Open Scene", "打开场景"},
        {"Save Scene", "保存场景"}, {"Save Scene As...", "场景另存为..."},
        {"Exit", "退出"}, {"Undo", "撤销"}, {"Redo", "重做"},
        {"Duplicate", "复制"}, {"Delete", "删除"}, {"Rename", "重命名"},
        {"Viewport", "视口"}, {"Hierarchy", "层级"},
        {"Save as Prefab", "保存为 Prefab"},
        {"Inspector", "检查器"}, {"Console", "控制台"},
        {"Project", "项目"}, {"Scene", "场景"}, {"Game", "游戏"},
        {"Background Tasks", "后台任务"},
        {"Project Diagnostics", "项目诊断"},
        {"Hi-Z Occlusion", "Hi-Z 遮挡剔除"},
        {"Untitled", "未命名"}, {"Play", "运行"},
        {"Pause", "暂停"}, {"Step", "单步"},
        {"Create", "创建"}, {"Material", "材质"},
        {"C# Script", "C# 脚本"},
        {"Create Child", "创建子对象"},
        {"Import Model...", "导入模型..."},
        {"Clean Unused Artifacts", "清理未使用的构建产物"},
        {"Refresh", "刷新"}, {"Reimport", "重新导入"},
        {"Cancel", "取消"}, {"Save", "保存"},
        {"Don't Save", "不保存"},
        {"Empty GameObject", "空游戏对象"}, {"3D Object", "3D 对象"},
        {"Cube", "立方体"}, {"Sphere", "球体"},
        {"Capsule", "胶囊体"}, {"Cylinder", "圆柱体"},
        {"Plane", "平面"}, {"Quad", "四边形"},
        {"Camera", "相机"},
        {"Directional Light", "方向光"},
        {"Add Component", "添加组件"},
        {"Remove Component", "移除组件"},
        {"Position", "位置"}, {"Rotation", "旋转"},
        {"Scale", "缩放"}, {"Select Model...", "选择模型..."},
        {"Clear Model", "清除模型"},
        {"Select Material...", "选择材质..."},
        {"Clear Material", "清除材质"},
        {"Project Asset", "项目资源"},
        {"No GameObject selected", "未选择游戏对象"},
        {"Search by name...", "按名称搜索..."},
        {"Search components...", "搜索组件..."},
        {"All Components", "全部组件"},
        {"Transform", "变换"}, {"Mesh Renderer", "网格渲染器"},
        {"Model", "模型"},
        {"ModelComponent", "模型组件"},
        {"MeshRendererComponent", "网格渲染组件"},
        {"CameraComponent", "相机组件"},
        {"DirectionalLightComponent", "方向光组件"},
        {"Behavior", "行为"},
        {"FOV", "视野角"}, {"Near", "近裁剪面"},
        {"Far", "远裁剪面"}, {"Color", "颜色"},
        {"Intensity", "强度"},
        {"Shadows", "阴影"}, {"Cast Shadows", "投射阴影"},
        {"Shadow Strength", "阴影强度"},
        {"Shadow Bias", "阴影偏移"},
        {"Shadow Normal Bias", "法线偏移"},
        {"Shadow Distance", "阴影距离"},
        {"Shadow Resolution", "阴影分辨率"},
        {"Name", "名称"}, {"Base Color", "基础颜色"},
        {"Roughness", "粗糙度"}, {"Metallic", "金属度"},
        {"Texture Slot", "纹理槽"},
        {"Clear", "清空"}, {"Collapse", "折叠"},
        {"Error Pause", "出错时暂停"}, {"Resume", "继续"},
        {"Open Full Log", "打开完整日志"},
        {"Copy Log Path", "复制日志路径"},
        {"Working", "进行中"}, {"Locate", "定位"},
        {"Copy Error", "复制错误"},
        {"Running", "运行中"}, {"Completed", "已完成"},
        {"Failed", "失败"}, {"Cancelled", "已取消"},
        {"No tasks", "暂无任务"},
        {"Finished task history is limited to 100 entries", "已完成任务记录最多保留 100 条"},
        {"No scene loaded", "未加载场景"},
        {"No matching GameObjects", "没有匹配的游戏对象"},
        {"Scene is empty", "场景为空"},
        {"Path: ", "路径："},
        {"Save changes before continuing?", "继续前保存更改吗？"},
        {"Reset View", "重置视角"},
    };
    for (const auto& [english, chinese] : translations)
        if (english == key) return chinese;
    return key;
}

// ### preserves the existing ImGui docking identity across locale changes.
inline const char* window(const char* key) {
    if (current_locale == Locale::English) return key;
    static constexpr std::pair<std::string_view, const char*> windows[] = {
        {"Project", "项目###Project"},
        {"Hierarchy", "层级###Hierarchy"},
        {"Inspector", "检查器###Inspector"},
        {"Scene", "场景###Scene"},
        {"Game", "游戏###Game"},
        {"Console", "控制台###Console"},
        {"Background Tasks", "后台任务###Background Tasks"},
        {"Project Diagnostics", "项目诊断###Project Diagnostics"},
    };
    for (const auto& [english, chinese] : windows)
        if (english == key) return chinese;
    return key;
}

} // namespace nexus::editor::i18n
