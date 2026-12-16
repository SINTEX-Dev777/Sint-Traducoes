#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "winrt_ocr.hpp"
#include "translator.hpp"

#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

#ifndef DWMWA_EXTENDED_FRAME_BOUNDS
#define DWMWA_EXTENDED_FRAME_BOUNDS 9
#endif

#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif

// Custom window messages
constexpr UINT WM_APP_RENDER = WM_APP + 1;
constexpr UINT WM_APP_STATUS = WM_APP + 2;

// Hotkey IDs
constexpr int HK_TRANSLATE = 1;
constexpr int HK_REGION    = 2;
constexpr int HK_CLEAR     = 3;

// Control IDs
constexpr int ID_BTN_TRANSLATE = 101;
constexpr int ID_BTN_AREA      = 102;
constexpr int ID_BTN_WINDOW    = 103;
constexpr int ID_BTN_HQ        = 104;
constexpr int ID_BTN_CLEAR     = 105;
constexpr int ID_CB_OCR_LANG   = 106;
constexpr int ID_CB_TARGET     = 107;
constexpr int ID_BTN_MINIMIZE  = 108;
constexpr int ID_BTN_CLOSE     = 109;
constexpr int ID_MENU_FULLSCREEN = 1000;
constexpr int ID_MENU_WIN_BASE   = 1001;

enum class CaptureMode {
    FullScreen,
    Region,
    Window
};

struct TextBlock {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int lineH = 16;
    std::wstring text;
};

struct WindowInfo {
    HWND hwnd = nullptr;
    std::wstring title;
};

struct TargetLangItem {
    const wchar_t* label;
    const wchar_t* code;
};

static const TargetLangItem kTargetLangs[] = {
    {L"Português (pt)", L"pt"},
    {L"Inglês (en)",    L"en"},
    {L"Espanhol (es)",  L"es"},
    {L"Francês (fr)",   L"fr"},
    {L"Alemão (de)",    L"de"},
    {L"Italiano (it)",  L"it"},
    {L"Japonês (ja)",   L"ja"},
    {L"Coreano (ko)",   L"ko"},
    {L"Chinês (zh-CN)", L"zh-CN"},
};

// --- Global App State ---
struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwndOverlay = nullptr;
    HWND hwndCtrl = nullptr;
    HWND hwndRegionSel = nullptr;

    int screenW = 1920;
    int screenH = 1080;

    winrt_ocr::WinRtOcrEngine ocr;
    translator::WinHttpTranslator trans;

    std::atomic<bool> hqMode{true};
    std::atomic<bool> busy{false};
    std::atomic<bool> running{true};

    CaptureMode mode = CaptureMode::FullScreen;
    RECT customRegion{0, 0, 0, 0};
    HWND targetWindow = nullptr;
    std::wstring targetWindowTitle;

    std::vector<std::wstring> ocrLangs;
    std::wstring selectedOcrLang = L"en-US";
    std::wstring selectedTargetLang = L"pt";

    std::mutex renderMtx;
    std::vector<TextBlock> currentBlocks;
    std::wstring statusText = L"Pronto";

    // Window picker cache
    std::vector<WindowInfo> enumeratedWindows;

    // GDI resources for control bar
    HFONT uiFont = nullptr;
    HFONT uiFontBold = nullptr;
    HBRUSH bgBrush = nullptr;
    HBRUSH btnBrush = nullptr;
    HBRUSH btnAccentBrush = nullptr;
    HBRUSH btnActiveBrush = nullptr;
    HBRUSH btnCloseBrush = nullptr;
    HBRUSH borderBrush = nullptr;

    // Region selector state
    bool isDraggingRegion = false;
    POINT dragStart{0, 0};
    POINT dragCurr{0, 0};
};

static AppState g_app;

// --- Helpers ---
static void EnablePerMonitorDpi() {
    HMODULE shcore = LoadLibraryW(L"shcore.dll");
    if (shcore) {
        using FnSetDpi = HRESULT(WINAPI*)(int);
        auto fn = reinterpret_cast<FnSetDpi>(GetProcAddress(shcore, "SetProcessDpiAwareness"));
        if (fn) fn(2); // PROCESS_PER_MONITOR_DPI_AWARE
        FreeLibrary(shcore);
    } else {
        SetProcessDPIAware();
    }
}

static RECT GetWindowBoundsAccurate(HWND hwnd) {
    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        GetWindowRect(hwnd, &rc);
    }
    return rc;
}

static std::vector<TextBlock> GroupOcrLines(const std::vector<winrt_ocr::OcrLineData>& lines) {
    std::vector<TextBlock> cleaned;
    cleaned.reserve(lines.size());
    for (const auto& ln : lines) {
        // Trim whitespace
        size_t s = 0;
        while (s < ln.text.size() && iswspace(ln.text[s])) ++s;
        size_t e = ln.text.size();
        while (e > s && iswspace(ln.text[e - 1])) --e;
        if (e - s < 2) continue;
        if (ln.w < 6 || ln.h < 6) continue;

        TextBlock tb;
        tb.text = ln.text.substr(s, e - s);
        tb.x = ln.x;
        tb.y = ln.y;
        tb.w = ln.w;
        tb.h = ln.h;
        tb.lineH = ln.h;
        cleaned.push_back(std::move(tb));
    }

    std::sort(cleaned.begin(), cleaned.end(), [](const TextBlock& a, const TextBlock& b) {
        if (a.y != b.y) return a.y < b.y;
        return a.x < b.x;
    });

    std::vector<TextBlock> blocks;
    for (const auto& line : cleaned) {
        bool merged = false;
        for (int i = static_cast<int>(blocks.size()) - 1; i >= 0; --i) {
            TextBlock& blk = blocks[i];
            int blkBottom = blk.y + blk.h;
            int vGap = line.y - blkBottom;
            double avgH = (blk.lineH + line.lineH) * 0.5;

            if (vGap < -avgH * 0.4 || vGap > avgH * 0.85) continue;
            double hRatio = static_cast<double>(line.lineH) / std::max(1, blk.lineH);
            if (hRatio < 0.65 || hRatio > 1.55) continue;

            int blkRight = blk.x + blk.w;
            int lineRight = line.x + line.w;
            int overlap = std::min(blkRight, lineRight) - std::max(blk.x, line.x);
            int leftDiff = std::abs(blk.x - line.x);
            int centerDiff = std::abs((blk.x + blk.w / 2) - (line.x + line.w / 2));

            if (overlap > 0 || leftDiff <= 42 || centerDiff <= 42) {
                int nx = std::min(blk.x, line.x);
                int ny = std::min(blk.y, line.y);
                int nr = std::max(blkRight, lineRight);
                int nb = std::max(blkBottom, line.y + line.h);
                blk.x = nx;
                blk.y = ny;
                blk.w = nr - nx;
                blk.h = nb - ny;
                blk.text += L" " + line.text;
                blk.lineH = line.lineH;
                merged = true;
                break;
            }
        }
        if (!merged) {
            blocks.push_back(line);
        }
    }
    return blocks;
}

// --- Screen Capture (GDI + Optional 2x HALFTONE Upscaling for crisp OCR) ---
static bool CaptureScreenRegionBgra(RECT rc, bool upscale2x, std::vector<uint8_t>& outRaw,
                                    int& outW, int& outH,
                                    std::vector<uint8_t>& outOcrBuf, int& ocrW, int& ocrH, float& outScale) {
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return false;

    HDC hdcScreen = GetDC(nullptr);
    if (!hdcScreen) return false;

    HDC hdcMem = CreateCompatibleDC(hdcScreen);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    uint8_t* rawBits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&rawBits), nullptr, 0);
    if (!hBmp || !rawBits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(hdcMem);
        ReleaseDC(nullptr, hdcScreen);
        return false;
    }

    HGDIOBJ oldBmp = SelectObject(hdcMem, hBmp);
    BitBlt(hdcMem, 0, 0, w, h, hdcScreen, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();

    outW = w;
    outH = h;
    outRaw.assign(rawBits, rawBits + static_cast<size_t>(w) * h * 4);

    // Upscale 2x for small/medium regions when HQ mode is enabled
    bool doScale = upscale2x && (w <= 1500 && h <= 1000);
    if (doScale) {
        outScale = 2.0f;
        ocrW = w * 2;
        ocrH = h * 2;

        HDC hdcScaled = CreateCompatibleDC(hdcScreen);
        BITMAPINFO sbmi = bmi;
        sbmi.bmiHeader.biWidth = ocrW;
        sbmi.bmiHeader.biHeight = -ocrH;
        uint8_t* scaledBits = nullptr;
        HBITMAP hScaled = CreateDIBSection(hdcScreen, &sbmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&scaledBits), nullptr, 0);
        if (hScaled && scaledBits) {
            HGDIOBJ oldScaled = SelectObject(hdcScaled, hScaled);
            SetStretchBltMode(hdcScaled, HALFTONE);
            SetBrushOrgEx(hdcScaled, 0, 0, nullptr);
            StretchBlt(hdcScaled, 0, 0, ocrW, ocrH, hdcMem, 0, 0, w, h, SRCCOPY);
            GdiFlush();
            outOcrBuf.assign(scaledBits, scaledBits + static_cast<size_t>(ocrW) * ocrH * 4);
            SelectObject(hdcScaled, oldScaled);
            DeleteObject(hScaled);
        } else {
            doScale = false;
        }
        DeleteDC(hdcScaled);
    }

    if (!doScale) {
        outScale = 1.0f;
        ocrW = w;
        ocrH = h;
        outOcrBuf = outRaw;
    }

    SelectObject(hdcMem, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
    return true;
}

// --- GDI+ Layered Overlay Rendering ---
static void RenderOverlay() {
    if (!g_app.hwndOverlay) return;

    std::vector<TextBlock> blocks;
    {
        std::lock_guard<std::mutex> lk(g_app.renderMtx);
        blocks = g_app.currentBlocks;
    }

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = g_app.screenW;
    bmi.bmiHeader.biHeight = -g_app.screenH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ oldBmp = SelectObject(hdcMem, hBmp);

    {
        Gdiplus::Graphics gfx(hdcMem);
        gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        gfx.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        gfx.Clear(Gdiplus::Color(0, 0, 0, 0));

        // Draw subtle dashed border for Region or Window mode
        if (g_app.mode == CaptureMode::Region) {
            Gdiplus::Pen pen(Gdiplus::Color(180, 56, 189, 248), 2.0f);
            pen.SetDashStyle(Gdiplus::DashStyleDash);
            gfx.DrawRectangle(&pen,
                              static_cast<INT>(g_app.customRegion.left),
                              static_cast<INT>(g_app.customRegion.top),
                              static_cast<INT>(g_app.customRegion.right - g_app.customRegion.left),
                              static_cast<INT>(g_app.customRegion.bottom - g_app.customRegion.top));
        } else if (g_app.mode == CaptureMode::Window && g_app.targetWindow && IsWindow(g_app.targetWindow) && !IsIconic(g_app.targetWindow)) {
            RECT wr = GetWindowBoundsAccurate(g_app.targetWindow);
            Gdiplus::Pen pen(Gdiplus::Color(160, 16, 185, 129), 2.0f);
            pen.SetDashStyle(Gdiplus::DashStyleDash);
            gfx.DrawRectangle(&pen,
                              static_cast<INT>(wr.left),
                              static_cast<INT>(wr.top),
                              static_cast<INT>(wr.right - wr.left),
                              static_cast<INT>(wr.bottom - wr.top));
        }

        Gdiplus::FontFamily fontFamily(L"Segoe UI");
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(224, 15, 23, 42));
        Gdiplus::Pen borderPen(Gdiplus::Color(210, 59, 130, 246), 1.2f);
        Gdiplus::SolidBrush textBrush(Gdiplus::Color(255, 248, 250, 252));

        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentNear);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentNear);

        for (const auto& blk : blocks) {
            float pad = 5.0f;
            float boxW = static_cast<float>(std::max(blk.w + 10, 96));
            float fontSize = std::max(10.0f, std::min(22.0f, static_cast<float>(blk.lineH) * 0.78f));
            Gdiplus::Font font(&fontFamily, fontSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

            Gdiplus::RectF layoutRect(static_cast<float>(blk.x), static_cast<float>(blk.y), boxW - pad * 2.0f, 2000.0f);
            Gdiplus::RectF measured{};
            gfx.MeasureString(blk.text.c_str(), -1, &font, layoutRect, &fmt, &measured);

            float rx = std::max(0.0f, static_cast<float>(blk.x) - pad);
            float ry = std::max(0.0f, static_cast<float>(blk.y) - pad);
            float rw = std::min(static_cast<float>(g_app.screenW) - rx, std::max(measured.Width + pad * 2.0f, static_cast<float>(blk.w)));
            float rh = std::min(static_cast<float>(g_app.screenH) - ry, std::max(measured.Height + pad * 2.0f, static_cast<float>(blk.h)));

            // Rounded rectangle path
            float r = 6.0f;
            float d = r * 2.0f;
            if (rw < d) d = rw;
            if (rh < d) d = rh;
            Gdiplus::GraphicsPath path;
            path.AddArc(rx, ry, d, d, 180, 90);
            path.AddArc(rx + rw - d, ry, d, d, 270, 90);
            path.AddArc(rx + rw - d, ry + rh - d, d, d, 0, 90);
            path.AddArc(rx, ry + rh - d, d, d, 90, 90);
            path.CloseFigure();

            gfx.FillPath(&bgBrush, &path);
            gfx.DrawPath(&borderPen, &path);

            Gdiplus::RectF textRect(rx + pad, ry + pad, std::max(10.0f, rw - pad * 2.0f), std::max(10.0f, rh - pad * 2.0f));
            gfx.DrawString(blk.text.c_str(), -1, &font, textRect, &fmt, &textBrush);
        }
    }

    POINT ptSrc{0, 0};
    POINT ptDst{0, 0};
    SIZE sizeWnd{g_app.screenW, g_app.screenH};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_app.hwndOverlay, hdcScreen, &ptDst, &sizeWnd, hdcMem, &ptSrc, 0, &bf, ULW_ALPHA);

    SelectObject(hdcMem, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);
}

// --- Translation Pipeline ---
static void SetStatus(const std::wstring& s) {
    {
        std::lock_guard<std::mutex> lk(g_app.renderMtx);
        g_app.statusText = s;
    }
    if (g_app.hwndCtrl) {
        PostMessageW(g_app.hwndCtrl, WM_APP_STATUS, 0, 0);
    }
}

static void TriggerTranslate() {
    if (g_app.busy.exchange(true)) return;

    RECT capRc{0, 0, g_app.screenW, g_app.screenH};
    if (g_app.mode == CaptureMode::Region) {
        capRc = g_app.customRegion;
    } else if (g_app.mode == CaptureMode::Window) {
        if (!g_app.targetWindow || !IsWindow(g_app.targetWindow)) {
            g_app.mode = CaptureMode::FullScreen;
            g_app.targetWindow = nullptr;
            SetStatus(L"Janela fechada");
            g_app.busy = false;
            return;
        }
        if (IsIconic(g_app.targetWindow)) {
            SetStatus(L"Janela minimizada");
            g_app.busy = false;
            return;
        }
        capRc = GetWindowBoundsAccurate(g_app.targetWindow);
        capRc.left = std::max<LONG>(0, capRc.left);
        capRc.top = std::max<LONG>(0, capRc.top);
        capRc.right = std::min<LONG>(g_app.screenW, capRc.right);
        capRc.bottom = std::min<LONG>(g_app.screenH, capRc.bottom);
    }

    const bool hq = g_app.hqMode.load();
    const std::wstring ocrLang = g_app.selectedOcrLang;
    const std::wstring targetLang = g_app.selectedTargetLang;

    SetStatus(L"Lendo...");

    std::thread([capRc, hq, ocrLang, targetLang]() {
        std::vector<uint8_t> rawBuf;
        std::vector<uint8_t> ocrBuf;
        int rawW = 0, rawH = 0, ocrW = 0, ocrH = 0;
        float scale = 1.0f;

        if (!CaptureScreenRegionBgra(capRc, hq, rawBuf, rawW, rawH, ocrBuf, ocrW, ocrH, scale)) {
            SetStatus(L"Erro captura");
            g_app.busy = false;
            return;
        }

        g_app.ocr.SetLanguage(ocrLang);
        auto rawLines = g_app.ocr.RecognizeBgra(ocrBuf.data(), ocrW, ocrH, capRc.left, capRc.top, scale);
        auto blocks = GroupOcrLines(rawLines);

        if (blocks.empty()) {
            {
                std::lock_guard<std::mutex> lk(g_app.renderMtx);
                g_app.currentBlocks.clear();
            }
            if (g_app.hwndOverlay) PostMessageW(g_app.hwndOverlay, WM_APP_RENDER, 0, 0);
            SetStatus(L"0 blocos");
            g_app.busy = false;
            return;
        }

        std::vector<std::wstring> texts;
        texts.reserve(blocks.size());
        for (const auto& b : blocks) texts.push_back(b.text);

        auto translated = g_app.trans.TranslateBatch(texts, L"auto", targetLang);
        for (size_t i = 0; i < blocks.size() && i < translated.size(); ++i) {
            if (!translated[i].empty()) {
                blocks[i].text = translated[i];
            }
        }

        {
            std::lock_guard<std::mutex> lk(g_app.renderMtx);
            g_app.currentBlocks = std::move(blocks);
        }
        if (g_app.hwndOverlay) PostMessageW(g_app.hwndOverlay, WM_APP_RENDER, 0, 0);
        SetStatus(std::to_wstring(texts.size()) + L" blocos");
        g_app.busy = false;
    }).detach();
}

static void ClearOverlay() {
    {
        std::lock_guard<std::mutex> lk(g_app.renderMtx);
        g_app.currentBlocks.clear();
    }
    if (g_app.hwndOverlay) PostMessageW(g_app.hwndOverlay, WM_APP_RENDER, 0, 0);
    SetStatus(L"Limpo");
}

// --- Window Enumeration for Program Picker ---
static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM) {
    if (hwnd == g_app.hwndOverlay || hwnd == g_app.hwndCtrl || hwnd == g_app.hwndRegionSel) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }

    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return TRUE;

    std::wstring title(len + 1, L'\0');
    GetWindowTextW(hwnd, &title[0], len + 1);
    title.resize(len);
    if (title == L"Program Manager" || title == L"Windows Input Experience") return TRUE;

    RECT rc{};
    GetWindowRect(hwnd, &rc);
    if ((rc.right - rc.left) < 100 || (rc.bottom - rc.top) < 60) return TRUE;

    if (title.size() > 48) title = title.substr(0, 45) + L"...";
    g_app.enumeratedWindows.push_back({hwnd, title});
    return TRUE;
}

static void ShowWindowPickerMenu() {
    g_app.enumeratedWindows.clear();
    EnumWindows(EnumWindowsProc, 0);

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, ID_MENU_FULLSCREEN, L"🖥️  Tela Toda (Padrão)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    for (size_t i = 0; i < g_app.enumeratedWindows.size() && i < 30; ++i) {
        UINT flags = MF_STRING;
        if (g_app.mode == CaptureMode::Window && g_app.targetWindow == g_app.enumeratedWindows[i].hwnd) {
            flags |= MF_CHECKED;
        }
        AppendMenuW(menu, flags, ID_MENU_WIN_BASE + static_cast<UINT>(i), g_app.enumeratedWindows[i].title.c_str());
    }

    RECT btnRc{};
    GetWindowRect(GetDlgItem(g_app.hwndCtrl, ID_BTN_WINDOW), &btnRc);
    int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                             btnRc.left, btnRc.bottom + 2, 0, g_app.hwndCtrl, nullptr);
    DestroyMenu(menu);

    if (cmd == ID_MENU_FULLSCREEN) {
        g_app.mode = CaptureMode::FullScreen;
        g_app.targetWindow = nullptr;
        SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_WINDOW), L"Programa ▾");
        SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_AREA), L"Área");
        ClearOverlay();
    } else if (cmd >= ID_MENU_WIN_BASE) {
        size_t idx = static_cast<size_t>(cmd - ID_MENU_WIN_BASE);
        if (idx < g_app.enumeratedWindows.size()) {
            g_app.mode = CaptureMode::Window;
            g_app.targetWindow = g_app.enumeratedWindows[idx].hwnd;
            g_app.targetWindowTitle = g_app.enumeratedWindows[idx].title;
            std::wstring shortName = g_app.targetWindowTitle;
            if (shortName.size() > 14) shortName = shortName.substr(0, 12) + L"..";
            SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_WINDOW), (shortName + L" ▾").c_str());
            SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_AREA), L"Área");
            TriggerTranslate();
        }
    }
}

// --- Region Selector Window ---
static LRESULT CALLBACK RegionWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_LBUTTONDOWN:
            g_app.isDraggingRegion = true;
            g_app.dragStart.x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            g_app.dragStart.y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            g_app.dragCurr = g_app.dragStart;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (g_app.isDraggingRegion) {
                g_app.dragCurr.x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
                g_app.dragCurr.y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (g_app.isDraggingRegion) {
                g_app.isDraggingRegion = false;
                ReleaseCapture();
                RECT rc{
                    std::min(g_app.dragStart.x, g_app.dragCurr.x),
                    std::min(g_app.dragStart.y, g_app.dragCurr.y),
                    std::max(g_app.dragStart.x, g_app.dragCurr.x),
                    std::max(g_app.dragStart.y, g_app.dragCurr.y),
                };
                DestroyWindow(hwnd);
                g_app.hwndRegionSel = nullptr;
                if ((rc.right - rc.left) >= 24 && (rc.bottom - rc.top) >= 24) {
                    g_app.mode = CaptureMode::Region;
                    g_app.customRegion = rc;
                    g_app.targetWindow = nullptr;
                    SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_AREA), L"Área: ON");
                    SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_WINDOW), L"Programa ▾");
                    TriggerTranslate();
                }
            }
            return 0;
        case WM_RBUTTONDOWN:
        case WM_KEYDOWN:
            if (msg == WM_RBUTTONDOWN || wParam == VK_ESCAPE) {
                DestroyWindow(hwnd);
                g_app.hwndRegionSel = nullptr;
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT client;
            GetClientRect(hwnd, &client);
            HBRUSH bg = CreateSolidBrush(RGB(0, 0, 0));
            FillRect(hdc, &client, bg);
            DeleteObject(bg);

            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));
            HGDIOBJ oldF = SelectObject(hdc, g_app.uiFontBold);
            RECT txtRc{0, 60, client.right, 100};
            DrawTextW(hdc, L"Arraste para selecionar a área de tradução (ESC ou botão direito para cancelar)",
                      -1, &txtRc, DT_CENTER | DT_SINGLELINE);
            SelectObject(hdc, oldF);

            if (g_app.isDraggingRegion) {
                RECT sel{
                    std::min(g_app.dragStart.x, g_app.dragCurr.x),
                    std::min(g_app.dragStart.y, g_app.dragCurr.y),
                    std::max(g_app.dragStart.x, g_app.dragCurr.x),
                    std::max(g_app.dragStart.y, g_app.dragCurr.y),
                };
                HPEN pen = CreatePen(PS_SOLID, 2, RGB(56, 189, 248));
                HGDIOBJ oldPen = SelectObject(hdc, pen);
                HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
                Rectangle(hdc, sel.left, sel.top, sel.right, sel.bottom);
                SelectObject(hdc, oldBr);
                SelectObject(hdc, oldPen);
                DeleteObject(pen);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void OpenRegionSelector() {
    if (g_app.mode == CaptureMode::Region) {
        g_app.mode = CaptureMode::FullScreen;
        SetWindowTextW(GetDlgItem(g_app.hwndCtrl, ID_BTN_AREA), L"Área");
        ClearOverlay();
        return;
    }
    if (g_app.hwndRegionSel) return;

    g_app.isDraggingRegion = false;
    g_app.hwndRegionSel = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
        L"RegionSelectorClass",
        L"",
        WS_POPUP | WS_VISIBLE,
        0, 0, g_app.screenW, g_app.screenH,
        nullptr, nullptr, g_app.hInst, nullptr);
    SetLayeredWindowAttributes(g_app.hwndRegionSel, 0, 85, LWA_ALPHA);
    SetForegroundWindow(g_app.hwndRegionSel);
}

// --- Overlay Window Proc ---
static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_APP_RENDER) {
        RenderOverlay();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// --- Control Bar Window Proc ---
static void DrawOwnerButton(const DRAWITEMSTRUCT* dis) {
    int id = static_cast<int>(dis->CtlID);
    HBRUSH fill = g_app.btnBrush;
    COLORREF txtColor = RGB(226, 232, 240);

    if (id == ID_BTN_TRANSLATE) {
        fill = g_app.btnAccentBrush;
        txtColor = RGB(255, 255, 255);
    } else if (id == ID_BTN_HQ && g_app.hqMode.load()) {
        fill = g_app.btnActiveBrush;
        txtColor = RGB(255, 255, 255);
    } else if (id == ID_BTN_AREA && g_app.mode == CaptureMode::Region) {
        fill = g_app.btnAccentBrush;
        txtColor = RGB(255, 255, 255);
    } else if (id == ID_BTN_WINDOW && g_app.mode == CaptureMode::Window) {
        fill = g_app.btnActiveBrush;
        txtColor = RGB(255, 255, 255);
    } else if (id == ID_BTN_CLOSE) {
        fill = g_app.btnCloseBrush;
        txtColor = RGB(254, 202, 202);
    }

    FillRect(dis->hDC, &dis->rcItem, fill);
    if (dis->itemState & ODS_SELECTED) {
        FrameRect(dis->hDC, &dis->rcItem, g_app.borderBrush);
    }

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, 128);
    SetBkMode(dis->hDC, TRANSPARENT);
    SetTextColor(dis->hDC, txtColor);
    HGDIOBJ oldFont = SelectObject(dis->hDC, g_app.uiFontBold);
    RECT rc = dis->rcItem;
    DrawTextW(dis->hDC, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dis->hDC, oldFont);
}

static LRESULT CALLBACK CtrlWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCHITTEST: {
            LRESULT hit = DefWindowProcW(hwnd, msg, wParam, lParam);
            if (hit == HTCLIENT) return HTCAPTION; // Drag anywhere on empty bar space
            return hit;
        }
        case WM_DRAWITEM: {
            DrawOwnerButton(reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
            return TRUE;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, RGB(15, 23, 42));
            SetTextColor(hdc, RGB(56, 189, 248));
            return reinterpret_cast<LRESULT>(g_app.bgBrush);
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_app.bgBrush);
            FrameRect(hdc, &rc, g_app.borderBrush);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_APP_STATUS: {
            std::wstring st;
            {
                std::lock_guard<std::mutex> lk(g_app.renderMtx);
                st = g_app.statusText;
            }
            SetWindowTextW(GetDlgItem(hwnd, 200), st.c_str());
            return 0;
        }
        case WM_HOTKEY: {
            switch (wParam) {
                case HK_TRANSLATE: TriggerTranslate(); break;
                case HK_REGION: OpenRegionSelector(); break;
                case HK_CLEAR: ClearOverlay(); break;
            }
            return 0;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (id == ID_BTN_TRANSLATE) {
                TriggerTranslate();
            } else if (id == ID_BTN_AREA) {
                OpenRegionSelector();
                InvalidateRect(GetDlgItem(hwnd, ID_BTN_AREA), nullptr, TRUE);
            } else if (id == ID_BTN_WINDOW) {
                ShowWindowPickerMenu();
                InvalidateRect(GetDlgItem(hwnd, ID_BTN_WINDOW), nullptr, TRUE);
            } else if (id == ID_BTN_HQ) {
                bool next = !g_app.hqMode.load();
                g_app.hqMode = next;
                HWND btn = GetDlgItem(hwnd, ID_BTN_HQ);
                SetWindowTextW(btn, next ? L"HQ 2x" : L"HQ 1x");
                InvalidateRect(btn, nullptr, TRUE);
            } else if (id == ID_BTN_CLEAR) {
                ClearOverlay();
            } else if (id == ID_CB_OCR_LANG && code == CBN_SELCHANGE) {
                HWND cb = GetDlgItem(hwnd, ID_CB_OCR_LANG);
                int idx = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
                if (idx >= 0 && idx < static_cast<int>(g_app.ocrLangs.size())) {
                    g_app.selectedOcrLang = g_app.ocrLangs[idx];
                }
            } else if (id == ID_CB_TARGET && code == CBN_SELCHANGE) {
                HWND cb = GetDlgItem(hwnd, ID_CB_TARGET);
                int idx = static_cast<int>(SendMessageW(cb, CB_GETCURSEL, 0, 0));
                if (idx >= 0 && idx < static_cast<int>(std::size(kTargetLangs))) {
                    g_app.selectedTargetLang = kTargetLangs[idx].code;
                }
            } else if (id == ID_BTN_MINIMIZE) {
                ShowWindow(hwnd, SW_MINIMIZE);
            } else if (id == ID_BTN_CLOSE) {
                PostQuitMessage(0);
            }
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HWND CreateBtn(HWND parent, int id, const wchar_t* text, int x, int y, int w, int h) {
    return CreateWindowExW(
        0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
        x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        g_app.hInst, nullptr);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    g_app.hInst = hInstance;
    EnablePerMonitorDpi();

    if (!g_app.ocr.Init()) {
        MessageBoxW(nullptr, L"Falha ao inicializar o OCR nativo do Windows.", L"Sint Traducoes", MB_ICONERROR);
        return 1;
    }
    g_app.trans.Init();

    g_app.ocrLangs = g_app.ocr.GetAvailableLanguages();
    if (g_app.ocrLangs.empty()) g_app.ocrLangs.push_back(L"en-US");
    g_app.selectedOcrLang = g_app.ocrLangs[0];
    for (const auto& l : g_app.ocrLangs) {
        if (l == L"en-US") { g_app.selectedOcrLang = l; break; }
    }

    // Start GDI+
    Gdiplus::GdiplusStartupInput gdiInput;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiInput, nullptr);

    g_app.screenW = GetSystemMetrics(SM_CXSCREEN);
    g_app.screenH = GetSystemMetrics(SM_CYSCREEN);

    g_app.uiFont = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_app.uiFontBold = CreateFontW(14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                   OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    g_app.bgBrush = CreateSolidBrush(RGB(15, 23, 42));
    g_app.btnBrush = CreateSolidBrush(RGB(30, 41, 59));
    g_app.btnAccentBrush = CreateSolidBrush(RGB(37, 99, 235));
    g_app.btnActiveBrush = CreateSolidBrush(RGB(5, 150, 105));
    g_app.btnCloseBrush = CreateSolidBrush(RGB(127, 29, 29));
    g_app.borderBrush = CreateSolidBrush(RGB(51, 65, 85));

    HICON hAppIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));

    // Register window classes
    WNDCLASSEXW wcOv{};
    wcOv.cbSize = sizeof(wcOv);
    wcOv.lpfnWndProc = OverlayWndProc;
    wcOv.hInstance = hInstance;
    wcOv.lpszClassName = L"ScreenTranslatorOverlayClass";
    RegisterClassExW(&wcOv);

    WNDCLASSEXW wcCtrl{};
    wcCtrl.cbSize = sizeof(wcCtrl);
    wcCtrl.lpfnWndProc = CtrlWndProc;
    wcCtrl.hInstance = hInstance;
    wcCtrl.hIcon = hAppIcon;
    wcCtrl.hIconSm = hAppIcon;
    wcCtrl.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wcCtrl.lpszClassName = L"ScreenTranslatorCtrlClass";
    RegisterClassExW(&wcCtrl);

    WNDCLASSEXW wcReg{};
    wcReg.cbSize = sizeof(wcReg);
    wcReg.lpfnWndProc = RegionWndProc;
    wcReg.hInstance = hInstance;
    wcReg.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wcReg.lpszClassName = L"RegionSelectorClass";
    RegisterClassExW(&wcReg);

    // 1. Create Transparent Click-Through Overlay
    g_app.hwndOverlay = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
        L"ScreenTranslatorOverlayClass",
        L"TradutorOverlay",
        WS_POPUP | WS_VISIBLE,
        0, 0, g_app.screenW, g_app.screenH,
        nullptr, nullptr, hInstance, nullptr);
    SetWindowDisplayAffinity(g_app.hwndOverlay, WDA_EXCLUDEFROMCAPTURE);
    RenderOverlay();

    // 2. Create Floating Control Bar (minimizable & closable)
    const int barW = 860;
    const int barH = 44;
    const int barX = std::max(10, (g_app.screenW - barW) / 2);
    g_app.hwndCtrl = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_APPWINDOW,
        L"ScreenTranslatorCtrlClass",
        L"Sint Traducoes",
        WS_POPUP | WS_VISIBLE | WS_MINIMIZEBOX,
        barX, 12, barW, barH,
        nullptr, nullptr, hInstance, nullptr);
    if (hAppIcon) {
        SendMessageW(g_app.hwndCtrl, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hAppIcon));
        SendMessageW(g_app.hwndCtrl, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hAppIcon));
    }
    SetWindowDisplayAffinity(g_app.hwndCtrl, WDA_EXCLUDEFROMCAPTURE);

    int x = 10;
    CreateBtn(g_app.hwndCtrl, ID_BTN_TRANSLATE, L"Traduzir (Ctrl+Shift+T)", x, 7, 158, 30); x += 164;
    CreateBtn(g_app.hwndCtrl, ID_BTN_AREA,      L"Área",                    x, 7, 74,  30); x += 80;
    CreateBtn(g_app.hwndCtrl, ID_BTN_WINDOW,    L"Programa ▾",              x, 7, 120, 30); x += 126;
    CreateBtn(g_app.hwndCtrl, ID_BTN_HQ,        L"HQ 2x",                   x, 7, 60,  30); x += 66;
    CreateBtn(g_app.hwndCtrl, ID_BTN_CLEAR,     L"Limpar",                  x, 7, 66,  30); x += 72;

    HWND cbOcr = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                 WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                 x, 10, 74, 200, g_app.hwndCtrl,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CB_OCR_LANG)),
                                 hInstance, nullptr);
    SendMessageW(cbOcr, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.uiFont), TRUE);
    int selOcrIdx = 0;
    for (size_t i = 0; i < g_app.ocrLangs.size(); ++i) {
        SendMessageW(cbOcr, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(g_app.ocrLangs[i].c_str()));
        if (g_app.ocrLangs[i] == g_app.selectedOcrLang) selOcrIdx = static_cast<int>(i);
    }
    SendMessageW(cbOcr, CB_SETCURSEL, selOcrIdx, 0);
    x += 80;

    HWND cbTarget = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                    WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                    x, 10, 122, 220, g_app.hwndCtrl,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CB_TARGET)),
                                    hInstance, nullptr);
    SendMessageW(cbTarget, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.uiFont), TRUE);
    for (const auto& item : kTargetLangs) {
        SendMessageW(cbTarget, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.label));
    }
    SendMessageW(cbTarget, CB_SETCURSEL, 0, 0);
    x += 128;

    HWND lblStatus = CreateWindowExW(0, L"STATIC", L"Pronto",
                                     WS_CHILD | WS_VISIBLE | SS_LEFT,
                                     x, 13, 66, 20, g_app.hwndCtrl,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(200)),
                                     hInstance, nullptr);
    SendMessageW(lblStatus, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.uiFont), TRUE);

    CreateBtn(g_app.hwndCtrl, ID_BTN_MINIMIZE, L"—", barW - 72, 7, 30, 30);
    CreateBtn(g_app.hwndCtrl, ID_BTN_CLOSE,    L"✕", barW - 38, 7, 30, 30);

    // Register global hotkeys
    RegisterHotKey(g_app.hwndCtrl, HK_TRANSLATE, MOD_CONTROL | MOD_SHIFT, 'T');
    RegisterHotKey(g_app.hwndCtrl, HK_REGION,    MOD_CONTROL | MOD_SHIFT, 'R');
    RegisterHotKey(g_app.hwndCtrl, HK_CLEAR,     MOD_CONTROL | MOD_SHIFT, 'X');

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnregisterHotKey(g_app.hwndCtrl, HK_TRANSLATE);
    UnregisterHotKey(g_app.hwndCtrl, HK_REGION);
    UnregisterHotKey(g_app.hwndCtrl, HK_CLEAR);

    DeleteObject(g_app.uiFont);
    DeleteObject(g_app.uiFontBold);
    DeleteObject(g_app.bgBrush);
    DeleteObject(g_app.btnBrush);
    DeleteObject(g_app.btnAccentBrush);
    DeleteObject(g_app.btnActiveBrush);
    DeleteObject(g_app.btnCloseBrush);
    DeleteObject(g_app.borderBrush);

    Gdiplus::GdiplusShutdown(gdiToken);
    return 0;
}
