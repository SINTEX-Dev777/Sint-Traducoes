#pragma once

#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <unknwn.h>
#include <cstdint>
#include <string>
#include <vector>
#include <cstring>

// Minimal WinRT ABI definitions for Windows.Media.Ocr without needing C++/WinRT or WinMD headers.

namespace winrt_ocr {

struct RectF {
    float X;
    float Y;
    float Width;
    float Height;
};

struct OcrWordData {
    std::wstring text;
    RectF rect;
};

struct OcrLineData {
    std::wstring text;
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// --- Generic WinRT / COM helpers ---
template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() = default;
    ~ComPtr() { Reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& o) noexcept : ptr(o.ptr) { o.ptr = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) { Reset(); ptr = o.ptr; o.ptr = nullptr; }
        return *this;
    }
    void Reset() {
        if (ptr) { ptr->Release(); ptr = nullptr; }
    }
    T** Put() { Reset(); return &ptr; }
    T* Get() const { return ptr; }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

struct HStringWrap {
    HSTRING h = nullptr;
    explicit HStringWrap(const wchar_t* s) {
        if (s) WindowsCreateString(s, static_cast<UINT32>(wcslen(s)), &h);
    }
    ~HStringWrap() {
        if (h) WindowsDeleteString(h);
    }
    HStringWrap(const HStringWrap&) = delete;
    HStringWrap& operator=(const HStringWrap&) = delete;
};

// --- WinRT Interface Definitions ---
// Note: IInspectable has 6 methods (IUnknown 3 + GetIids, GetRuntimeClassName, GetTrustLevel).

enum class AsyncStatus : int32_t {
    Started = 0,
    Completed = 1,
    Canceled = 2,
    Error = 3
};

struct IAsyncInfo : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(uint32_t* id) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(AsyncStatus* status) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ErrorCode(HRESULT* errorCode) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

template <typename TResult>
struct IAsyncOperation : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(IUnknown** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(TResult* results) = 0;
};

template <typename T>
struct IVectorView : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(uint32_t index, T* item) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(uint32_t* size) = 0;
    virtual HRESULT STDMETHODCALLTYPE IndexOf(T value, uint32_t* index, boolean* found) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMany(uint32_t startIndex, uint32_t capacity, T* value, uint32_t* actual) = 0;
};

struct ILanguage : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_LanguageTag(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_NativeName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Script(HSTRING* value) = 0;
};

struct ILanguageFactory : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateLanguage(HSTRING languageTag, ILanguage** result) = 0;
};

struct IBuffer : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Capacity(uint32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Length(uint32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Length(uint32_t value) = 0;
};

struct IBufferFactory : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(uint32_t capacity, IBuffer** value) = 0;
};

struct IBufferByteAccess : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Buffer(uint8_t** value) = 0;
};

struct ISoftwareBitmap : public IInspectable {
    // We only need to pass it to OcrEngine::RecognizeAsync and Release() it.
};

struct ISoftwareBitmapFactory : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Create(int32_t format, int32_t width, int32_t height, ISoftwareBitmap** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateWithAlpha(int32_t format, int32_t width, int32_t height, int32_t alpha, ISoftwareBitmap** value) = 0;
};

struct ISoftwareBitmapStatics : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Copy(ISoftwareBitmap* source, ISoftwareBitmap** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Convert(ISoftwareBitmap* source, int32_t format, ISoftwareBitmap** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE ConvertWithAlpha(ISoftwareBitmap* source, int32_t format, int32_t alpha, ISoftwareBitmap** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCopyFromBuffer(IBuffer* source, int32_t format, int32_t width, int32_t height, ISoftwareBitmap** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCopyWithAlphaFromBuffer(IBuffer* source, int32_t format, int32_t width, int32_t height, int32_t alpha, ISoftwareBitmap** value) = 0;
};

struct IOcrWord : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_BoundingRect(RectF* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};

struct IOcrLine : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Words(IVectorView<IOcrWord*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};

struct IOcrResult : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Lines(IVectorView<IOcrLine*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TextAngle(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};

struct IOcrEngine : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RecognizeAsync(ISoftwareBitmap* bitmap, IAsyncOperation<IOcrResult*>** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RecognizerLanguage(ILanguage** value) = 0;
};

struct IOcrEngineStatics : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MaxImageDimension(uint32_t* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AvailableRecognizerLanguages(IVectorView<ILanguage*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsLanguageSupported(ILanguage* language, boolean* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromLanguage(ILanguage* language, IOcrEngine** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromUserProfileLanguages(IOcrEngine** result) = 0;
};

// GUIDs
static const GUID IID_IAsyncInfo          = {0x00000036, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID IID_ILanguageFactory    = {0x9B0252AC, 0x0C27, 0x44F8, {0xB7,0x92,0x97,0x93,0xFB,0x66,0xC6,0x3E}};
static const GUID IID_IBufferFactory      = {0x71AF914D, 0xC10F, 0x484B, {0xBC,0x50,0x14,0xBC,0x62,0x3B,0x3A,0x27}};
static const GUID IID_IBufferByteAccess   = {0x905A0FEF, 0xBC53, 0x11DF, {0x8C,0x49,0x00,0x1E,0x4F,0xC6,0x86,0xDA}};
static const GUID IID_ISoftwareBitmapStatics = {0xDF0385DB, 0x672F, 0x4A9D, {0x80,0x6E,0xC2,0x44,0x2F,0x34,0x3E,0x86}};
static const GUID IID_IOcrEngineStatics   = {0x5BFFA85A, 0x3384, 0x3540, {0x99,0x40,0x69,0x91,0x20,0xD4,0x28,0xA8}};

// BitmapPixelFormat::Bgra8 = 87, BitmapAlphaMode::Premultiplied = 0
constexpr int32_t PIXEL_FORMAT_BGRA8 = 87;
constexpr int32_t ALPHA_PREMULTIPLIED = 0;

inline std::wstring HStringToWString(HSTRING hs) {
    if (!hs) return L"";
    UINT32 len = 0;
    const wchar_t* buf = WindowsGetStringRawBuffer(hs, &len);
    return buf ? std::wstring(buf, len) : L"";
}

template <typename TResult>
inline bool WaitAsync(IAsyncOperation<TResult>* op, TResult* outResult) {
    if (!op) return false;
    ComPtr<IAsyncInfo> info;
    if (FAILED(op->QueryInterface(IID_IAsyncInfo, reinterpret_cast<void**>(info.Put())))) {
        return false;
    }
    AsyncStatus status = AsyncStatus::Started;
    for (int i = 0; i < 1000; ++i) {
        if (FAILED(info->get_Status(&status))) return false;
        if (status != AsyncStatus::Started) break;
        Sleep(5);
    }
    if (status != AsyncStatus::Completed) return false;
    return SUCCEEDED(op->GetResults(outResult));
}

class WinRtOcrEngine {
public:
    WinRtOcrEngine() = default;
    ~WinRtOcrEngine() {
        engine_.Reset();
        ocrStatics_.Reset();
        bmpStatics_.Reset();
        bufFactory_.Reset();
        langFactory_.Reset();
    }

    bool Init() {
        HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
            return false;
        }
        {
            HStringWrap name(L"Windows.Media.Ocr.OcrEngine");
            if (FAILED(RoGetActivationFactory(name.h, IID_IOcrEngineStatics, reinterpret_cast<void**>(ocrStatics_.Put())))) {
                return false;
            }
        }
        {
            HStringWrap name(L"Windows.Graphics.Imaging.SoftwareBitmap");
            if (FAILED(RoGetActivationFactory(name.h, IID_ISoftwareBitmapStatics, reinterpret_cast<void**>(bmpStatics_.Put())))) {
                return false;
            }
        }
        {
            HStringWrap name(L"Windows.Storage.Streams.Buffer");
            if (FAILED(RoGetActivationFactory(name.h, IID_IBufferFactory, reinterpret_cast<void**>(bufFactory_.Put())))) {
                return false;
            }
        }
        {
            HStringWrap name(L"Windows.Globalization.Language");
            if (FAILED(RoGetActivationFactory(name.h, IID_ILanguageFactory, reinterpret_cast<void**>(langFactory_.Put())))) {
                return false;
            }
        }
        return SetLanguage(L"en-US");
    }

    std::vector<std::wstring> GetAvailableLanguages() {
        std::vector<std::wstring> langs;
        if (!ocrStatics_) return langs;
        ComPtr<IVectorView<ILanguage*>> view;
        if (FAILED(ocrStatics_->get_AvailableRecognizerLanguages(view.Put())) || !view) return langs;
        uint32_t count = 0;
        view->get_Size(&count);
        for (uint32_t i = 0; i < count; ++i) {
            ComPtr<ILanguage> lang;
            if (SUCCEEDED(view->GetAt(i, lang.Put())) && lang) {
                HSTRING hs = nullptr;
                if (SUCCEEDED(lang->get_LanguageTag(&hs))) {
                    langs.push_back(HStringToWString(hs));
                    WindowsDeleteString(hs);
                }
            }
        }
        return langs;
    }

    bool SetLanguage(const std::wstring& langTag) {
        if (!ocrStatics_) return false;
        if (langTag == currentLang_ && engine_) return true;

        ComPtr<IOcrEngine> newEngine;
        if (langFactory_ && !langTag.empty()) {
            HStringWrap hs(langTag.c_str());
            ComPtr<ILanguage> lang;
            if (SUCCEEDED(langFactory_->CreateLanguage(hs.h, lang.Put())) && lang) {
                ocrStatics_->TryCreateFromLanguage(lang.Get(), newEngine.Put());
            }
        }
        if (!newEngine) {
            ocrStatics_->TryCreateFromUserProfileLanguages(newEngine.Put());
        }
        if (!newEngine) return false;
        engine_ = std::move(newEngine);
        currentLang_ = langTag;
        return true;
    }

    std::vector<OcrLineData> RecognizeBgra(const uint8_t* bgraPixels, int width, int height, int offsetX = 0, int offsetY = 0, float scaleUsed = 1.0f) {
        std::vector<OcrLineData> linesOut;
        if (!engine_ || !bmpStatics_ || !bufFactory_ || !bgraPixels || width <= 0 || height <= 0) {
            return linesOut;
        }

        const uint32_t byteSize = static_cast<uint32_t>(width) * static_cast<uint32_t>(height) * 4u;
        ComPtr<IBuffer> buf;
        if (FAILED(bufFactory_->Create(byteSize, buf.Put())) || !buf) return linesOut;
        buf->put_Length(byteSize);

        ComPtr<IBufferByteAccess> byteAccess;
        if (FAILED(buf->QueryInterface(IID_IBufferByteAccess, reinterpret_cast<void**>(byteAccess.Put()))) || !byteAccess) {
            return linesOut;
        }
        uint8_t* dest = nullptr;
        if (FAILED(byteAccess->Buffer(&dest)) || !dest) return linesOut;
        std::memcpy(dest, bgraPixels, byteSize);

        ComPtr<ISoftwareBitmap> softBmp;
        if (FAILED(bmpStatics_->CreateCopyWithAlphaFromBuffer(buf.Get(), PIXEL_FORMAT_BGRA8, width, height, ALPHA_PREMULTIPLIED, softBmp.Put())) || !softBmp) {
            return linesOut;
        }

        ComPtr<IAsyncOperation<IOcrResult*>> op;
        if (FAILED(engine_->RecognizeAsync(softBmp.Get(), op.Put())) || !op) return linesOut;

        ComPtr<IOcrResult> result;
        if (!WaitAsync(op.Get(), result.Put()) || !result) return linesOut;

        ComPtr<IVectorView<IOcrLine*>> linesView;
        if (FAILED(result->get_Lines(linesView.Put())) || !linesView) return linesOut;

        uint32_t lineCount = 0;
        linesView->get_Size(&lineCount);
        for (uint32_t i = 0; i < lineCount; ++i) {
            ComPtr<IOcrLine> line;
            if (FAILED(linesView->GetAt(i, line.Put())) || !line) continue;

            HSTRING hsText = nullptr;
            if (FAILED(line->get_Text(&hsText))) continue;
            std::wstring text = HStringToWString(hsText);
            WindowsDeleteString(hsText);
            if (text.empty()) continue;

            ComPtr<IVectorView<IOcrWord*>> wordsView;
            if (FAILED(line->get_Words(wordsView.Put())) || !wordsView) continue;

            uint32_t wordCount = 0;
            wordsView->get_Size(&wordCount);
            if (wordCount == 0) continue;

            float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
            for (uint32_t w = 0; w < wordCount; ++w) {
                ComPtr<IOcrWord> word;
                if (FAILED(wordsView->GetAt(w, word.Put())) || !word) continue;
                RectF r{};
                if (SUCCEEDED(word->get_BoundingRect(&r))) {
                    if (r.X < minX) minX = r.X;
                    if (r.Y < minY) minY = r.Y;
                    if (r.X + r.Width > maxX) maxX = r.X + r.Width;
                    if (r.Y + r.Height > maxY) maxY = r.Y + r.Height;
                }
            }
            if (maxX <= minX || maxY <= minY) continue;

            OcrLineData item;
            item.text = std::move(text);
            item.x = offsetX + static_cast<int>(minX / scaleUsed + 0.5f);
            item.y = offsetY + static_cast<int>(minY / scaleUsed + 0.5f);
            item.w = static_cast<int>((maxX - minX) / scaleUsed + 0.5f);
            item.h = static_cast<int>((maxY - minY) / scaleUsed + 0.5f);
            linesOut.push_back(std::move(item));
        }

        return linesOut;
    }

private:
    ComPtr<IOcrEngineStatics> ocrStatics_;
    ComPtr<ISoftwareBitmapStatics> bmpStatics_;
    ComPtr<IBufferFactory> bufFactory_;
    ComPtr<ILanguageFactory> langFactory_;
    ComPtr<IOcrEngine> engine_;
    std::wstring currentLang_;
};

} // namespace winrt_ocr
