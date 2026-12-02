#include "HubStartupWindow.h"
#include "HubTheme.h"
#include "HubStartupPlacement.h"
#ifdef __linux__
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#endif
#ifdef _WIN32
#include "EditorStartupMonitor.h"
#define NOMINMAX
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <atomic>
#include <cmath>

namespace sentwin::hub {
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
    struct View {
        bool starting = false, failed = false, zh = true, dark = true;
        std::string project, stage, detail;
        std::shared_ptr<const EditorStartupWatch> watch;
        bool operator==(const View&) const = default;
    };
    std::filesystem::path font; // configured on the Hub thread before worker launch
    std::mutex mutex;
    View submitted;
    std::atomic_bool available{true}, dismissed{false};
    HANDLE wake = nullptr;
    std::jthread worker;

    // Only the splash thread touches Win32 windows and GDI+ objects.
    HWND window = nullptr;
    ULONG_PTR token = 0;
    std::unique_ptr<Gdiplus::PrivateFontCollection> fonts;
    std::unique_ptr<Gdiplus::Image> logo;
    std::wstring project, stage, detail;
    bool failed = false, zh = true, dark = true;
    float scale = 1;
    std::shared_ptr<const EditorStartupWatch> watch;

    bool start() noexcept {
        if (worker.joinable()) return available.load();
        if (!available.load()) return false;
        wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!wake) { available.store(false); return false; }
        try { worker = std::jthread([this](std::stop_token stop) { run(stop); }); }
        catch (...) { CloseHandle(wake); wake = nullptr; available.store(false); }
        return available.load();
    }

    void post(View view) {
        std::lock_guard lock(mutex);
        if (submitted == view) return;
        submitted = std::move(view);
        SetEvent(wake);
    }

    void shutdown() noexcept {
        if (worker.joinable()) {
            worker.request_stop();
            SetEvent(wake);
            worker.join();
        }
        if (wake) { CloseHandle(wake); wake = nullptr; }
        submitted = {};
        dismissed.store(false);
        available.store(true);
    }

    void close_window() noexcept {
        if (window) { KillTimer(window, 1); DestroyWindow(window); window = nullptr; }
    }

    bool observe_ready() {
        if (failed || !watch) return false;
        const auto snapshot = watch->snapshot();
        if (!snapshot.status) return false;
        if (snapshot.status->state == "ready") {
            close_window();
            return true;
        }
        if (snapshot.status->state == "initializing")
            stage = wide(stage_text(snapshot.status->stage, zh));
        return false;
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Impl*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_TIMER && wp == 1) {
            try { if (!self->observe_ready()) InvalidateRect(hwnd, nullptr, FALSE); }
            catch (...) { InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        }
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

    bool apply(const View& view) {
        if (!view.starting && !view.failed) { close_window(); watch.reset(); return true; }
        const bool resize = window && failed != view.failed;
        failed = view.failed; zh = view.zh; dark = view.dark;
        project = wide(view.project); stage = wide(stage_text(view.stage, zh));
        detail = wide(view.detail); watch = view.watch;
        // This also rejects a cached Hub frame for a launch already ready.
        if (view.starting && observe_ready()) return true;
        if (!window) {
            WNDCLASSW cls{}; cls.lpfnWndProc = proc; cls.hInstance = GetModuleHandleW(nullptr);
            cls.lpszClassName = L"HubStartupSplash"; cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
            cls.style = CS_DROPSHADOW;
            RegisterClassW(&cls);
            window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName,
                L"启动编辑器 / Starting Editor", WS_POPUP, 0, 0, 1, 1,
                nullptr, nullptr, cls.hInstance, this);
            if (!window || !SetTimer(window, 1, 30, nullptr)) return false;
        }
        if (resize || !IsWindowVisible(window)) {
            RECT work{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            const auto p = startup_placement(work.left, work.top, work.right-work.left,
                work.bottom-work.top, GetDpiForSystem()/96.f, failed);
            scale = p.scale;
            if (!SetWindowPos(window, HWND_TOPMOST, p.x, p.y, p.width, p.height,
                SWP_NOACTIVATE | SWP_SHOWWINDOW)) return false;
        }
        InvalidateRect(window, nullptr, FALSE);
        return true;
    }

    void run(std::stop_token stop) noexcept {
        Gdiplus::GdiplusStartupInput input;
        try {
            if (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok) {
                fonts = std::make_unique<Gdiplus::PrivateFontCollection>();
                fonts->AddFontFile(font.c_str());
                logo.reset(Gdiplus::Image::FromFile((font.parent_path().parent_path()/"icons/hub-brand.png").c_str()));
                bool quit = false;
                while (!stop.stop_requested() && !quit) {
                    const auto result = MsgWaitForMultipleObjectsEx(1, &wake, INFINITE,
                        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    if (stop.stop_requested() || result == WAIT_FAILED) break;
                    if (result == WAIT_OBJECT_0) {
                        View view;
                        { std::lock_guard lock(mutex); view = submitted; }
                        if (!apply(view)) break;
                    }
                    // Animation cannot starve updated state or shutdown.
                    MSG message;
                    for (int i = 0; i < 32 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i) {
                        if (message.message == WM_QUIT) { quit = true; break; }
                        TranslateMessage(&message); DispatchMessageW(&message);
                    }
                }
            }
        } catch (...) {}
        close_window();
        watch.reset(); logo.reset(); fonts.reset();
        if (token) Gdiplus::GdiplusShutdown(token);
        available.store(false);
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
HubStartupWindow::HubStartupWindow() : impl_(std::make_unique<Impl>()) {}
HubStartupWindow::~HubStartupWindow() { close(); }
void HubStartupWindow::configure(const std::filesystem::path& font) {
    impl_->font = font;
}
bool HubStartupWindow::update(bool starting, bool failed, const std::string& project,
    const std::string& stage, const std::string& detail, bool zh, bool dark,
    std::shared_ptr<const EditorStartupWatch> watch) {
    if (!starting && !failed && !impl_->worker.joinable()) return true;
    if (!impl_->start()) return false;
    impl_->post({starting, failed, zh, dark, project, stage, detail, std::move(watch)});
    return true;
}
bool HubStartupWindow::take_dismiss(){return impl_->dismissed.exchange(false);}
void HubStartupWindow::close(){impl_->shutdown();}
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
namespace sentwin::hub {
struct HubStartupWindow::Impl {};
HubStartupWindow::HubStartupWindow():impl_(std::make_unique<Impl>()){}
HubStartupWindow::~HubStartupWindow()=default;
void HubStartupWindow::configure(const std::filesystem::path&){}
bool HubStartupWindow::update(bool,bool,const std::string&,const std::string&,const std::string&,bool,bool,std::shared_ptr<const EditorStartupWatch>){return false;}
bool HubStartupWindow::take_dismiss(){return false;}
void HubStartupWindow::close(){}
bool load_hub_brand(const std::filesystem::path& path,int& width,int& height,std::vector<unsigned char>& rgba){
#ifdef __linux__
    int channels = 0;
    auto* pixels = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (!pixels) return false;
    const bool valid = width > 0 && height > 0 && width <= 4096 && height <= 4096;
    if (valid) rgba.assign(pixels, pixels + size_t(width) * height * 4);
    stbi_image_free(pixels);
    return valid;
#else
    return false;
#endif
}
}
#endif
