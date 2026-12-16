#pragma once

#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <list>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace translator {

inline std::string WideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), &out[0], len, nullptr, nullptr);
    return out;
}

inline std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], len);
    return out;
}

inline std::wstring UrlEncodeWide(const std::wstring& ws) {
    std::string utf8 = WideToUtf8(ws);
    static const wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring out;
    out.reserve(utf8.size() * 3);
    for (unsigned char c : utf8) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<wchar_t>(c));
        } else {
            out.push_back(L'%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

// Extract and unescape translated segments from Google Translate's [[[ "seg", "orig", ... ], ...]] JSON response.
inline std::wstring ParseGoogleTranslateJson(const std::string& json) {
    if (json.size() < 4 || json[0] != '[') return L"";

    // Expect leading [[
    size_t i = 1;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) ++i;
    if (i >= json.size() || json[i] != '[') return L"";
    ++i;

    std::string resultUtf8;
    auto parseJsonString = [&](size_t& pos, std::string& out) -> bool {
        if (pos >= json.size() || json[pos] != '"') return false;
        ++pos;
        while (pos < json.size()) {
            char c = json[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < json.size()) {
                char esc = json[pos++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos + 4 <= json.size()) {
                            unsigned int cp = 0;
                            std::istringstream iss(json.substr(pos, 4));
                            iss >> std::hex >> cp;
                            pos += 4;
                            if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= json.size() && json[pos] == '\\' && json[pos + 1] == 'u') {
                                unsigned int low = 0;
                                std::istringstream iss2(json.substr(pos + 2, 4));
                                iss2 >> std::hex >> low;
                                pos += 6;
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            }
                            if (cp <= 0x7F) {
                                out.push_back(static_cast<char>(cp));
                            } else if (cp <= 0x7FF) {
                                out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            } else if (cp <= 0xFFFF) {
                                out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                            }
                        }
                        break;
                    }
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    };

    // Walk elements of outer array [ [seg, orig, ...], [seg2, orig2, ...], ... ]
    int depth = 0;
    while (i < json.size()) {
        char c = json[i];
        if (c == ']' && depth == 0) break;
        if (c == '[') {
            ++depth;
            ++i;
            if (depth == 1) {
                while (i < json.size() && (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) ++i;
                if (i < json.size() && json[i] == '"') {
                    parseJsonString(i, resultUtf8);
                }
            }
            continue;
        }
        if (c == ']') {
            --depth;
            ++i;
            continue;
        }
        if (c == '"') {
            std::string dummy;
            parseJsonString(i, dummy);
            continue;
        }
        ++i;
    }

    return Utf8ToWide(resultUtf8);
}

class WinHttpTranslator {
public:
    static constexpr size_t MAX_CACHE = 4000;

    WinHttpTranslator() = default;
    ~WinHttpTranslator() { Shutdown(); }

    bool Init() {
        session_ = WinHttpOpen(L"ScreenTranslatorCpp/1.0",
                               WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS,
                               0);
        if (!session_) return false;
        WinHttpSetTimeouts(session_, 4000, 4000, 5000, 7000);
        connect_ = WinHttpConnect(session_, L"translate.googleapis.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        return connect_ != nullptr;
    }

    void Shutdown() {
        if (connect_) { WinHttpCloseHandle(connect_); connect_ = nullptr; }
        if (session_) { WinHttpCloseHandle(session_); session_ = nullptr; }
    }

    std::wstring TranslateSingle(const std::wstring& text, const std::wstring& sl, const std::wstring& tl) {
        if (text.empty()) return L"";

        std::string key = WideToUtf8(sl) + ":" + WideToUtf8(tl) + ":" + WideToUtf8(text);
        {
            std::lock_guard<std::mutex> lk(cacheMtx_);
            auto it = cacheMap_.find(key);
            if (it != cacheMap_.end()) {
                lru_.splice(lru_.begin(), lru_, it->second.second);
                return it->second.first;
            }
        }

        if (!connect_) return text;

        std::wstring path = L"/translate_a/single?client=gtx&sl=" + UrlEncodeWide(sl) +
                             L"&tl=" + UrlEncodeWide(tl) +
                             L"&dt=t&q=" + UrlEncodeWide(text);

        HINTERNET req = WinHttpOpenRequest(connect_, L"GET", path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           WINHTTP_FLAG_SECURE);
        if (!req) return text;

        std::wstring translated = text;
        if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0;
            DWORD sz = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                std::string body;
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
                    std::string chunk(avail, '\0');
                    DWORD read = 0;
                    if (WinHttpReadData(req, &chunk[0], avail, &read) && read > 0) {
                        chunk.resize(read);
                        body += chunk;
                    } else {
                        break;
                    }
                }
                std::wstring parsed = ParseGoogleTranslateJson(body);
                if (!parsed.empty()) {
                    translated = std::move(parsed);
                    std::lock_guard<std::mutex> lk(cacheMtx_);
                    if (cacheMap_.size() >= MAX_CACHE) {
                        const std::string& oldest = lru_.back();
                        cacheMap_.erase(oldest);
                        lru_.pop_back();
                    }
                    lru_.push_front(key);
                    cacheMap_[key] = {translated, lru_.begin()};
                }
            }
        }

        WinHttpCloseHandle(req);
        return translated;
    }

    std::vector<std::wstring> TranslateBatch(const std::vector<std::wstring>& texts,
                                             const std::wstring& sl,
                                             const std::wstring& tl) {
        std::vector<std::wstring> results(texts.size());
        if (texts.empty()) return results;

        std::atomic<size_t> nextIdx{0};
        const size_t numThreads = std::min<size_t>(6, texts.size());
        std::vector<std::thread> pool;
        pool.reserve(numThreads);

        for (size_t t = 0; t < numThreads; ++t) {
            pool.emplace_back([&]() {
                while (true) {
                    size_t idx = nextIdx.fetch_add(1);
                    if (idx >= texts.size()) break;
                    results[idx] = TranslateSingle(texts[idx], sl, tl);
                }
            });
        }
        for (auto& th : pool) th.join();
        return results;
    }

private:
    HINTERNET session_ = nullptr;
    HINTERNET connect_ = nullptr;
    std::mutex cacheMtx_;
    std::list<std::string> lru_;
    std::unordered_map<std::string, std::pair<std::wstring, std::list<std::string>::iterator>> cacheMap_;
};

} // namespace translator
