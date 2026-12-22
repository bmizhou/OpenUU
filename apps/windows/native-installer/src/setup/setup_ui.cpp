#include "setup_ui.h"

#include "setup_common.h"
#include "setup_log.h"
#include "setup_uninstall.h"

#include <windows.h>
#include <windowsx.h>
#include <d2d1.h>
#include <dwmapi.h>
#include <dwrite.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace openuu::setup {
namespace {

constexpr float kW = 720.f, kH = 468.f, kTitle = 40.f;
constexpr float kWelcomeDy = 30.f;
constexpr UINT WM_ENGINE_PHASE = WM_APP + 1, WM_ENGINE_DONE = WM_APP + 3, WM_ENGINE_LOCKED = WM_APP + 4;
constexpr float kPi = 3.14159265f;

float EaseOut(float t) { const float u = 1 - t; return 1 - u * u * u; }

template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

D2D1_COLOR_F Hex(uint32_t rgb, float a = 1.f) {
    return {((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a};
}
D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) { c.a *= a; return c; }

struct Theme {
    bool dark;
    D2D1_COLOR_F accent, accent_hover, accent_press, accent_text, mica1, mica2, win, card, card_strong, stroke,
        divider, text, text2, text3, input, input_hover, input_line, hover, press, danger, success, warn, scrim;
    COLORREF edit_bg, edit_text;
};

// Fluent dark/light theme harmonized with OpenUU's visual identity.
Theme MakeTheme(bool dark) {
    Theme t{};
    t.dark = dark;
    if (dark) {
        t.accent = Hex(0x3B9EFF); t.accent_hover = Hex(0x5BB0FF); t.accent_press = Hex(0x2384E6);
        t.accent_text = Hex(0x061529); t.mica1 = Hex(0x1B2230); t.mica2 = Hex(0x191B20); t.win = Hex(0x1B1D22);
        t.card = Hex(0xFFFFFF, .045f); t.card_strong = Hex(0xFFFFFF, .07f); t.stroke = Hex(0xFFFFFF, .075f);
        t.divider = Hex(0xFFFFFF, .06f); t.text = Hex(0xFFFFFF); t.text2 = Hex(0xFFFFFF, .62f);
        t.text3 = Hex(0xFFFFFF, .40f); t.input = Hex(0xFFFFFF, .06f); t.input_hover = Hex(0xFFFFFF, .085f);
        t.input_line = Hex(0xFFFFFF, .54f); t.hover = Hex(0xFFFFFF, .07f); t.press = Hex(0xFFFFFF, .045f);
        t.danger = Hex(0xFF99A4); t.success = Hex(0x6CCB5F); t.warn = Hex(0xFCE100); t.scrim = Hex(0x000000, .40f);
        t.edit_bg = RGB(0x2A, 0x2D, 0x36); t.edit_text = RGB(255, 255, 255);
    } else {
        t.accent = Hex(0x0074E4); t.accent_hover = Hex(0x1A86EE); t.accent_press = Hex(0x0060C0);
        t.accent_text = Hex(0xFFFFFF); t.mica1 = Hex(0xE8F1FC); t.mica2 = Hex(0xF4F6F9); t.win = Hex(0xF3F5F8);
        t.card = Hex(0xFFFFFF, .76f); t.card_strong = Hex(0xFFFFFF); t.stroke = Hex(0x000000, .07f);
        t.divider = Hex(0x000000, .06f); t.text = Hex(0x1D2533); t.text2 = Hex(0x59667B); t.text3 = Hex(0x8D99AC);
        t.input = Hex(0xFFFFFF, .88f); t.input_hover = Hex(0xFFFFFF); t.input_line = Hex(0x000000, .45f);
        t.hover = Hex(0x000000, .04f); t.press = Hex(0x000000, .025f); t.danger = Hex(0xC42B1C);
        t.success = Hex(0x0F7B0F); t.warn = Hex(0x9D5D00); t.scrim = Hex(0xFFFFFF, .40f);
        t.edit_bg = RGB(0xFC, 0xFD, 0xFE); t.edit_text = RGB(0x1D, 0x25, 0x33);
    }
    return t;
}

bool SystemUsesDarkTheme() {
    DWORD value = 1, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return false;
    return value == 0;
}

std::wstring Format(const wchar_t* pattern, const std::wstring& a1, const std::wstring& a2 = {}) {
    std::wstring s = pattern;
    for (auto [key, value] : {std::pair{L"%1", &a1}, std::pair{L"%2", &a2}}) {
        const auto pos = s.find(key);
        if (pos != std::wstring::npos) s.replace(pos, 2, *value);
    }
    return s;
}

std::wstring FormatSize(uint64_t bytes) {
    wchar_t buf[32];
    const double gb = bytes / 1073741824.0;
    if (gb >= 1) swprintf_s(buf, gb >= 100 ? L"%.0f GB" : L"%.1f GB", gb);
    else swprintf_s(buf, L"%.0f MB", bytes / 1048576.0);
    return buf;
}

std::wstring RootOf(const std::wstring& path) { return path.size() >= 2 && path[1] == L':' ? path.substr(0, 2) : L""; }

bool ValidInstallPath(const std::wstring& p) {
    const wchar_t d = p.empty() ? 0 : static_cast<wchar_t>(p[0] | 0x20);
    if (p.size() < 4 || d < L'a' || d > L'z' || p[1] != L':' || p[2] != L'\\') return false;
    if (p.find_first_of(L"<>\"|?*", 2) != std::wstring::npos || p.find(L':', 2) != std::wstring::npos) return false;
    const UINT type = GetDriveTypeW((p.substr(0, 3)).c_str());
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE;
}

enum Id : int {
    kNone, kMin, kCloseX, kInstall, kAgree, kLicense, kToOptions, kBack, kAppEdit, kBrowseApp,
    kTglDesktop, kOptBack, kOptInstall, kCancelInstall, kLaunch, kCloseDone, kOpenLog,
    kDlgPrimary, kDlgSecondary, kDlgEndRetry, kDot0, kDot1, kDot2, kDot3, kDot4, kDot5,
    kTglCleanup, kUnStart, kUnClose,
};

enum class Page { Welcome, Options, Install, Done, Error, Uninstall };
enum class UnState { Idle, Running, Done, Failed };
enum class Dialog { None, Cancel, Locked, License };

class Wizard {
public:
    Wizard(Payload* payload, const std::wstring& self, InstallRequest request, Lang lang,
           const UninstallRequest* un = nullptr)
        : payload_(payload), self_(self), req_(std::move(request)), lang_(lang),
          theme_(MakeTheme(SystemUsesDarkTheme())) {
        if (payload_) for (const auto& f : payload_->Info().files) total_bytes_ += f.size;
        if (un) {
            uninstall_ = true;
            ureq_ = *un;
            cleanup_ = un->cleanup_data;
            page_ = prev_page_ = Page::Uninstall;
            service_installed_ = !req_.options.test && BackgroundServiceInstalled();
        }
        busy_answer_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }
    ~Wizard() {
        if (worker_.joinable()) worker_.join();
        CloseHandle(busy_answer_event_);
        ReleaseDevice();
        for (auto& [k, f] : formats_) SafeRelease(f);
        SafeRelease(dwrite_);
        SafeRelease(d2d_);
        SafeRelease(wic_);
        if (edit_font_) DeleteObject(edit_font_);
        if (edit_brush_) DeleteObject(edit_brush_);
    }

    WizardOutcome Run();

private:
    bool CreateFactories();
    bool EnsureDevice();
    void ReleaseDevice() { SafeRelease(brush_); SafeRelease(logo_); SafeRelease(logo_small_); SafeRelease(rt_); SafeRelease(window_rt_); }
    void LoadLogo();
    float Dpi() const { return static_cast<float>(dpi_); }
    float Scale() const { return dpi_ / 96.f; }

    void Fill(const D2D1_RECT_F& r, D2D1_COLOR_F c, float radius = 0);
    void Stroke(const D2D1_RECT_F& r, D2D1_COLOR_F c, float radius = 0, float width = 1);
    void Line(float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float w = 1.3f);
    IDWriteTextFormat* Fmt(float size, DWRITE_FONT_WEIGHT weight);
    IDWriteTextLayout* Layout(const std::wstring& s, float size, DWRITE_FONT_WEIGHT w, float max_w, float max_h,
                              bool wrap, DWRITE_TEXT_ALIGNMENT align);
    void Text(const std::wstring& s, D2D1_RECT_F r, float size, D2D1_COLOR_F c,
              DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
              bool wrap = false);
    float TextWidth(const std::wstring& s, float size, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_NORMAL);
    float TextHeight(const std::wstring& s, float size, float max_w, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_NORMAL);
    void Arc(float cx, float cy, float r, float start_deg, float sweep_deg, D2D1_COLOR_F c, float width,
             ID2D1Brush* brush = nullptr);
    void Polyline(std::initializer_list<D2D1_POINT_2F> pts, D2D1_COLOR_F c, float w, bool closed = false);

    void Hit(int id, const D2D1_RECT_F& r, bool focusable = true);
    enum class Btn { Normal, Primary, Ghost, Danger };
    float Button(int id, const std::wstring& label, float x, float y, Btn style, float min_w = 0, float h = 32,
                 bool align_right = false, float font = 13.f, float radius = 5.f, int icon = 0);
    void Toggle(int id, bool on, float right, float cy, bool enabled = true);
    void Checkbox(int id, bool on, float x, float y);
    void FocusRing(int id, const D2D1_RECT_F& r, float radius);
    void Icon(int kind, float x, float y, D2D1_COLOR_F c);

    void Paint();
    void PaintTitleBar();
    void PaintPage(Page p, float dx, float alpha);
    void PaintWelcome();
    void PaintOptions();
    void PaintInstall();
    void PaintDone();
    void PaintError();
    void PaintDialog();
    void PaintLockDialog();
    void PaintUninstall();

    LRESULT Proc(UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK StaticProc(HWND h, UINT m, WPARAM w, LPARAM l);
    void Activate(int id);
    void Show(Page p);
    void StartInstall();
    void EngineThread(InstallRequest request);
    void StartUninstall();
    void UninstallThread(UninstallRequest request);
    void BrowseApp();
    void LayoutEdits();
    void CreateEdits();
    void SyncFromEdits();
    int HitTest(float x, float y) const;
    void MoveFocus(bool back);
    std::vector<int> StepsList() const;
    bool Animating() const;
    bool GlowAnimating() const;
    void Invalidate() { InvalidateRect(hwnd_, nullptr, FALSE); }
    void CloseWith(int code) { outcome_.exit_code = code; DestroyWindow(hwnd_); }
    const wchar_t* T(Str s) const { return openuu::setup::Text(lang_, s); }

    Payload* payload_;
    bool uninstall_ = false, cleanup_ = true, service_installed_ = false;
    UninstallRequest ureq_;
    UnState un_state_ = UnState::Idle;
    std::atomic<int> un_percent_{0};
    std::wstring un_item_;
    UninstallResult ures_;
    std::wstring self_;
    InstallRequest req_;
    Lang lang_;
    Theme theme_;
    uint64_t total_bytes_ = 0;
    WizardOutcome outcome_;

    HWND hwnd_ = nullptr, app_edit_ = nullptr;
    HFONT edit_font_ = nullptr;
    HBRUSH edit_brush_ = nullptr;
    UINT dpi_ = 96;
    ID2D1Factory* d2d_ = nullptr;
    IDWriteFactory* dwrite_ = nullptr;
    IWICImagingFactory* wic_ = nullptr;
    ID2D1RenderTarget* rt_ = nullptr;
    ID2D1HwndRenderTarget* window_rt_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    ID2D1Bitmap* logo_ = nullptr;
    ID2D1Bitmap* logo_small_ = nullptr;
    std::map<int, IDWriteTextFormat*> formats_;
    std::wstring font_family_;

    struct HitRect { int id; D2D1_RECT_F r; bool focusable; };
    std::vector<HitRect> hits_;
    int hover_ = kNone, pressed_ = kNone, focus_ = kNone;
    bool keyboard_focus_ = false;
    D2D1_RECT_F app_edit_rect_{};
    bool app_edit_visible_ = false;

    Page page_ = Page::Welcome, prev_page_ = Page::Welcome;
    ULONGLONG page_time_ = 0;
    Dialog dialog_ = Dialog::None;
    ULONGLONG dialog_time_ = 0;
    bool agree_ = true;
    ULONGLONG agree_flash_ = 0;
    std::wstring path_error_;

    std::thread worker_;
    std::atomic<uint64_t> done_bytes_{0};
    std::atomic<bool> paused_{false}, cancel_{false}, committing_{false};
    std::mutex file_mutex_;
    std::wstring current_file_;
    Phase phase_ = Phase::Preparing;
    float shown_progress_ = 0;
    InstallResult result_;
    bool engine_done_ = false;
    ULONGLONG done_time_ = 0;
    ULONGLONG glow_frame_ = 0;
    FileLockReport locked_report_;
    FileLockReport displayed_locks_;
    float lock_scroll_ = 0, lock_scroll_max_ = 0;
    HANDLE busy_answer_event_ = nullptr;
    std::atomic<bool> busy_retry_{false};
    std::atomic<bool> end_locks_{false}, end_locks_failed_{false};
    int slide_ = 0;
    ULONGLONG slide_time_ = 0;
};

bool Wizard::CreateFactories() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(&dwrite_))))
        return false;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));
    IDWriteFontCollection* fonts = nullptr;
    dwrite_->GetSystemFontCollection(&fonts);
    auto has = [&](const wchar_t* name) {
        UINT32 index = 0;
        BOOL exists = FALSE;
        return fonts && SUCCEEDED(fonts->FindFamilyName(name, &index, &exists)) && exists;
    };
    font_family_ = L"Segoe UI";
    if (lang_ != Lang::En) {
        for (const wchar_t* family : {L"Microsoft YaHei UI", L"Microsoft YaHei", L"Microsoft JhengHei UI", L"Microsoft JhengHei"}) {
            if (has(family)) { font_family_ = family; break; }
        }
    }
    SafeRelease(fonts);
    return true;
}

bool Wizard::EnsureDevice() {
    if (rt_) return true;
    RECT rc;
    GetClientRect(hwnd_, &rc);
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
                                                    Dpi(), Dpi());
    if (FAILED(d2d_->CreateHwndRenderTarget(
            props, D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right, rc.bottom)), &window_rt_)))
        return false;
    rt_ = window_rt_;
    rt_->AddRef();
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->CreateSolidColorBrush(theme_.text, &brush_);
    LoadLogo();
    return true;
}

void Wizard::LoadLogo() {
    if (!wic_) return;
    auto load = [&](float dips) -> ID2D1Bitmap* {
        const int px = static_cast<int>(std::lround(dips * Scale()));
        HICON icon = nullptr;
        if (FAILED(LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), px, px, &icon))) return nullptr;
        ID2D1Bitmap* out = nullptr;
        IWICBitmap* bitmap = nullptr;
        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(wic_->CreateBitmapFromHICON(icon, &bitmap)) && SUCCEEDED(wic_->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(bitmap, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                       WICBitmapPaletteTypeCustom)))
            rt_->CreateBitmapFromWicBitmap(conv, nullptr, &out);
        SafeRelease(conv);
        SafeRelease(bitmap);
        DestroyIcon(icon);
        return out;
    };
    logo_ = load(96);
    logo_small_ = load(16);
}

void Wizard::Fill(const D2D1_RECT_F& r, D2D1_COLOR_F c, float radius) {
    brush_->SetColor(c);
    if (radius > 0) rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush_);
    else rt_->FillRectangle(r, brush_);
}

void Wizard::Stroke(const D2D1_RECT_F& r, D2D1_COLOR_F c, float radius, float width) {
    brush_->SetColor(c);
    const float h = width / 2;
    const D2D1_RECT_F in{r.left + h, r.top + h, r.right - h, r.bottom - h};
    if (radius > 0) rt_->DrawRoundedRectangle(D2D1::RoundedRect(in, radius, radius), brush_, width);
    else rt_->DrawRectangle(in, brush_, width);
}

void Wizard::Line(float x1, float y1, float x2, float y2, D2D1_COLOR_F c, float w) {
    brush_->SetColor(c);
    rt_->DrawLine({x1, y1}, {x2, y2}, brush_, w);
}

IDWriteTextFormat* Wizard::Fmt(float size, DWRITE_FONT_WEIGHT weight) {
    const int key = static_cast<int>(size * 10) * 1000 + weight;
    auto it = formats_.find(key);
    if (it != formats_.end()) return it->second;
    IDWriteTextFormat* f = nullptr;
    const wchar_t* locale = lang_ == Lang::ZhHans ? L"zh-CN" : lang_ == Lang::ZhHant ? L"zh-TW" : L"en-US";
    dwrite_->CreateTextFormat(font_family_.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                              DWRITE_FONT_STRETCH_NORMAL, size, locale, &f);
    formats_[key] = f;
    return f;
}

IDWriteTextLayout* Wizard::Layout(const std::wstring& s, float size, DWRITE_FONT_WEIGHT w, float max_w, float max_h,
                                  bool wrap, DWRITE_TEXT_ALIGNMENT align) {
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dwrite_->CreateTextLayout(s.c_str(), static_cast<UINT32>(s.size()), Fmt(size, w), max_w, max_h,
                                         &layout)))
        return nullptr;
    layout->SetTextAlignment(align);
    layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!wrap) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        IDWriteInlineObject* sign = nullptr;
        dwrite_->CreateEllipsisTrimmingSign(Fmt(size, w), &sign);
        layout->SetTrimming(&trim, sign);
        SafeRelease(sign);
    }
    return layout;
}

void Wizard::Text(const std::wstring& s, D2D1_RECT_F r, float size, D2D1_COLOR_F c, DWRITE_FONT_WEIGHT w,
                  DWRITE_TEXT_ALIGNMENT align, bool wrap) {
    if (s.empty() || r.right <= r.left) return;
    IDWriteTextLayout* layout = Layout(s, size, w, r.right - r.left, r.bottom - r.top, wrap, align);
    if (!layout) return;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    float y = r.top;
    if (!wrap) y = r.top + std::max(0.f, (r.bottom - r.top - m.height) / 2);
    brush_->SetColor(c);
    rt_->DrawTextLayout({r.left, y}, layout, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    layout->Release();
}

float Wizard::TextWidth(const std::wstring& s, float size, DWRITE_FONT_WEIGHT w) {
    IDWriteTextLayout* layout = Layout(s, size, w, 4000, 200, false, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (!layout) return 0;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.widthIncludingTrailingWhitespace;
}

float Wizard::TextHeight(const std::wstring& s, float size, float max_w, DWRITE_FONT_WEIGHT w) {
    IDWriteTextLayout* layout = Layout(s, size, w, max_w, 2000, true, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (!layout) return 0;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.height;
}

void Wizard::Arc(float cx, float cy, float r, float start_deg, float sweep_deg, D2D1_COLOR_F c, float width,
                 ID2D1Brush* brush) {
    if (sweep_deg <= 0.01f) return;
    sweep_deg = std::min(sweep_deg, 359.99f);
    ID2D1PathGeometry* geo = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(d2d_->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sink))) { SafeRelease(geo); return; }
    auto at = [&](float deg) {
        const float a = deg * kPi / 180.f;
        return D2D1::Point2F(cx + r * std::cos(a), cy + r * std::sin(a));
    };
    sink->BeginFigure(at(start_deg), D2D1_FIGURE_BEGIN_HOLLOW);
    float done = 0;
    while (done < sweep_deg) {
        const float part = std::min(180.f, sweep_deg - done);
        done += part;
        sink->AddArc(D2D1::ArcSegment(at(start_deg + done), D2D1::SizeF(r, r), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                                      D2D1_ARC_SIZE_SMALL));
    }
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    ID2D1StrokeStyle* style = nullptr;
    d2d_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND), nullptr, 0, &style);
    brush_->SetColor(c);
    rt_->DrawGeometry(geo, brush ? brush : brush_, width, style);
    SafeRelease(style);
    SafeRelease(sink);
    SafeRelease(geo);
}

void Wizard::Polyline(std::initializer_list<D2D1_POINT_2F> pts, D2D1_COLOR_F c, float w, bool closed) {
    ID2D1PathGeometry* geo = nullptr;
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(d2d_->CreatePathGeometry(&geo)) || FAILED(geo->Open(&sink))) { SafeRelease(geo); return; }
    auto it = pts.begin();
    sink->BeginFigure(*it, D2D1_FIGURE_BEGIN_HOLLOW);
    for (++it; it != pts.end(); ++it) sink->AddLine(*it);
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    ID2D1StrokeStyle* style = nullptr;
    d2d_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                        D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                            nullptr, 0, &style);
    brush_->SetColor(c);
    rt_->DrawGeometry(geo, brush_, w, style);
    SafeRelease(style);
    SafeRelease(sink);
    SafeRelease(geo);
}

void Wizard::Icon(int kind, float x, float y, D2D1_COLOR_F c) {
    brush_->SetColor(c);
    const float w = 1.3f;
    switch (kind) {
        case 1:  // folder
            Polyline({{x + 2.5f, y + 14.5f}, {x + 2.5f, y + 5.5f}, {x + 4, y + 4}, {x + 7.6f, y + 4}, {x + 9.2f, y + 5.8f},
                      {x + 16, y + 5.8f}, {x + 17.5f, y + 7.3f}, {x + 17.5f, y + 14.5f}, {x + 16, y + 16}, {x + 4, y + 16}},
                     c, w, true);
            break;
        case 2:  // shield / watchdog service
            Polyline({{x + 10, y + 2.5f}, {x + 16.5f, y + 5}, {x + 16.5f, y + 10}, {x + 10, y + 17.5f},
                      {x + 3.5f, y + 10}, {x + 3.5f, y + 5}}, c, w, true);
            break;
        case 5:  // monitor
            rt_->DrawRoundedRectangle(D2D1::RoundedRect({x + 2.5f, y + 3.5f, x + 17.5f, y + 14}, 1.5f, 1.5f), brush_, w);
            Line(x + 7, y + 17, x + 13, y + 17, c, w);
            Line(x + 10, y + 14, x + 10, y + 17, c, w);
            break;
        case 6:  // gear (14 px)
            rt_->DrawEllipse(D2D1::Ellipse({x + 7, y + 7}, 2, 2), brush_, w);
            for (int i = 0; i < 8; ++i) {
                const float a = i * kPi / 4;
                Line(x + 7 + 4.2f * std::cos(a), y + 7 + 4.2f * std::sin(a), x + 7 + 6 * std::cos(a),
                     y + 7 + 6 * std::sin(a), c, w);
            }
            break;
        case 7:  // back chevron (14 px)
            Polyline({{x + 9, y + 1.5f}, {x + 3.5f, y + 7}, {x + 9, y + 12.5f}}, c, 1.5f);
            break;
        case 8:  // warning triangle
            Polyline({{x + 10, y + 2}, {x + 18.5f, y + 17}, {x + 1.5f, y + 17}}, c, 1.5f, true);
            Line(x + 10, y + 7.5f, x + 10, y + 11.5f, c, 1.6f);
            Line(x + 10, y + 14.2f, x + 10, y + 14.4f, c, 1.8f);
            break;
        case 9:  // info circle
            rt_->DrawEllipse(D2D1::Ellipse({x + 10, y + 10}, 7.5f, 7.5f), brush_, w);
            Line(x + 10, y + 9, x + 10, y + 14, c, 1.5f);
            Line(x + 10, y + 6, x + 10, y + 6.3f, c, 1.8f);
            break;
    }
}

void Wizard::Hit(int id, const D2D1_RECT_F& r, bool focusable) { hits_.push_back({id, r, focusable}); }

void Wizard::FocusRing(int id, const D2D1_RECT_F& r, float radius) {
    if (!keyboard_focus_ || focus_ != id) return;
    Stroke({r.left - 3, r.top - 3, r.right + 3, r.bottom + 3}, theme_.text, radius + 3, 2);
}

float Wizard::Button(int id, const std::wstring& label, float x, float y, Btn style, float min_w, float h,
                     bool align_right, float font, float radius, int icon) {
    const DWRITE_FONT_WEIGHT weight =
        style == Btn::Primary || style == Btn::Danger ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
    const float icon_w = icon ? 22.f : 0.f;
    const float w = std::max(min_w, TextWidth(label, font, weight) + 32 + icon_w);
    if (align_right) x -= w;
    const D2D1_RECT_F r{x, y, x + w, y + h};
    const bool hot = hover_ == id, down = pressed_ == id && hot;
    D2D1_COLOR_F bg{}, fg = theme_.text;
    switch (style) {
        case Btn::Primary:
            bg = down ? theme_.accent_press : hot ? theme_.accent_hover : theme_.accent;
            fg = theme_.accent_text;
            break;
        case Btn::Danger:
            bg = hot ? Hex(0xD23B2C) : Hex(0xC42B1C);
            fg = Hex(0xFFFFFF);
            break;
        case Btn::Ghost:
            bg = hot ? theme_.hover : D2D1_COLOR_F{0, 0, 0, 0};
            fg = hot ? theme_.text : theme_.text2;
            break;
        case Btn::Normal:
            bg = down ? theme_.press : hot ? theme_.hover : theme_.card_strong;
            break;
    }
    if (bg.a > 0) Fill(r, bg, radius);
    if (style == Btn::Normal) Stroke(r, theme_.stroke, radius);
    if (style == Btn::Primary) Line(r.left + radius, r.bottom - .5f, r.right - radius, r.bottom - .5f, Hex(0, .18f), 1);
    const float tw = TextWidth(label, font, weight);
    float tx = x + (w - tw - icon_w) / 2;
    if (icon) {
        float center_y = y + h / 2;
        if (auto* layout = Layout(label, font, weight, tw + 1, h, false, DWRITE_TEXT_ALIGNMENT_LEADING)) {
            DWRITE_TEXT_METRICS metrics{};
            DWRITE_OVERHANG_METRICS ink{};
            if (SUCCEEDED(layout->GetMetrics(&metrics)) && SUCCEEDED(layout->GetOverhangMetrics(&ink)))
                center_y = y + std::max(0.f, (h - metrics.height) / 2) + (h - ink.top + ink.bottom) / 2;
            layout->Release();
        }
        Icon(icon, tx, center_y - 7, fg);
        tx += icon_w;
    }
    Text(label, {tx, y, tx + tw + 1, y + h}, font, fg, weight);
    FocusRing(id, r, radius);
    Hit(id, r);
    return w;
}

void Wizard::Toggle(int id, bool on, float right, float cy, bool enabled) {
    const D2D1_RECT_F r{right - 40, cy - 10, right, cy + 10};
    const bool hot = enabled && hover_ == id;
    const float a = enabled ? 1.f : .45f;
    if (on) Fill(r, WithAlpha(theme_.accent, a), 10);
    else { Fill(r, WithAlpha(theme_.input, a), 10); Stroke(r, WithAlpha(theme_.input_line, a), 10); }
    const float knob = hot ? 6.f : 5.f;
    const float kx = on ? r.right - 10 : r.left + 10;
    brush_->SetColor(WithAlpha(on ? theme_.accent_text : theme_.text2, a));
    rt_->FillEllipse(D2D1::Ellipse({kx, cy}, knob, knob), brush_);
    Text(on ? T(Str::On) : T(Str::Off), {right - 110, cy - 10, right - 50, cy + 10}, 12, WithAlpha(theme_.text2, a),
         DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    FocusRing(id, r, 10);
    if (enabled) Hit(id, {r.left - 4, r.top - 6, r.right + 4, r.bottom + 6});
}

void Wizard::Checkbox(int id, bool on, float x, float y) {
    const D2D1_RECT_F r{x, y, x + 18, y + 18};
    const bool flash = agree_flash_ && GetTickCount64() - agree_flash_ < 900;
    if (on) Fill(r, theme_.accent, 4);
    else { Fill(r, theme_.input, 4); Stroke(r, flash ? theme_.danger : theme_.input_line, 4, flash ? 2.f : 1.f); }
    if (on) Polyline({{x + 4.5f, y + 9.5f}, {x + 7.5f, y + 12.5f}, {x + 13.5f, y + 6}}, theme_.accent_text, 1.8f);
    FocusRing(id, r, 4);
}

void Wizard::Paint() {
    if (!EnsureDevice()) return;
    hits_.clear();
    app_edit_visible_ = false;
    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    {
        D2D1_GRADIENT_STOP stops[] = {{0, theme_.mica1}, {.55f, theme_.mica2}, {1, theme_.mica2}};
        ID2D1GradientStopCollection* coll = nullptr;
        ID2D1LinearGradientBrush* grad = nullptr;
        rt_->CreateGradientStopCollection(stops, 3, &coll);
        if (coll && SUCCEEDED(rt_->CreateLinearGradientBrush({{0, 0}, {kW, kH}}, coll, &grad)))
            rt_->FillRectangle({0, 0, kW, kH}, grad);
        SafeRelease(grad);
        SafeRelease(coll);
    }
    PaintTitleBar();

    const float t = std::min(1.f, (GetTickCount64() - page_time_) / 420.f);
    const float ease = EaseOut(t);
    rt_->PushAxisAlignedClip({0, kTitle, kW, kH}, D2D1_ANTIALIAS_MODE_ALIASED);
    if (t < 1 && prev_page_ != page_) PaintPage(prev_page_, -24 * ease, 1 - std::min(1.f, t * 1.6f));
    const size_t first_hit = hits_.size();
    PaintPage(page_, 24 * (1 - ease), std::min(1.f, t * 1.3f));
    if (t < 1) hits_.resize(first_hit);
    rt_->PopAxisAlignedClip();
    if (dialog_ != Dialog::None) PaintDialog();

    if (rt_->EndDraw() == D2DERR_RECREATE_TARGET) ReleaseDevice();
    LayoutEdits();
}

void Wizard::PaintTitleBar() {
    if (logo_small_) rt_->DrawBitmap(logo_small_, {14, 12, 30, 28}, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    Text(T(uninstall_ ? Str::UnWindowTitle : Str::WindowTitle), {40, 0, 400, kTitle}, 12, theme_.text2);
    const D2D1_RECT_F min_r{kW - 92, 0, kW - 46, kTitle}, close_r{kW - 46, 0, kW, kTitle};
    if (hover_ == kMin) Fill(min_r, theme_.hover);
    if (hover_ == kCloseX) Fill(close_r, Hex(0xC42B1C));
    Line(min_r.left + 18, 20.5f, min_r.left + 28, 20.5f, theme_.text, 1);
    const D2D1_COLOR_F xc = hover_ == kCloseX ? Hex(0xFFFFFF) : theme_.text;
    Line(close_r.left + 18, 15.5f, close_r.left + 28, 25.5f, xc, 1);
    Line(close_r.left + 28, 15.5f, close_r.left + 18, 25.5f, xc, 1);
    Hit(kMin, min_r, false);
    const bool can_close = !(page_ == Page::Install && committing_) && un_state_ != UnState::Running;
    if (can_close) Hit(kCloseX, close_r, false);
}

void Wizard::PaintPage(Page p, float dx, float alpha) {
    if (alpha <= 0.01f) return;
    rt_->SetTransform(D2D1::Matrix3x2F::Translation(dx, 0));
    ID2D1Layer* layer = nullptr;
    const bool fade = alpha < .999f;
    if (fade && SUCCEEDED(rt_->CreateLayer(&layer)))
        rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                             D2D1::IdentityMatrix(), alpha),
                       layer);
    switch (p) {
        case Page::Welcome: PaintWelcome(); break;
        case Page::Options: PaintOptions(); break;
        case Page::Install: PaintInstall(); break;
        case Page::Done: PaintDone(); break;
        case Page::Error: PaintError(); break;
        case Page::Uninstall: PaintUninstall(); break;
    }
    if (layer) { rt_->PopLayer(); layer->Release(); }
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
}

void Wizard::PaintWelcome() {
    {
        const float cx = kW / 2, cy = 102 + kWelcomeDy;
        const D2D1_COLOR_F gold = Hex(0x1E88FF), hot = Hex(0x5CC8FF), core = Hex(0xD8F4FF);
        const float k = theme_.dark ? 1.15f : 1.f;
        const float t = GlowAnimating() ? static_cast<float>(GetTickCount64() % 36000) / 1000.f : 0.f;
        const float breath = GlowAnimating() ? .5f - .5f * std::cos(2 * kPi * t / 3.6f) : .7f;
        const float drift = 2 * kPi * t / 9.f, orbit = 2 * kPi * t / 12.f, counter = -2 * kPi * t / 18.f;
        auto glow = [&](D2D1_POINT_2F c, float rx, float ry, std::initializer_list<D2D1_GRADIENT_STOP> list) {
            ID2D1GradientStopCollection* coll = nullptr;
            ID2D1RadialGradientBrush* brush = nullptr;
            rt_->CreateGradientStopCollection(list.begin(), static_cast<UINT32>(list.size()), &coll);
            if (coll && SUCCEEDED(rt_->CreateRadialGradientBrush(
                            D2D1::RadialGradientBrushProperties(c, {0, 0}, rx, ry), coll, &brush)))
                rt_->FillEllipse(D2D1::Ellipse(c, rx, ry), brush);
            SafeRelease(brush);
            SafeRelease(coll);
        };
        const D2D1_COLOR_F wash = theme_.dark ? Hex(0x3B9EFF) : Hex(0xBAE6FD);
        const float wa = theme_.dark ? .06f : .13f;
        glow({cx, cy - 20}, 380, 380, {{0, WithAlpha(wash, wa)}, {.45f, WithAlpha(wash, wa * .45f)}, {1, WithAlpha(wash, 0)}});
        glow({cx + 14 * std::cos(drift), cy + 9 * std::sin(drift)}, 175, 175,
             {{0, WithAlpha(gold, .20f * k)}, {.38f, WithAlpha(gold, .13f * k)}, {.62f, WithAlpha(hot, .05f * k)},
              {1, WithAlpha(hot, 0)}});
        if (GlowAnimating()) {
            glow({cx + 72 * std::cos(orbit), cy + 40 * std::sin(orbit)}, 110, 110,
                 {{0, WithAlpha(hot, .24f * k)}, {.45f, WithAlpha(gold, .10f * k)}, {1, WithAlpha(gold, 0)}});
            glow({cx + 62 * std::cos(counter + kPi), cy + 34 * std::sin(counter + kPi)}, 96, 96,
                 {{0, WithAlpha(core, .20f * k)}, {.5f, WithAlpha(hot, .07f * k)}, {1, WithAlpha(hot, 0)}});
        }
        const float dk = k * (.55f + .45f * breath), dr = 128 * (.88f + .20f * breath);
        glow({cx, cy}, dr, dr, {{0, WithAlpha(core, .65f * dk)}, {.12f, WithAlpha(hot, .50f * dk)}, {.32f, WithAlpha(gold, .28f * dk)},
                                {.58f, WithAlpha(gold, .09f * dk)}, {.82f, WithAlpha(gold, .02f * dk)}, {1, WithAlpha(gold, 0)}});
    }
    if (logo_) rt_->DrawBitmap(logo_, {kW / 2 - 48, 54 + kWelcomeDy, kW / 2 + 48, 150 + kWelcomeDy}, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);

    const std::wstring version(payload_->Info().version.begin(), payload_->Info().version.end());
    const float name_w = TextWidth(L"OpenUU", 28, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const float badge_w = TextWidth(version, 12, DWRITE_FONT_WEIGHT_MEDIUM) + 14;
    const float x0 = (kW - name_w - 8 - badge_w) / 2;
    Text(L"OpenUU", {x0, 164 + kWelcomeDy, x0 + name_w + 2, 200 + kWelcomeDy}, 28, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const D2D1_RECT_F badge{x0 + name_w + 8, 173 + kWelcomeDy, x0 + name_w + 8 + badge_w, 193 + kWelcomeDy};
    Fill(badge, theme_.card_strong, 10);
    Stroke(badge, theme_.stroke, 10);
    Text(version, badge, 12, theme_.text2, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER);
    Text(T(Str::Tagline), {48, 204 + kWelcomeDy, kW - 48, 226 + kWelcomeDy}, 13.5f, theme_.text2, DWRITE_FONT_WEIGHT_NORMAL,
         DWRITE_TEXT_ALIGNMENT_CENTER);

    const std::wstring label = T(req_.upgrade ? Str::Upgrade : Str::Install);
    const float bw = std::max(220.f, TextWidth(label, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 64);
    Button(kInstall, label, (kW - bw) / 2, 252 + kWelcomeDy, Btn::Primary, bw, 44, false, 15, 8);

    const std::wstring to = std::wstring(T(Str::InstallTo)) + L" ";
    const std::wstring need = std::wstring(L" \u00b7 ") + Format(T(Str::Needs), std::to_wstring((total_bytes_ + 1048575) / 1048576));
    const float to_w = TextWidth(to, 12), need_w = TextWidth(need, 12);
    const float path_w = std::min(300.f, TextWidth(req_.app_dir, 12) + 1);
    float x = (kW - to_w - path_w - need_w) / 2;
    Text(to, {x, 306 + kWelcomeDy, x + to_w + 1, 326 + kWelcomeDy}, 12, theme_.text3);
    x += to_w;
    Text(req_.app_dir, {x, 306 + kWelcomeDy, x + path_w, 326 + kWelcomeDy}, 12, theme_.text2);
    x += path_w;
    Text(need, {x, 306 + kWelcomeDy, x + need_w + 1, 326 + kWelcomeDy}, 12, theme_.text3);

    const float fy = kH - 16 - 32;
    Checkbox(kAgree, agree_, 20, fy + 7);
    const std::wstring agree = std::wstring(T(Str::Agree)) + L" ";
    const float agree_w = TextWidth(agree, 12);
    Text(agree, {46, fy, 46 + agree_w + 1, fy + 32}, 12, theme_.text2);
    Hit(kAgree, {18, fy + 4, 46 + agree_w, fy + 28});
    const float lic_w = TextWidth(T(Str::License), 12);
    const D2D1_RECT_F lic{46 + agree_w, fy + 6, 46 + agree_w + lic_w + 1, fy + 26};
    Text(T(Str::License), {lic.left, fy, lic.right, fy + 32}, 12, theme_.accent);
    if (hover_ == kLicense) Line(lic.left, fy + 23, lic.right, fy + 23, theme_.accent, 1);
    FocusRing(kLicense, lic, 2);
    Hit(kLicense, lic);
    Button(kToOptions, T(Str::Custom), kW - 20, fy, Btn::Ghost, 0, 32, true, 13, 5, 6);
}

void Wizard::PaintOptions() {
    const D2D1_RECT_F back{28, kTitle + 4, 60, kTitle + 36};
    if (hover_ == kBack) Fill(back, theme_.hover, 5);
    Icon(7, 37, kTitle + 13, theme_.text);
    FocusRing(kBack, back, 5);
    Hit(kBack, back);
    Text(T(Str::Custom), {72, kTitle + 4, 600, kTitle + 36}, 20, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);

    const float view_top = kTitle + 54, view_bottom = kH - 61;
    float y = view_top + 10;
    const float L = 28, R = kW - 28;

    auto section = [&](Str s) {
        Text(T(s), {L + 2, y, R, y + 18}, 12, theme_.text2, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        y += 28;
    };

    auto card = [&](int icon, Str title, Str sub, bool wide_text = false) {
        const float sub_right = wide_text ? R - 130 : R - 340;
        const float sub_height = wide_text ? TextHeight(T(sub), 12, sub_right - L - 50) : 18.f;
        const D2D1_RECT_F r{L, y, R, y + std::max(64.f, sub_height + 44.f)};
        Fill(r, theme_.card, 7);
        Stroke(r, theme_.stroke, 7);
        Icon(icon, L + 16, y + 22, WithAlpha(theme_.text, .9f));
        Text(T(title), {L + 50, y + 13, wide_text ? R - 130 : R - 340, y + 33}, 13.5f, theme_.text);
        Text(T(sub), {L + 50, y + 33, sub_right, y + 33 + sub_height}, 12,
             theme_.text2, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, wide_text);
        return r;
    };

    // 1. App folder + disk space
    section(Str::SecLocation);
    const auto app_card = card(1, Str::AppDir, Str::AppDirSub);
    {
        const float bw = TextWidth(T(Str::Browse), 13) + 32;
        const float right = app_card.right - 16;
        const float bx = right - bw;
        const float width = 270.f;
        const D2D1_RECT_F in{bx - 8 - width, app_card.top + 16, bx - 8, app_card.top + 48};
        const bool focused = GetFocus() == app_edit_;
        Fill(in, focused ? theme_.input_hover : theme_.input, 5);
        Stroke(in, theme_.stroke, 5);
        Line(in.left + 3, in.bottom - (focused ? 1.f : .5f), in.right - 3, in.bottom - (focused ? 1.f : .5f),
             focused ? theme_.accent : theme_.input_line, focused ? 2.f : 1.f);
        app_edit_rect_ = {in.left + 9, in.top + 8, in.right - 8, in.bottom - 7};
        app_edit_visible_ = true;
        const bool edit_shown = dialog_ == Dialog::None && GetTickCount64() - page_time_ >= 420;
        if (!edit_shown) Text(req_.app_dir, app_edit_rect_, 12.5f, theme_.text);
        Hit(kAppEdit, in);
        Button(kBrowseApp, T(Str::Browse), bx, app_card.top + 16, Btn::Normal, bw);
    }
    y = app_card.bottom + 8;
    {
        const std::wstring root = RootOf(req_.app_dir);
        ULARGE_INTEGER free_bytes{}, total{};
        const bool known = !root.empty() && GetDiskFreeSpaceExW((root + L"\\").c_str(), &free_bytes, &total, nullptr);
        const std::wstring need = Format(T(Str::Needs), std::to_wstring((total_bytes_ + 1048575) / 1048576));
        Text(path_error_.empty() ? need : path_error_, {L + 2, y, R - 200, y + 16}, 11.5f,
             path_error_.empty() ? theme_.text3 : theme_.danger);
        if (known) {
            Text(Format(T(Str::SpaceFree), root, FormatSize(free_bytes.QuadPart)), {R - 300, y, R - 2, y + 16}, 11.5f,
                 theme_.text3, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
            const float used = total.QuadPart ? 1.f - float(free_bytes.QuadPart) / float(total.QuadPart) : 0;
            Fill({L + 2, y + 22, R - 2, y + 25}, theme_.divider, 1.5f);
            Fill({L + 2, y + 22, L + 2 + (R - L - 4) * used, y + 25}, theme_.accent, 1.5f);
        }
        y += 42;
    }

    // 2. Desktop shortcut
    section(Str::SecOther);
    const auto dk_card = card(5, Str::OptDesktop, Str::OptDesktopSub, true);
    Toggle(kTglDesktop, req_.tasks.desktop_icon, dk_card.right - 16, dk_card.top + 32);

    // Footer
    Line(0, view_bottom + .5f, kW, view_bottom + .5f, theme_.divider, 1);
    const std::wstring label = T(req_.upgrade ? Str::Upgrade : Str::Install);
    const float iw = Button(kOptInstall, label, kW - 28, view_bottom + 12, Btn::Primary, 120, 32, true);
    Button(kOptBack, T(Str::Back), kW - 28 - iw - 8, view_bottom + 12, Btn::Normal, 0, 32, true);
}

std::vector<int> Wizard::StepsList() const {
    return {0, 1, 2};  // extract, register, finish
}

void Wizard::PaintInstall() {
    const auto steps = StepsList();
    int current = 0;
    float target = 0;
    const float extract = total_bytes_ ? float(done_bytes_.load()) / float(total_bytes_) : 0;
    switch (phase_) {
        case Phase::Preparing: case Phase::Extracting: target = .82f * extract; current = 0; break;
        case Phase::Closing: target = .84f; current = 0; break;
        case Phase::Replacing: target = .90f; current = 0; break;
        case Phase::Registering: target = .95f; current = 1; break;
        case Phase::Done: target = 1.f; current = 3; break;
    }
    shown_progress_ += (target - shown_progress_) * .18f;
    if (target - shown_progress_ < .002f) shown_progress_ = target;

    const float cx = 44 + 66, cy = 96 + 66;
    Arc(cx, cy, 58, 0, 360, theme_.divider, 6);
    {
        D2D1_GRADIENT_STOP stops[] = {{0, theme_.accent}, {1, Hex(0x38BDF8)}};
        ID2D1GradientStopCollection* coll = nullptr;
        ID2D1LinearGradientBrush* grad = nullptr;
        rt_->CreateGradientStopCollection(stops, 2, &coll);
        if (coll) rt_->CreateLinearGradientBrush({{cx - 66, cy - 66}, {cx + 66, cy + 66}}, coll, &grad);
        Arc(cx, cy, 58, -90, 360 * shown_progress_, theme_.accent, 6, grad);
        SafeRelease(grad);
        SafeRelease(coll);
    }
    const std::wstring pct = std::to_wstring(static_cast<int>(shown_progress_ * 100 + .001f));
    const float pw = TextWidth(pct, 30, DWRITE_FONT_WEIGHT_SEMI_BOLD), sw = TextWidth(L"%", 14, DWRITE_FONT_WEIGHT_MEDIUM);
    Text(pct, {cx - (pw + sw) / 2, cy - 22, cx - (pw + sw) / 2 + pw + 1, cy + 20}, 30, theme_.text,
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    Text(L"%", {cx - (pw + sw) / 2 + pw + 1, cy - 8, cx + (pw + sw) / 2 + 2, cy + 14}, 14, theme_.text2,
         DWRITE_FONT_WEIGHT_MEDIUM);

    const Str names[] = {Str::StepExtract, Str::StepRegister, Str::StepFinish};
    float y = 260;
    const float spin = (GetTickCount64() % 800) / 800.f * 360;
    for (size_t i = 0; i < steps.size(); ++i, y += 28) {
        const bool ok = static_cast<int>(i) < current, run = static_cast<int>(i) == current;
        const D2D1_COLOR_F c = ok ? theme_.text2 : run ? theme_.text : theme_.text3;
        const float dx = 44 + 8, dy = y + 13;
        if (ok) {
            brush_->SetColor(theme_.success);
            rt_->FillEllipse(D2D1::Ellipse({dx, dy}, 8, 8), brush_);
            Polyline({{dx - 3.5f, dy + .2f}, {dx - 1, dy + 2.6f}, {dx + 3.6f, dy - 2.4f}}, Hex(0xFFFFFF), 1.6f);
        } else if (run) {
            Arc(dx, dy, 7.25f, spin, 270, theme_.accent, 1.5f);
        } else {
            brush_->SetColor(c);
            rt_->DrawEllipse(D2D1::Ellipse({dx, dy}, 7.25f, 7.25f), brush_, 1.5f);
        }
        Text(T(names[steps[i]]), {70, y, 300, y + 26}, 12.5f, c);
        if (run && steps[i] == 0) {
            wchar_t sub[48];
            swprintf_s(sub, L"%.1f / %.0f MB", done_bytes_.load() / 1048576.0, total_bytes_ / 1048576.0);
            Text(sub, {250, y, 340, y + 26}, 11, theme_.text3, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
    }

    // Feature slides.
    const D2D1_RECT_F panel{360, 58, kW - 24, kH - 50};
    Fill(panel, theme_.card, 10);
    Stroke(panel, theme_.stroke, 10);
    if (GetTickCount64() - slide_time_ > 3200) { slide_ = (slide_ + 1) % 6; slide_time_ = GetTickCount64(); }
    const float st = std::min(1.f, (GetTickCount64() - slide_time_) / 500.f);
    const Str titles[] = {Str::S1Title, Str::S2Title, Str::S3Title, Str::S4Title, Str::S5Title, Str::S6Title};
    const Str texts[] = {Str::S1Text, Str::S2Text, Str::S3Text, Str::S4Text, Str::S5Text, Str::S6Text};
    const float text_h = TextHeight(T(texts[slide_]), 12.5f, panel.right - panel.left - 44);
    const D2D1_RECT_F art{panel.left + 22, panel.top + 22 + 10 * (1 - st), panel.right - 22,
                          panel.bottom - 30 - text_h - 38 + 10 * (1 - st)};
    ID2D1Layer* layer = nullptr;
    if (st < 1 && SUCCEEDED(rt_->CreateLayer(&layer)))
        rt_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                                             D2D1::IdentityMatrix(), st), layer);
    {
        D2D1_GRADIENT_STOP stops[] = {{0, WithAlpha(theme_.accent, .20f)}, {.7f, WithAlpha(theme_.accent, 0)}};
        ID2D1GradientStopCollection* coll = nullptr;
        ID2D1LinearGradientBrush* grad = nullptr;
        rt_->CreateGradientStopCollection(stops, 2, &coll);
        if (coll && SUCCEEDED(rt_->CreateLinearGradientBrush({{art.left, art.top}, {art.right, art.bottom}}, coll, &grad)))
            rt_->FillRoundedRectangle(D2D1::RoundedRect(art, 8, 8), grad);
        SafeRelease(grad);
        SafeRelease(coll);
        Stroke(art, theme_.stroke, 8);

        const float mx = art.left + 14, mw = art.right - art.left - 28;
        float my = art.top + 14;
        auto row = [&](float frac, bool hl) {
            Fill({mx, my, mx + mw * frac, my + 12}, hl ? WithAlpha(theme_.accent, .45f) : theme_.card_strong, 3);
            my += 18;
        };
        if (slide_ == 0) {
            // Remote screen preview frame + FPS badge
            const D2D1_RECT_F scr{mx, my, mx + mw, art.bottom - 34};
            Fill(scr, theme_.input, 6);
            Stroke(scr, WithAlpha(theme_.accent, .45f), 6);
            Fill({scr.left + 10, scr.top + 10, scr.left + 72, scr.top + 28}, WithAlpha(theme_.accent, .24f), 4);
            Text(L"4K 60FPS", {scr.left + 10, scr.top + 10, scr.left + 72, scr.top + 28}, 10.5f, theme_.accent,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            Fill({scr.right - 68, scr.top + 10, scr.right - 10, scr.top + 28}, WithAlpha(theme_.success, .22f), 4);
            Text(L"HEVC", {scr.right - 68, scr.top + 10, scr.right - 10, scr.top + 28}, 10.5f, theme_.success,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            my = scr.bottom + 8;
            row(.75f, true);
        } else if (slide_ == 1) {
            // Drag and drop onto Explorer target
            const float half = (mw - 10) / 2;
            Fill({mx, my, mx + half, my + 86}, theme_.input, 6);
            Stroke({mx, my, mx + half, my + 86}, theme_.stroke, 6);
            Fill({mx + 10, my + 14, mx + half - 10, my + 32}, theme_.card_strong, 4);
            Fill({mx + 10, my + 40, mx + half - 22, my + 58}, WithAlpha(theme_.accent, .38f), 4);
            Fill({mx + half + 10, my, mx + mw, my + 86}, WithAlpha(theme_.accent, .10f), 6);
            Stroke({mx + half + 10, my, mx + mw, my + 86}, WithAlpha(theme_.accent, .50f), 6);
            Icon(1, mx + half + 20, my + 12, theme_.accent);
            Fill({mx + half + 46, my + 16, mx + mw - 12, my + 28}, theme_.card_strong, 3);
            Fill({mx + half + 20, my + 44, mx + mw - 14, my + 62}, WithAlpha(theme_.accent, .32f), 4);
            my += 98;
            row(.68f, true);
        } else if (slide_ == 2) {
            // Ctrl+C / Ctrl+V bidirectional sync
            Fill({mx, my, mx + mw, my + 38}, theme_.input, 6);
            Stroke({mx, my, mx + mw, my + 38}, theme_.stroke, 6);
            Text(L"Ctrl + C  \u21C4  Ctrl + V", {mx, my, mx + mw, my + 38}, 12.f, theme_.accent,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            my += 50;
            row(1.f, true); row(.82f, false); row(.65f, false);
        } else if (slide_ == 3) {
            // Shield + Winlogon/UAC card
            Fill({mx, my, mx + mw, my + 68}, theme_.input, 6);
            Stroke({mx, my, mx + mw, my + 68}, WithAlpha(theme_.accent, .40f), 6);
            Icon(2, mx + 14, my + 24, theme_.accent);
            Fill({mx + 44, my + 18, mx + mw - 16, my + 30}, theme_.card_strong, 3);
            Fill({mx + 44, my + 38, mx + mw - 50, my + 50}, WithAlpha(theme_.success, .45f), 3);
            my += 80;
            row(.9f, false); row(.6f, false);
        } else if (slide_ == 4) {
            // Telemetry bar
            Fill({mx, my, mx + mw, my + 30}, theme_.input, 6);
            Stroke({mx, my, mx + mw, my + 30}, theme_.stroke, 6);
            Text(L"60 FPS   \u00b7   RTT 4 ms   \u00b7   18 Mbps", {mx, my, mx + mw, my + 30}, 11.f, theme_.text2,
                 DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
            my += 44;
            for (int b = 0; b < 5; ++b) {
                const float h = 24.f + (b % 3) * 14.f;
                Fill({mx + b * 24.f, my + 52 - h, mx + b * 24.f + 14.f, my + 52},
                     b == 3 ? theme_.accent : WithAlpha(theme_.accent, .42f), 3);
            }
        } else {
            // P2P nodes
            const float cy_n = my + 48;
            Fill({mx + 12, cy_n - 18, mx + 68, cy_n + 18}, theme_.input, 6);
            Stroke({mx + 12, cy_n - 18, mx + 68, cy_n + 18}, theme_.stroke, 6);
            Fill({mx + mw - 68, cy_n - 18, mx + mw - 12, cy_n + 18}, theme_.input, 6);
            Stroke({mx + mw - 68, cy_n - 18, mx + mw - 12, cy_n + 18}, WithAlpha(theme_.accent, .6f), 6);
            Line(mx + 74, cy_n, mx + mw - 74, cy_n, theme_.accent, 2.f);
            my += 92;
            row(.75f, true);
        }
    }
    Text(T(titles[slide_]), {art.left, art.bottom + 14, art.right, art.bottom + 34}, 15, theme_.text,
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    Text(T(texts[slide_]), {art.left, art.bottom + 38, art.right, art.bottom + 40 + text_h}, 12.5f, theme_.text2,
         DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    if (layer) { rt_->PopLayer(); layer->Release(); }
    {
        float x = panel.right - 16 - (14 + 5 * 5 + 5 * 5);
        for (int i = 0; i < 6; ++i) {
            const float w = i == slide_ ? 14.f : 5.f;
            const D2D1_RECT_F d{x, panel.bottom - 17, x + w, panel.bottom - 12};
            Fill(d, i == slide_ ? theme_.accent : theme_.text3, 2.5f);
            Hit(kDot0 + i, {d.left - 2, d.top - 5, d.right + 2, d.bottom + 5}, false);
            x += w + 5;
        }
    }

    std::wstring file;
    {
        std::lock_guard lock(file_mutex_);
        file = current_file_;
    }
    if (phase_ == Phase::Extracting && !file.empty())
        Text(req_.app_dir + L"\\" + file, {44, kH - 40, 44 + 420, kH - 20}, 12, theme_.text3);
    if (!committing_ && phase_ != Phase::Done)
        Button(kCancelInstall, T(Str::Cancel), kW - 20, kH - 44, Btn::Ghost, 0, 30, true, 12);
}

void Wizard::PaintDone() {
    const float t = std::min(1.f, (GetTickCount64() - page_time_) / 900.f);
    std::vector<std::pair<std::wstring, D2D1_COLOR_F>> pills;
    if (result_.desktop_shortcut) pills.push_back({T(Str::SumDesktop), theme_.success});
    if (result_.start_shortcut) pills.push_back({T(Str::SumStartMenu), theme_.success});
    std::vector<float> row_widths;
    std::vector<size_t> row_starts;
    for (size_t i = 0; i < pills.size(); ++i) {
        const float w = TextWidth(pills[i].first, 11.5f) + 32;
        if (row_widths.empty() || row_widths.back() + 6 + w > kW - 96) {
            row_starts.push_back(i);
            row_widths.push_back(w);
        } else row_widths.back() += 6 + w;
    }
    const float pills_height = row_widths.empty() ? 0.f : 30.f * static_cast<float>(row_widths.size()) + 18.f;
    const std::wstring sub = req_.upgrade ? T(Str::DoneSubUp) : T(Str::DoneSub);
    const float content = 84 + 18 + 44 + TextHeight(sub, 13.5f, 420) + 16 + pills_height + 32;
    const float cx = kW / 2, top = kTitle + (kH - kTitle - content) / 2 - 6;

    const float circle = std::min(1.f, t / .65f);
    Arc(cx, top + 42, 39, -90, 360 * EaseOut(circle), theme_.success, 3);
    if (t > .55f) {
        const float k = std::min(1.f, (t - .55f) / .45f);
        const D2D1_POINT_2F a{cx - 16, top + 43}, b{cx - 5, top + 54}, c{cx + 17, top + 31};
        const float l1 = 15.6f, l2 = 31.8f, len = (l1 + l2) * k;
        if (len <= l1) Polyline({a, {a.x + (b.x - a.x) * len / l1, a.y + (b.y - a.y) * len / l1}}, theme_.success, 4);
        else Polyline({a, b, {b.x + (c.x - b.x) * (len - l1) / l2, b.y + (c.y - b.y) * (len - l1) / l2}}, theme_.success, 4);
    }
    float y = top + 84 + 18;
    const std::wstring version(payload_->Info().version.begin(), payload_->Info().version.end());
    const std::wstring title = req_.upgrade ? Format(T(Str::DoneTitleUp), version) : T(Str::DoneTitle);
    Text(title, {48, y, kW - 48, y + 36}, 28, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    y += 44;
    const float sh = TextHeight(sub, 13.5f, 420);
    Text(sub, {(kW - 420) / 2, y, (kW + 420) / 2, y + sh + 2}, 13.5f, theme_.text2, DWRITE_FONT_WEIGHT_NORMAL,
         DWRITE_TEXT_ALIGNMENT_CENTER, true);
    y += sh + 16;

    size_t row = 0;
    float x = pills.empty() ? 0.f : (kW - row_widths[0]) / 2;
    for (size_t i = 0; i < pills.size(); ++i) {
        if (row + 1 < row_starts.size() && i == row_starts[row + 1]) {
            ++row;
            y += 30;
            x = (kW - row_widths[row]) / 2;
        }
        const auto& [label, color] = pills[i];
        const float w = TextWidth(label, 11.5f) + 32;
        const D2D1_RECT_F r{x, y, x + w, y + 24};
        Fill(r, theme_.card, 12);
        Stroke(r, theme_.stroke, 12);
        brush_->SetColor(color);
        rt_->FillEllipse(D2D1::Ellipse({x + 13, y + 12}, 3, 3), brush_);
        Text(label, {x + 22, y, x + w, y + 24}, 11.5f, theme_.text2);
        x += w + 6;
    }
    y += pills.empty() ? 0 : 24 + 24;

    const float lw = std::max(120.f, TextWidth(T(Str::Launch), 13, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 32);
    const float cw = TextWidth(T(Str::Close), 13) + 32;
    const float bx = (kW - lw - cw - 8) / 2;
    Button(kCloseDone, T(Str::Close), bx, y, Btn::Normal, cw);
    Button(kLaunch, T(Str::Launch), bx + cw + 8, y, Btn::Primary, lw);
}

void Wizard::PaintError() {
    const float cx = kW / 2, top = 120;
    brush_->SetColor(WithAlpha(theme_.danger, .15f));
    rt_->FillEllipse(D2D1::Ellipse({cx, top + 32}, 32, 32), brush_);
    Line(cx, top + 18, cx, top + 37, theme_.danger, 4);
    Line(cx, top + 45, cx, top + 46, theme_.danger, 4.5f);
    float y = top + 84;
    Text(T(Str::ErrorTitle), {48, y, kW - 48, y + 32}, 22, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD,
         DWRITE_TEXT_ALIGNMENT_CENTER);
    y += 42;
    const std::wstring msg = result_.error + L"\n" + T(Str::ErrorRolledBack);
    const float h = TextHeight(msg, 13, 480);
    Text(msg, {(kW - 480) / 2, y, (kW + 480) / 2, y + h + 2}, 13, theme_.text2, DWRITE_FONT_WEIGHT_NORMAL,
         DWRITE_TEXT_ALIGNMENT_CENTER, true);
    y += h + 24;
    const float lw = TextWidth(T(Str::OpenLog), 13) + 32, cw = std::max(96.f, TextWidth(T(Str::Close), 13) + 32);
    const float bx = (kW - lw - cw - 8) / 2;
    Button(kOpenLog, T(Str::OpenLog), bx, y, Btn::Normal, lw);
    Button(kCloseDone, T(Str::Close), bx + lw + 8, y, Btn::Primary, cw);
}

void Wizard::PaintUninstall() {
    const float L = 40, R = kW - 40;
    float y = kTitle + 26;
    if (logo_) rt_->DrawBitmap(logo_, {L, y, L + 56, y + 56}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    Text(T(Str::UnTitle), {L + 72, y + 4, R, y + 34}, 22, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    Text(T(Str::UnSub), {L + 72, y + 35, R, y + 55}, 12.5f, theme_.text2);
    y += 56 + 22;
    const bool idle = un_state_ == UnState::Idle;
    auto card = [&](float top, Str title, const std::wstring& sub) {
        const D2D1_RECT_F r{L, top, R, top + 64};
        Fill(r, theme_.card, 6);
        Stroke(r, theme_.stroke, 6);
        Text(T(title), {L + 50, top + 13, R - 130, top + 33}, 14, theme_.text);
        Text(sub, {L + 50, top + 34, R - 130, top + 52}, 12, theme_.text2);
        return r;
    };
    const auto clean = card(y, Str::UnClean, T(Str::UnCleanSub));
    {
        const float x = L + 16, iy = y + 22;
        const D2D1_COLOR_F c = theme_.text2;
        Line(x + 4, iy + 6, x + 16, iy + 6, c);
        Polyline({{x + 8, iy + 6}, {x + 8, iy + 4}, {x + 12, iy + 4}, {x + 12, iy + 6}}, c, 1.3f);
        Polyline({{x + 5.5f, iy + 6}, {x + 6.3f, iy + 16.5f}, {x + 13.7f, iy + 16.5f}, {x + 14.5f, iy + 6}}, c, 1.3f);
    }
    Toggle(kTglCleanup, cleanup_, R - 20, clean.top + 32, idle);
    y += 64 + 8;
    card(y, Str::UnService, T(service_installed_ ? Str::UnServiceOn : Str::UnServiceNone));
    Icon(2, L + 16, y + 22, theme_.text2);
    y += 64 + 20;

    if (!idle) {
        const float target = un_state_ == UnState::Running ? un_percent_ / 100.f : 1.f;
        shown_progress_ += (target - shown_progress_) * .25f;
        if (std::fabs(target - shown_progress_) < .002f) shown_progress_ = target;
        const D2D1_COLOR_F bar = un_state_ == UnState::Done     ? theme_.success
                                 : un_state_ == UnState::Failed ? theme_.danger
                                                                : theme_.accent;
        Fill({L, y, R, y + 4}, theme_.divider, 2);
        if (shown_progress_ > 0) Fill({L, y, L + (R - L) * shown_progress_, y + 4}, bar, 2);
        std::wstring line;
        D2D1_COLOR_F color = theme_.text3;
        if (un_state_ == UnState::Running) {
            std::lock_guard lock(file_mutex_);
            line = un_item_;
        } else if (un_state_ == UnState::Done) {
            line = T(ures_.reboot_needed ? Str::UnDoneReboot : Str::UnDone);
            color = theme_.text2;
        } else {
            line = std::wstring(T(Str::UnFailed)) + L" " + ures_.error;
            color = theme_.danger;
        }
        const float lh = TextHeight(line, 12, R - L);
        Text(line, {L, y + 12, R, y + 14 + lh}, 12, color, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    }

    const float fy = kH - 16 - 32;
    if (idle) {
        const float w = Button(kUnStart, T(Str::UnBtn), kW - 28, fy, Btn::Danger, 120, 32, true);
        Button(kUnClose, T(Str::Cancel), kW - 28 - w - 8, fy, Btn::Normal, 0, 32, true);
    } else if (un_state_ == UnState::Done) {
        Button(kUnClose, T(Str::Close), kW - 28, fy, Btn::Primary, 96, 32, true);
    } else if (un_state_ == UnState::Failed) {
        const float w = Button(kUnClose, T(Str::Close), kW - 28, fy, Btn::Primary, 96, 32, true);
        Button(kOpenLog, T(Str::OpenLog), kW - 28 - w - 8, fy, Btn::Normal, 0, 32, true);
    }
}

void Wizard::PaintDialog() {
    if (dialog_ == Dialog::Locked) { PaintLockDialog(); return; }
    hits_.clear();
    Hit(kMin, {kW - 92, 0, kW - 46, kTitle}, false);
    const float t = std::min(1.f, (GetTickCount64() - dialog_time_) / 220.f);
    Fill({0, kTitle, kW, kH}, WithAlpha(theme_.scrim, t));
    const bool license = dialog_ == Dialog::License;
    const std::wstring title = T(license ? Str::LicenseTitle : Str::CancelTitle);
    const std::wstring text = T(license ? Str::LicenseText : Str::CancelText);
    const float w = license ? 480.f : 420.f;
    const float text_h = TextHeight(text, 13, w - 48);
    const float h = 22 + 24 + 10 + text_h + 24 + 64;
    const float s = 1.04f - .04f * EaseOut(t);
    const float cx = kW / 2, cy = kTitle + (kH - kTitle) / 2;
    rt_->SetTransform(D2D1::Matrix3x2F::Scale(s, s, {cx, cy}));
    const D2D1_RECT_F r{cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
    for (int i = 6; i > 0; --i)
        Fill({r.left - i * 2.f, r.top - i * 1.5f + 8, r.right + i * 2.f, r.bottom + i * 2.5f + 8}, Hex(0, .035f * t), 8.f + i * 2);
    Fill(r, theme_.win, 8);
    Stroke(r, theme_.stroke, 8);
    Icon(license ? 9 : 8, r.left + 24, r.top + 22 + 1, license ? theme_.accent : theme_.text2);
    Text(title, {r.left + 54, r.top + 20, r.right - 24, r.top + 46}, 17, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    Text(text, {r.left + 24, r.top + 56, r.right - 24, r.top + 56 + text_h + 4}, 13, theme_.text2,
         DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    const D2D1_RECT_F act{r.left, r.bottom - 64, r.right, r.bottom};
    rt_->PushAxisAlignedClip(act, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    Fill({act.left, act.top, act.right, act.bottom + 8}, theme_.card, 8);
    rt_->PopAxisAlignedClip();
    Line(act.left, act.top + .5f, act.right, act.top + .5f, theme_.divider, 1);
    if (license) {
        Button(kDlgPrimary, T(Str::Close), r.right - 24, act.top + 16, Btn::Primary, 96, 32, true);
    } else {
        const float pw = Button(kDlgPrimary, T(Str::KeepInstalling), r.right - 24, act.top + 16, Btn::Primary, 96, 32, true);
        Button(kDlgSecondary, T(Str::CancelYes), r.right - 24 - pw - 8, act.top + 16, Btn::Danger, 96, 32, true);
    }
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    if (t < 1) hits_.resize(1);
}

void Wizard::PaintLockDialog() {
    hits_.clear();
    Hit(kMin, {kW - 92, 0, kW - 46, kTitle}, false);
    Fill({0, kTitle, kW, kH}, theme_.scrim);
    const D2D1_RECT_F card{60, 58, kW - 60, kH - 18};
    for (int i = 5; i > 0; --i)
        Fill({card.left - i * 2.f, card.top + 5 - i, card.right + i * 2.f, card.bottom + 5 + i}, Hex(0, .035f), 10.f + i);
    Fill(card, theme_.win, 10);
    Stroke(card, theme_.stroke, 10);
    Icon(8, card.left + 22, card.top + 23, theme_.warn);
    Text(T(Str::LockedTitle), {card.left + 52, card.top + 18, card.right - 22, card.top + 46}, 18, theme_.text,
         DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const bool owners = !displayed_locks_.programs.empty();
    const auto description = T(Str::LockedText);
    const float text_h = TextHeight(description, 12.5f, card.right - card.left - 44);
    Text(description, {card.left + 22, card.top + 55, card.right - 22, card.top + 55 + text_h},
         12.5f, theme_.text2, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    const float section_y = card.top + 66 + text_h;
    Text(T(owners ? Str::LockedApps : Str::LockedTitle),
         {card.left + 22, section_y, card.right - 22, section_y + 20}, 12, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    const float footer_y = card.bottom - 62;
    const auto hint = T(end_locks_failed_ ? Str::EndFailed : !owners ? Str::LockedUnknown : Str::LockedLog);
    const float hint_h = TextHeight(hint, 11.5f, card.right - card.left - 44);
    const D2D1_RECT_F list{card.left + 22, section_y + 26, card.right - 22, footer_y - hint_h - 20};
    Fill(list, theme_.card, 6);
    Stroke(list, theme_.stroke, 6);
    const size_t rows = owners ? displayed_locks_.programs.size() : displayed_locks_.files.size();
    const float available = std::max(1.f, list.bottom - list.top - 8);
    lock_scroll_max_ = std::max(0.f, static_cast<float>(rows) * 42.f - available);
    lock_scroll_ = std::clamp(lock_scroll_, 0.f, lock_scroll_max_);
    rt_->PushAxisAlignedClip({list.left + 1, list.top + 1, list.right - 1, list.bottom - 1}, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (size_t i = 0; i < rows; ++i) {
        const float y = list.top + 4 + static_cast<float>(i) * 42 - lock_scroll_;
        if (y + 42 < list.top || y > list.bottom) continue;
        std::wstring title, detail;
        if (owners) {
            const auto& program = displayed_locks_.programs[i];
            title = program.name.empty() ? L"PID " + std::to_wstring(program.pid) : program.name;
            detail = L"PID " + std::to_wstring(program.pid);
        } else {
            const auto& path = displayed_locks_.files[i];
            const auto slash = path.find_last_of(L"\\/");
            title = slash == std::wstring::npos ? path : path.substr(slash + 1);
            detail = path;
        }
        Text(title, {list.left + 12, y + 2, list.right - 15, y + 22}, 12.5f, theme_.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        Text(detail, {list.left + 12, y + 23, list.right - 15, y + 39}, 10.5f, theme_.text3);
        if (i + 1 < rows) Line(list.left + 12, y + 41, list.right - 12, y + 41, theme_.divider, .7f);
    }
    rt_->PopAxisAlignedClip();
    if (lock_scroll_max_ > 0) {
        const float thumb = std::max(20.f, available * available / (available + lock_scroll_max_));
        const float y = list.top + 4 + (available - thumb) * lock_scroll_ / lock_scroll_max_;
        Fill({list.right - 6, y, list.right - 3, y + thumb}, theme_.text3, 1.5f);
    }
    Text(hint, {card.left + 22, footer_y - hint_h - 10, card.right - 22, footer_y - 10},
         11.5f, theme_.text2, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, true);
    Line(card.left, footer_y, card.right, footer_y, theme_.divider, 1);
    Button(kOpenLog, T(Str::OpenLog), card.left + 18, footer_y + 15, Btn::Ghost);
    const bool can_end = std::any_of(displayed_locks_.programs.begin(), displayed_locks_.programs.end(),
        [](const LockedProgram& program) { return program.CanEnd(); });
    float right = card.right - 22;
    if (can_end) right -= Button(kDlgEndRetry, T(Str::EndRetry), right, footer_y + 15,
                                 Btn::Primary, 128, 32, true) + 8;
    right -= Button(kDlgPrimary, T(Str::Retry), right, footer_y + 15, can_end ? Btn::Normal : Btn::Primary, 64, 32, true) + 8;
    Button(kDlgSecondary, T(Str::Cancel), right, footer_y + 15, Btn::Normal, 80, 32, true);
}

bool Wizard::GlowAnimating() const {
    if (page_ != Page::Welcome || dialog_ != Dialog::None || !hwnd_ || IsIconic(hwnd_) || !IsWindowVisible(hwnd_))
        return false;
    BOOL animate = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0);
    return animate != FALSE;
}

bool Wizard::Animating() const {
    const ULONGLONG now = GetTickCount64();
    return now - page_time_ < 1000 || now - dialog_time_ < 300 || page_ == Page::Install ||
           un_state_ == UnState::Running || (un_state_ != UnState::Idle && shown_progress_ < .999f) ||
           (agree_flash_ && now - agree_flash_ < 1000);
}

void Wizard::Show(Page p) {
    if (p == page_) return;
    SyncFromEdits();
    prev_page_ = page_;
    page_ = p;
    page_time_ = GetTickCount64();
    focus_ = kNone;
    hover_ = kNone;
    if (p == Page::Install) slide_time_ = page_time_;
    Invalidate();
}

void Wizard::SyncFromEdits() {
    if (!app_edit_) return;
    const int n = GetWindowTextLengthW(app_edit_);
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(app_edit_, s.data(), n + 1);
    s.resize(static_cast<size_t>(n));
    req_.app_dir = NormalizeDir(s);
}

void Wizard::Activate(int id) {
    if ((id == kCloseX || id == kCancelInstall) && dialog_ == Dialog::Locked) {
        Activate(kDlgSecondary);
        return;
    }
    switch (id) {
        case kMin: ShowWindow(hwnd_, SW_MINIMIZE); break;
        case kUnClose:
        case kCloseX:
            if (dialog_ == Dialog::License) { dialog_ = Dialog::None; break; }
            if (page_ == Page::Uninstall) {
                if (un_state_ == UnState::Done) CloseWith(kExitOk);
                else if (un_state_ == UnState::Failed) CloseWith(outcome_.exit_code);
                else if (un_state_ == UnState::Idle) CloseWith(kExitCancelledBefore);
                break;
            }
            if (page_ == Page::Install) { if (!committing_) { paused_ = true; dialog_ = Dialog::Cancel; dialog_time_ = GetTickCount64(); } }
            else if (page_ == Page::Done) CloseWith(kExitOk);
            else if (page_ == Page::Error) CloseWith(outcome_.exit_code);
            else CloseWith(kExitCancelledBefore);
            break;
        case kAgree: agree_ = !agree_; break;
        case kTglCleanup: if (un_state_ == UnState::Idle) cleanup_ = !cleanup_; break;
        case kUnStart: StartUninstall(); break;
        case kLicense: dialog_ = Dialog::License; dialog_time_ = GetTickCount64(); focus_ = kDlgPrimary; break;
        case kToOptions: Show(Page::Options); break;
        case kBack: case kOptBack: Show(Page::Welcome); break;
        case kAppEdit: SetFocus(app_edit_); break;
        case kBrowseApp: BrowseApp(); break;
        case kTglDesktop: req_.tasks.desktop_icon = !req_.tasks.desktop_icon; break;
        case kInstall: case kOptInstall: StartInstall(); break;
        case kCancelInstall:
            if (!committing_) { paused_ = true; dialog_ = Dialog::Cancel; dialog_time_ = GetTickCount64(); }
            break;
        case kLaunch: outcome_.launch = true; CloseWith(kExitOk); break;
        case kCloseDone: CloseWith(page_ == Page::Done ? kExitOk : outcome_.exit_code); break;
        case kOpenLog: ShellExecuteW(hwnd_, L"open", LogPath().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case kDlgEndRetry:
            if (dialog_ != Dialog::Locked) break;
            if (std::none_of(displayed_locks_.programs.begin(), displayed_locks_.programs.end(),
                             [](const LockedProgram& program) { return program.CanEnd(); })) break;
            if (MessageBoxW(hwnd_, T(Str::EndConfirm), T(Str::EndRetry),
                            MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) break;
            Log(L"Lock dialog user action: end verified processes and retry");
            end_locks_ = true;
            busy_retry_ = true;
            SetEvent(busy_answer_event_);
            dialog_ = Dialog::None;
            break;
        case kDlgPrimary:
            if (dialog_ == Dialog::License) { dialog_ = Dialog::None; break; }
            if (dialog_ == Dialog::Locked) { busy_retry_ = true; SetEvent(busy_answer_event_); }
            else paused_ = false;
            dialog_ = Dialog::None;
            break;
        case kDlgSecondary:
            if (dialog_ == Dialog::Locked) { busy_retry_ = false; SetEvent(busy_answer_event_); }
            else { cancel_ = true; paused_ = false; }
            dialog_ = Dialog::None;
            break;
        case kDot0: case kDot1: case kDot2: case kDot3: case kDot4: case kDot5:
            slide_ = id - kDot0;
            slide_time_ = GetTickCount64();
            break;
    }
    Invalidate();
}

void Wizard::StartInstall() {
    SyncFromEdits();
    if (!agree_) { agree_flash_ = GetTickCount64(); return; }
    path_error_.clear();
    if (!ValidInstallPath(req_.app_dir)) path_error_ = T(Str::BadDir);
    else {
        ULARGE_INTEGER free_bytes{};
        if (GetDiskFreeSpaceExW((RootOf(req_.app_dir) + L"\\").c_str(), &free_bytes, nullptr, nullptr) &&
            free_bytes.QuadPart < total_bytes_ * 2)
            path_error_ = T(Str::NoSpace);
    }
    if (!path_error_.empty()) { Show(Page::Options); return; }

    done_bytes_ = 0;
    cancel_ = paused_ = committing_ = false;
    engine_done_ = false;
    phase_ = Phase::Preparing;
    shown_progress_ = 0;
    Show(Page::Install);
    if (worker_.joinable()) worker_.join();
    worker_ = std::thread(&Wizard::EngineThread, this, req_);
}

void Wizard::EngineThread(InstallRequest request) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    EngineCallbacks cb;
    cb.phase = [this](Phase p, const std::wstring&) {
        if (p == Phase::Replacing) committing_ = true;
        PostMessageW(hwnd_, WM_ENGINE_PHASE, static_cast<WPARAM>(p), 0);
    };
    cb.progress = [this](const ExtractProgress& p) {
        done_bytes_ = p.done_bytes;
        if (p.current) {
            std::lock_guard lock(file_mutex_);
            current_file_ = p.current->path;
        }
        while (paused_ && !cancel_) Sleep(50);
        return !cancel_.load();
    };
    cb.locked = [this](const FileLockReport& report) {
        { std::lock_guard lock(file_mutex_); locked_report_ = report; }
        PostMessageW(hwnd_, WM_ENGINE_LOCKED, 0, 0);
        WaitForSingleObject(busy_answer_event_, INFINITE);
        if (end_locks_.exchange(false)) {
            bool failed = false;
            for (const auto& program : report.programs) {
                const DWORD error = EndLockedProgram(program);
                failed = failed || error != ERROR_SUCCESS;
                Log(L"End lock owner PID " + std::to_wstring(program.pid) + L": Win32=" + std::to_wstring(error));
            }
            end_locks_failed_ = failed;
        }
        return busy_retry_.load();
    };
    InstallResult r = RunInstall(*payload_, self_, request, cb);
    CoUninitialize();
    result_ = std::move(r);
    PostMessageW(hwnd_, WM_ENGINE_DONE, 0, 0);
}

void Wizard::StartUninstall() {
    if (un_state_ != UnState::Idle) return;
    un_state_ = UnState::Running;
    un_percent_ = 0;
    shown_progress_ = 0;
    focus_ = kNone;
    if (worker_.joinable()) worker_.join();
    UninstallRequest request = ureq_;
    request.cleanup_data = cleanup_;
    worker_ = std::thread(&Wizard::UninstallThread, this, request);
}

void Wizard::UninstallThread(UninstallRequest request) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    UninstallCallbacks cb;
    cb.progress = [this](int percent, const std::wstring& item) {
        un_percent_ = percent;
        { std::lock_guard lock(file_mutex_); un_item_ = item; }
    };
    UninstallResult r = RunUninstall(request, cb);
    CoUninitialize();
    ures_ = std::move(r);
    PostMessageW(hwnd_, WM_ENGINE_DONE, 0, 0);
}

void Wizard::BrowseApp() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    SyncFromEdits();
    if (dlg->Show(hwnd_) == S_OK) {
        IShellItem* item = nullptr;
        PWSTR path = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            std::wstring p = NormalizeDir(path);
            const auto slash = p.find_last_of(L'\\');
            const std::wstring last = slash == std::wstring::npos ? p : p.substr(slash + 1);
            if (!EqualsNoCase(last, L"OpenUU")) p += (p.back() == L'\\' ? L"" : L"\\") + std::wstring(L"OpenUU");
            SetWindowTextW(app_edit_, p.c_str());
            SyncFromEdits();
            path_error_.clear();
        }
        CoTaskMemFree(path);
        SafeRelease(item);
    }
    dlg->Release();
    Invalidate();
}

void Wizard::CreateEdits() {
    app_edit_ = CreateWindowExW(0, L"EDIT", req_.app_dir.c_str(), WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd_,
                                nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(app_edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
}

void Wizard::LayoutEdits() {
    if (!app_edit_) return;
    const bool interactive = page_ == Page::Options && prev_page_ != page_ ? GetTickCount64() - page_time_ >= 420 : page_ == Page::Options;
    const float s = Scale();
    const bool show = app_edit_visible_ && interactive && dialog_ == Dialog::None;
    if (show) {
        SetWindowPos(app_edit_, nullptr, static_cast<int>(app_edit_rect_.left * s),
                     static_cast<int>(app_edit_rect_.top * s),
                     static_cast<int>((app_edit_rect_.right - app_edit_rect_.left) * s),
                     static_cast<int>((app_edit_rect_.bottom - app_edit_rect_.top) * s),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (IsWindowVisible(app_edit_)) {
        if (GetFocus() == app_edit_) SetFocus(hwnd_);
        ShowWindow(app_edit_, SW_HIDE);
    }
}

int Wizard::HitTest(float x, float y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
        if (x >= it->r.left && x < it->r.right && y >= it->r.top && y < it->r.bottom) return it->id;
    return kNone;
}

void Wizard::MoveFocus(bool back) {
    std::vector<int> order;
    for (const auto& h : hits_)
        if (h.focusable && std::find(order.begin(), order.end(), h.id) == order.end()) order.push_back(h.id);
    if (order.empty()) return;
    auto it = std::find(order.begin(), order.end(), focus_);
    int i = it == order.end() ? (back ? 0 : -1) : static_cast<int>(it - order.begin());
    i = (i + (back ? -1 : 1) + static_cast<int>(order.size())) % static_cast<int>(order.size());
    focus_ = order[static_cast<size_t>(i)];
    keyboard_focus_ = true;
    if (focus_ == kAppEdit && IsWindowVisible(app_edit_)) { SetFocus(app_edit_); SendMessageW(app_edit_, EM_SETSEL, 0, -1); }
    else SetFocus(hwnd_);
    Invalidate();
}

LRESULT CALLBACK Wizard::StaticProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* self = static_cast<Wizard*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        self->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Wizard*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    return self ? self->Proc(m, w, l) : DefWindowProcW(h, m, w, l);
}

LRESULT Wizard::Proc(UINT msg, WPARAM wp, LPARAM lp) {
    const float s = Scale();
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp) return 0;
            break;
        case WM_NCHITTEST: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd_, &pt);
            const float x = pt.x / s, y = pt.y / s;
            if (y < kTitle && x < kW - 92) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCACTIVATE:
            return DefWindowProcW(hwnd_, msg, wp, -1);
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            ReleaseDevice();
            if (edit_font_) DeleteObject(edit_font_);
            edit_font_ = CreateFontW(-static_cast<int>(std::lround(12.5 * Scale())), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                                     DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, font_family_.c_str());
            SendMessageW(app_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(edit_font_), TRUE);
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            Invalidate();
            return 0;
        }
        case WM_SIZE:
            if (window_rt_) window_rt_->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
            Invalidate();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            Paint();
            EndPaint(hwnd_, &ps);
            return 0;
        }
        case WM_TIMER:
            if (Animating()) {
                Invalidate();
            } else if (GlowAnimating() && GetTickCount64() - glow_frame_ >= 33) {
                glow_frame_ = GetTickCount64();
                Invalidate();
            }
            if (page_ == Page::Install && engine_done_ && shown_progress_ >= .999f && GetTickCount64() - done_time_ > 550)
                Show(result_.exit_code == kExitOk ? Page::Done : Page::Error);
            return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            const int h = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
            if (h != hover_) { hover_ = h; Invalidate(); }
            static HCURSOR arrow = LoadCursorW(nullptr, IDC_ARROW), hand = LoadCursorW(nullptr, IDC_HAND),
                           ibeam = LoadCursorW(nullptr, IDC_IBEAM);
            SetCursor(h == kLicense ? hand : h == kAppEdit ? ibeam : arrow);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && reinterpret_cast<HWND>(wp) == hwnd_) return TRUE;
            break;
        case WM_MOUSELEAVE:
            hover_ = kNone;
            Invalidate();
            return 0;
        case WM_LBUTTONDOWN:
            pressed_ = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
            keyboard_focus_ = false;
            if (pressed_ != kAppEdit) SetFocus(hwnd_);
            SetCapture(hwnd_);
            Invalidate();
            return 0;
        case WM_LBUTTONUP: {
            ReleaseCapture();
            const int h = HitTest(GET_X_LPARAM(lp) / s, GET_Y_LPARAM(lp) / s);
            const int p = pressed_;
            pressed_ = kNone;
            if (h != kNone && h == p) { focus_ = h; Activate(h); }
            Invalidate();
            return 0;
        }
        case WM_MOUSEWHEEL:
            if (dialog_ == Dialog::Locked) {
                lock_scroll_ = std::clamp(lock_scroll_ - GET_WHEEL_DELTA_WPARAM(wp) / 120.f * 42.f, 0.f, lock_scroll_max_);
                Invalidate();
                return 0;
            }
            return 0;
        case WM_KEYDOWN:
            if (dialog_ == Dialog::Locked &&
                (wp == VK_NEXT || wp == VK_PRIOR || wp == VK_DOWN || wp == VK_UP)) {
                lock_scroll_ = std::clamp(lock_scroll_ + (wp == VK_NEXT || wp == VK_DOWN ? 84.f : -84.f), 0.f, lock_scroll_max_);
                Invalidate();
                return 0;
            }
            if (wp == VK_TAB) { MoveFocus(GetKeyState(VK_SHIFT) < 0); return 0; }
            if ((wp == VK_RETURN || wp == VK_SPACE) && focus_ != kNone) {
                for (const auto& h : hits_) if (h.id == focus_) { Activate(focus_); return 0; }
            }
            if (wp == VK_RETURN && dialog_ == Dialog::None) {
                if (page_ == Page::Welcome || page_ == Page::Options) Activate(kInstall);
                else if (page_ == Page::Done) Activate(kLaunch);
                return 0;
            }
            if (wp == VK_ESCAPE) {
                if (dialog_ != Dialog::None) Activate(dialog_ == Dialog::Cancel ? kDlgPrimary : dialog_ == Dialog::License ? kDlgPrimary : kDlgSecondary);
                else if (page_ == Page::Options) Show(Page::Welcome);
                else Activate(kCloseX);
                return 0;
            }
            break;
        case WM_COMMAND:
            if (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS) Invalidate();
            if (HIWORD(wp) == EN_CHANGE) { path_error_.clear(); SyncFromEdits(); Invalidate(); }
            return 0;
        case WM_CTLCOLOREDIT: {
            HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, theme_.edit_text);
            SetBkColor(dc, theme_.edit_bg);
            return reinterpret_cast<LRESULT>(edit_brush_);
        }
        case WM_ENGINE_PHASE:
            phase_ = static_cast<Phase>(wp);
            Invalidate();
            return 0;
        case WM_ENGINE_LOCKED: {
            { std::lock_guard lock(file_mutex_); displayed_locks_ = locked_report_; }
            dialog_ = Dialog::Locked;
            lock_scroll_ = 0;
            focus_ = kDlgPrimary;
            keyboard_focus_ = true;
            dialog_time_ = GetTickCount64();
            FlashWindow(hwnd_, TRUE);
            Invalidate();
            return 0;
        }
        case WM_ENGINE_DONE:
            if (uninstall_) {
                if (worker_.joinable()) worker_.join();
                outcome_.exit_code = ures_.exit_code;
                outcome_.self_delete = ures_.schedule_self_delete;
                un_state_ = ures_.exit_code == kExitOk ? UnState::Done : UnState::Failed;
                Invalidate();
                return 0;
            }
            engine_done_ = true;
            done_time_ = GetTickCount64();
            outcome_.app_dir = result_.app_dir;
            outcome_.exit_code = result_.exit_code;
            if (result_.exit_code == kExitCancelledDuring) {
                engine_done_ = false;
                outcome_.exit_code = kExitCancelledBefore;
                Show(Page::Welcome);
            } else if (result_.exit_code == kExitOk) {
                phase_ = Phase::Done;
            } else {
                shown_progress_ = 1;
                Show(Page::Error);
                engine_done_ = false;
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (lp && !lstrcmpW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet")) {
                theme_ = MakeTheme(SystemUsesDarkTheme());
                if (edit_brush_) DeleteObject(edit_brush_);
                edit_brush_ = CreateSolidBrush(theme_.edit_bg);
                InvalidateRect(app_edit_, nullptr, TRUE);
                Invalidate();
            }
            return 0;
        case WM_CLOSE:
            Activate(kCloseX);
            return 0;
        case WM_DESTROY:
            busy_retry_ = false;
            cancel_ = true;
            paused_ = false;
            SetEvent(busy_answer_event_);
            KillTimer(hwnd_, 1);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

WizardOutcome Wizard::Run() {
    if (!CreateFactories()) {
        Log(L"Direct2D is not available");
        outcome_.exit_code = kExitPrepareFailed;
        return outcome_;
    }
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = StaticProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"OpenUUSetupWindow";
    RegisterClassExW(&wc);

    POINT cursor;
    GetCursorPos(&cursor);
    HMONITOR mon = MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    UINT dx = 96, dy = 96;
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (HMODULE shcore = LoadLibraryW(L"shcore.dll")) {
        if (auto fn = reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"))) fn(mon, 0, &dx, &dy);
    }
    dpi_ = dx;
    const int w = static_cast<int>(kW * Scale()), h = static_cast<int>(kH * Scale());
    const RECT& wa = mi.rcWork;
    hwnd_ = CreateWindowExW(0, wc.lpszClassName, T(uninstall_ ? Str::UnWindowTitle : Str::WindowTitle),
                            WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                            wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - h) / 2, w, h,
                            nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) { outcome_.exit_code = kExitPrepareFailed; return outcome_; }
    const MARGINS margins{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd_, &margins);
    const int round = 2;
    DwmSetWindowAttribute(hwnd_, 33, &round, sizeof(round));
    const BOOL dark = theme_.dark;
    DwmSetWindowAttribute(hwnd_, 20, &dark, sizeof(dark));
    edit_brush_ = CreateSolidBrush(theme_.edit_bg);
    edit_font_ = CreateFontW(-static_cast<int>(std::lround(12.5 * Scale())), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                             DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, font_family_.c_str());
    CreateEdits();
    SendMessageW(app_edit_, WM_SETFONT, reinterpret_cast<WPARAM>(edit_font_), FALSE);
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    page_time_ = GetTickCount64() - 1000;
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
    SetTimer(hwnd_, 1, 16, nullptr);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.hwnd == app_edit_ &&
            (m.wParam == VK_TAB || m.wParam == VK_RETURN || m.wParam == VK_ESCAPE)) {
            focus_ = kAppEdit;
            if (m.wParam == VK_RETURN) focus_ = kNone;
            SendMessageW(hwnd_, WM_KEYDOWN, m.wParam, m.lParam);
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (worker_.joinable()) {
        cancel_ = true;
        paused_ = false;
        busy_retry_ = false;
        SetEvent(busy_answer_event_);
        worker_.join();
    }
    return outcome_;
}

}  // namespace

WizardOutcome RunWizard(Payload& payload, const std::wstring& self_path, InstallRequest request, Lang lang) {
    Wizard wizard(&payload, self_path, std::move(request), lang);
    return wizard.Run();
}

WizardOutcome RunUninstallWizard(const std::wstring& self_path, const UninstallRequest& request, Lang lang) {
    InstallRequest options_only;
    options_only.options = request.options;
    Wizard wizard(nullptr, self_path, std::move(options_only), lang, &request);
    return wizard.Run();
}

}  // namespace openuu::setup
