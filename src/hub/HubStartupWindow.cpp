#include "HubStartupWindow.h"
#include "HubTheme.h"
#include "HubStartupPlacement.h"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

namespace nexus::hub {
namespace {
std::wstring wide(const std::string& s) {
    const int count = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(count, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), count);
    return out;
}
Gdiplus::Color color(ImVec4 c) { return Gdiplus::Color(255, BYTE(c.x*255), BYTE(c.y*255), BYTE(c.z*255)); }
const char* stage_text(const std::string& stage, bool zh) {
    if (!zh) return stage.c_str();
    static const std::pair<const char*, const char*> names[] = {
        {"Starting Editor", "正在启动编辑器"}, {"Validating installation and project", "正在校验安装与项目"},
        {"Creating editor window", "正在创建编辑器窗口"}, {"Initializing Vulkan device", "正在初始化 Vulkan"},
        {"Indexing project assets", "正在建立项目资源索引"}, {"Loading artifact registry", "正在加载资源产物索引"},
        {"Initializing C# services", "正在初始化 C# 服务"}, {"Loading startup scene", "正在加载启动场景"},
        {"Creating render resources and pipelines", "正在创建渲染资源与管线"},
        {"Initializing fonts and editor interface", "正在初始化字体与界面"}, {"Preparing first frame", "正在准备首帧"}};
    for (const auto& p : names) if (stage == p.first) return p.second;
    return stage.c_str();
}
}
struct HubStartupWindow::Impl {
    HWND window = nullptr;
    ULONG_PTR token = 0;
    std::unique_ptr<Gdiplus::PrivateFontCollection> fonts;
    std::unique_ptr<Gdiplus::Image> logo;
    std::wstring project, stage, detail;
    bool failed = false, zh = true, dark = true, dismissed = false;
    float scale = 1;
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_TIMER) { InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (msg == WM_PAINT) { self->paint(hwnd); return 0; }
        if (msg == WM_CLOSE) { if (self->failed) self->dismissed = true; return 0; }
        if (msg == WM_LBUTTONUP && self->failed) {
            RECT r{}; GetClientRect(hwnd, &r);
            POINT p{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
            if (p.y > r.bottom - int(65 * self->scale)) self->dismissed = true;
            return 0;
        }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE && self->failed) { self->dismissed = true; return 0; }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    void paint(HWND hwnd) {
        PAINTSTRUCT ps{}; HDC dc = BeginPaint(hwnd, &ps);
        RECT client{}; GetClientRect(hwnd, &client);
        Gdiplus::Bitmap buffer(client.right, client.bottom, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&buffer);
        const auto& palette = HubTheme::palette(dark);
        g.Clear(color(palette.surface));
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.ScaleTransform(scale, scale);
        const float width = client.right / scale, height = client.bottom / scale;
        Gdiplus::FontFamily family(L"Segoe UI");
        INT count = 0;
        if (fonts && fonts->GetFamilyCount()) fonts->GetFamilies(1, &family, &count);
        const auto text = [&](const std::wstring& s, float y, float size, ImVec4 ink, float h, bool bold=false) {
            Gdiplus::Font font(&family, size, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::SolidBrush brush(color(ink)); Gdiplus::StringFormat format;
            format.SetAlignment(Gdiplus::StringAlignmentCenter);
            format.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            g.DrawString(s.c_str(), -1, &font, Gdiplus::RectF(24,y,width-48,h), &format, &brush);
        };
        if (logo && logo->GetLastStatus() == Gdiplus::Ok) {
            const float fit = 96.f / std::max(logo->GetWidth(), logo->GetHeight());
            const float w=logo->GetWidth()*fit, h=logo->GetHeight()*fit;
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.DrawImage(logo.get(), Gdiplus::RectF((width-w)*.5f,40+(96-h)*.5f,w,h));
        }
        text(L"SenTwin森境",152,24,palette.text,40,true);
        text(project,200,14,palette.text_secondary,38);
        if (failed) {
            text(zh ? L"编辑器启动失败或超时" : L"Editor startup failed or timed out",244,15,palette.danger,35);
            text(detail,284,12,palette.text_secondary,height-352);
            Gdiplus::SolidBrush button(color(palette.button));
            g.FillRectangle(&button,Gdiplus::RectF((width-128)*.5f,height-58,128,36));
            text(zh ? L"关闭提示" : L"Dismiss",height-51,14,palette.text,30);
        } else {
            text(stage,272,13,palette.text_secondary,50);
            const auto& m = HubTheme::metrics();
            const float d=m.startup_spinner_diameter;
            const float angle=float(std::fmod(GetTickCount64()/1000.0,m.startup_spinner_period)/m.startup_spinner_period)*360;
            Gdiplus::Pen pen(color(palette.accent),m.startup_spinner_thickness);
            pen.SetStartCap(Gdiplus::LineCapRound); pen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawArc(&pen,(width-d)*.5f,height-52,d,d,angle,270);
        }
        Gdiplus::Graphics output(dc); output.DrawImage(&buffer,0,0);
        EndPaint(hwnd,&ps);
    }
};
HubStartupWindow::HubStartupWindow() : impl_(std::make_unique<Impl>()) {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&impl_->token,&input,nullptr);
}
HubStartupWindow::~HubStartupWindow() {
    close(); impl_->logo.reset();
    // PrivateFontCollection must be destroyed before shutting down GDI+.
    const auto token=impl_->token; impl_.reset(); if(token) Gdiplus::GdiplusShutdown(token);
}
void HubStartupWindow::configure(const std::filesystem::path& font) {
    if(!impl_->token)return;
    impl_->fonts=std::make_unique<Gdiplus::PrivateFontCollection>();
    impl_->fonts->AddFontFile(font.c_str());
    impl_->logo.reset(Gdiplus::Image::FromFile((font.parent_path().parent_path()/"icons/hub-brand.png").c_str()));
}
bool HubStartupWindow::update(bool starting, bool failed, const std::string& project,
    const std::string& stage, const std::string& detail, bool zh, bool dark) {
    if (!starting && !failed) { close(); return true; }
    if(!impl_->token)return false;
    auto& s=*impl_;
    const bool resize=s.window && s.failed!=failed;
    const auto new_stage=wide(stage_text(stage,zh));
    const bool changed=s.stage!=new_stage || s.failed!=failed || s.dark!=dark || s.project!=wide(project);
    s.failed=failed;s.zh=zh;s.dark=dark;s.project=wide(project);s.stage=new_stage;s.detail=wide(detail);
    if(!s.window) {
        WNDCLASSW cls{};cls.lpfnWndProc=Impl::proc;cls.hInstance=GetModuleHandleW(nullptr);
        cls.lpszClassName=L"HubStartupSplash";cls.hCursor=LoadCursor(nullptr,IDC_ARROW);cls.style=CS_DROPSHADOW;
        RegisterClassW(&cls);
        s.window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_TOPMOST,cls.lpszClassName,L"启动编辑器 / Starting Editor",
            WS_POPUP,0,0,1,1,nullptr,nullptr,cls.hInstance,&s);
        if(!s.window) return false;
        SetTimer(s.window,1,30,nullptr);
    }
    if(changed || resize || !IsWindowVisible(s.window)) {
        RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        const auto p=startup_placement(work.left,work.top,work.right-work.left,work.bottom-work.top,GetDpiForSystem()/96.f,failed);
        s.scale=p.scale;
        // Screen work area, not Hub client coordinates, and no owner HWND.
        if(resize || !IsWindowVisible(s.window)) SetWindowPos(s.window,HWND_TOPMOST,
            p.x,p.y,p.width,p.height,SWP_NOACTIVATE|SWP_SHOWWINDOW);
        InvalidateRect(s.window,nullptr,FALSE);
    }
    return true;
}
bool HubStartupWindow::take_dismiss(){bool value=impl_->dismissed;impl_->dismissed=false;return value;}
void HubStartupWindow::close(){if(impl_->window){KillTimer(impl_->window,1);DestroyWindow(impl_->window);impl_->window=nullptr;}}
bool load_hub_brand(const std::filesystem::path& path,int& width,int& height,std::vector<unsigned char>& rgba) {
    ULONG_PTR token=0;Gdiplus::GdiplusStartupInput input;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return false;
    bool ok=false;
    {
        Gdiplus::Bitmap image(path.c_str());width=int(image.GetWidth());height=int(image.GetHeight());
        if(image.GetLastStatus()==Gdiplus::Ok && width>0 && height>0 && width<=4096 && height<=4096){
            Gdiplus::Rect rect(0,0,width,height);Gdiplus::BitmapData bits{};
            if(image.LockBits(&rect,Gdiplus::ImageLockModeRead,PixelFormat32bppARGB,&bits)==Gdiplus::Ok){
                rgba.resize(size_t(width)*height*4);
                for(int y=0;y<height;++y)for(int x=0;x<width;++x){
                    const auto* p=static_cast<unsigned char*>(bits.Scan0)+ptrdiff_t(y)*bits.Stride+x*4;
                    auto* q=rgba.data()+(size_t(y)*width+x)*4;q[0]=p[2];q[1]=p[1];q[2]=p[0];q[3]=p[3];
                } image.UnlockBits(&bits);ok=true;
            }
        }
    } Gdiplus::GdiplusShutdown(token);return ok;
}
}
#else
namespace nexus::hub {
struct HubStartupWindow::Impl {};
HubStartupWindow::HubStartupWindow():impl_(std::make_unique<Impl>()){}
HubStartupWindow::~HubStartupWindow()=default;
void HubStartupWindow::configure(const std::filesystem::path&){}
bool HubStartupWindow::update(bool,bool,const std::string&,const std::string&,const std::string&,bool,bool){return false;}
bool HubStartupWindow::take_dismiss(){return false;}
void HubStartupWindow::close(){}
bool load_hub_brand(const std::filesystem::path&,int&,int&,std::vector<unsigned char>&){return false;}
}
#endif
