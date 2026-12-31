/*
 *   FlightMap - X-Plane 12 Standalone Electronic Flight Bag
 *   Copyright (C) 2024-2026 FlightMap Contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "bridge/MapCache.h"
#include "core/Log.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#endif

namespace flightmap {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {

constexpr uint64_t kDefaultLimitMB = 1024;
constexpr uint64_t kMinLimitMB = 32;
constexpr uint64_t kMaxLimitMB = 1024ull * 1024ull;
constexpr int64_t kMetaFreshSeconds = 3600;
constexpr int kProtectedRecentSeconds = 30;
constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthRadiusM = 6371000.0;

const char* const kAllowedStyles[] = {"dark", "positron", "liberty", "bright", "fiord"};

bool endsWithStr(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool startsWithStr(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string urlDecodeStr(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out += static_cast<char>((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

std::string getQueryParam(const std::string& path, const std::string& key) {
    size_t q = path.find('?');
    if (q == std::string::npos) return "";
    std::string query = path.substr(q + 1);
    std::stringstream ss(query);
    std::string item;
    while (std::getline(ss, item, '&')) {
        size_t eq = item.find('=');
        std::string k = eq == std::string::npos ? item : item.substr(0, eq);
        if (urlDecodeStr(k) == key) {
            return eq == std::string::npos ? "" : urlDecodeStr(item.substr(eq + 1));
        }
    }
    return "";
}

std::string stripQuery(const std::string& path) {
    size_t q = path.find('?');
    return q == std::string::npos ? path : path.substr(0, q);
}

std::vector<std::string> splitPath(const std::string& s) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find('/', start);
        if (pos == std::string::npos) pos = s.size();
        if (pos > start) parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

bool parsePositiveInt(const std::string& s, int& out) {
    if (s.empty() || s.size() > 9) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    out = std::atoi(s.c_str());
    return true;
}

bool parseDouble(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool safeSegment(const std::string& s, size_t maxLen = 128) {
    if (s.empty() || s.size() > maxLen) return false;
    if (s == "." || s == "..") return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f) return false;
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') return false;
    }
    return true;
}

std::string sanitizeFileSegment(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' ||
            c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            out += '_';
        } else {
            out += static_cast<char>(c);
        }
    }
    if (out.empty() || out == "." || out == "..") out = "_";
    return out;
}

bool readFileBytes(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff sz = f.tellg();
    if (sz <= 0) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    f.read(&out[0], sz);
    return f.good() || f.gcount() == sz;
}

bool writeFileAtomic(const std::string& path, const std::string& data) {
    std::error_code ec;
    fs::path p(path);
    fs::create_directories(p.parent_path(), ec);
    static std::mutex tmpMu;
    static unsigned long long tmpSeq = 0;
    unsigned long long seq;
    {
        std::lock_guard<std::mutex> lk(tmpMu);
        seq = ++tmpSeq;
    }
    std::string tmp = path + ".tmp" + std::to_string(seq);
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0) ok = false;
    if (!ok) {
        std::remove(tmp.c_str());
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(tmp.c_str());
        return false;
    }
#else
    fs::rename(tmp, path, ec);
    if (ec) {
        std::remove(tmp.c_str());
        return false;
    }
#endif
    return true;
}

double tileCenterLon(int z, int x) {
    double n = std::pow(2.0, z);
    return (x + 0.5) / n * 360.0 - 180.0;
}

double tileLatFromY(int z, double y) {
    double n = std::pow(2.0, z);
    double yn = 1.0 - 2.0 * y / n;
    return std::atan(std::sinh(kPi * yn)) * 180.0 / kPi;
}

double haversineMeters(double lat1, double lon1, double lat2, double lon2) {
    double p1 = lat1 * kPi / 180.0;
    double p2 = lat2 * kPi / 180.0;
    double dp = (lat2 - lat1) * kPi / 180.0;
    double dl = (lon2 - lon1) * kPi / 180.0;
    double a = std::sin(dp / 2) * std::sin(dp / 2) +
               std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
    return kEarthRadiusM * c;
}

std::string readWindowsUser() {
#ifdef _WIN32
    char buf[256] = {};
    DWORD n = GetEnvironmentVariableA("USERNAME", buf, sizeof(buf));
    if (n > 0 && n < sizeof(buf)) {
        std::string s(buf, n);
        if (!s.empty()) return s;
    }
#endif
    return "user";
}

#ifdef _WIN32
std::wstring widenUtf8(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &out[0], len);
    return out;
}

std::string narrowUtf8(const wchar_t* s) {
    if (!s || !*s) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s, -1, &out[0], len, nullptr, nullptr);
    return out;
}
#endif

struct HttpResponse {
    int status = 0;
    std::string body;
    std::string contentType;
};

} // namespace

struct MapCache::Impl {
    struct Entry {
        std::string rel;
        uint64_t size = 0;
        bool tile = false;
        int z = 0, x = 0, y = 0;
        Clock::time_point lastAccess{};
    };

    struct ViewState {
        bool valid = false;
        double lat = 0, lon = 0, zoom = 0;
        double w = 0, s = 0, e = 0, n = 0;
    };

    std::string cacheDir_;
    std::string downloadDir_;
    std::string assetDir_;
    std::string userAgent_;
    int port_ = 15000;

    uint64_t limitBytes_ = kDefaultLimitMB * 1024ull * 1024ull;
    std::unordered_map<std::string, Entry> entries_;
    uint64_t usedBytes_ = 0;
    ViewState view_;

    std::mutex mu_;
    std::mutex metaMu_;

#ifdef _WIN32
    HINTERNET session_ = nullptr;
    HINTERNET host_ = nullptr;
    std::mutex httpMu_;
#endif

    Impl() { userAgent_ = readWindowsUser() + " X-Plane12"; }

    ~Impl() {
#ifdef _WIN32
        if (host_) WinHttpCloseHandle(host_);
        if (session_) WinHttpCloseHandle(session_);
#endif
    }

    std::string localBase(const std::string& host) const {
        return host.empty() ? std::string{} : "http://" + host + ":" + std::to_string(port_);
    }

    static bool parseTileRel(const std::string& rel, bool& isTile, int& z, int& x, int& y) {
        auto parts = splitPath(rel);
        isTile = false;
        if (parts.size() != 4) return false;
        const std::string& kind = parts[0];
        bool isVec = (kind == "tiles" && endsWithStr(parts[3], ".pbf"));
        bool isNe2 = (kind == "ne2sr" && endsWithStr(parts[3], ".png"));
        if (!isVec && !isNe2) return false;
        std::string yStr = parts[3].substr(0, parts[3].size() - (isVec ? 4 : 4));
        if (!parsePositiveInt(parts[1], z) || !parsePositiveInt(parts[2], x) ||
            !parsePositiveInt(yStr, y)) return false;
        if (z < 0 || z > 22) return false;
        int max = 1 << z;
        if (x < 0 || x >= max || y < 0 || y >= max) return false;
        isTile = true;
        return true;
    }

    void loadConfig() {
        std::string raw;
        fs::path cfg = fs::path(cacheDir_) / "config.json";
        if (!readFileBytes(cfg.string(), raw)) return;
        auto pos = raw.find("\"limitMB\"");
        if (pos == std::string::npos) return;
        auto colon = raw.find(':', pos);
        if (colon == std::string::npos) return;
        size_t i = colon + 1;
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
        uint64_t v = 0;
        bool any = false;
        while (i < raw.size() && raw[i] >= '0' && raw[i] <= '9') {
            v = v * 10 + static_cast<uint64_t>(raw[i] - '0');
            any = true;
            ++i;
            if (v > kMaxLimitMB) { v = kMaxLimitMB; break; }
        }
        if (!any) return;
        if (v < kMinLimitMB) v = kMinLimitMB;
        if (v > kMaxLimitMB) v = kMaxLimitMB;
        limitBytes_ = v * 1024ull * 1024ull;
    }

    void saveConfigLocked() {
        uint64_t mb = limitBytes_ / (1024ull * 1024ull);
        std::string json = "{\"limitMB\":" + std::to_string(mb) + "}";
        writeFileAtomic((fs::path(cacheDir_) / "config.json").string(), json);
    }

    void scanCache() {
        std::error_code ec;
        entries_.clear();
        usedBytes_ = 0;
        fs::create_directories(cacheDir_, ec);
        if (!fs::exists(cacheDir_, ec)) return;
        for (auto it = fs::recursive_directory_iterator(
                 cacheDir_, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            std::string rel = fs::relative(it->path(), cacheDir_, ec).generic_string();
            if (rel.empty()) continue;
            if (rel == "config.json" || startsWithStr(rel, "meta/")) continue;
            Entry e;
            e.rel = rel;
            e.size = it->file_size(ec);
            if (ec) { e.size = 0; ec.clear(); }
            Entry probe;
            parseTileRel(rel, e.tile, e.z, e.x, e.y);
            e.lastAccess = Clock::now() - std::chrono::hours(24);
            entries_[rel] = e;
            usedBytes_ += e.size;
        }
    }

#ifdef _WIN32
    bool ensureHttp() {
        std::lock_guard<std::mutex> lk(httpMu_);
        if (!session_) {
            std::wstring ua = widenUtf8(userAgent_);
            session_ = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!session_) return false;
            WinHttpSetTimeouts(session_, 5000, 8000, 8000, 15000);
        }
        if (!host_) {
            host_ = WinHttpConnect(session_, L"tiles.openfreemap.org",
                                   INTERNET_DEFAULT_HTTPS_PORT, 0);
        }
        return host_ != nullptr;
    }

    HttpResponse httpGet(const std::string& upstreamPath) {
        HttpResponse res;
        if (!ensureHttp()) return res;
        std::string path = upstreamPath;
        for (int redirects = 0; redirects < 4; ++redirects) {
            std::wstring wpath = widenUtf8(path);
            if (wpath.empty()) return {};
            HINTERNET req = WinHttpOpenRequest(host_, L"GET", wpath.c_str(), nullptr, nullptr,
                                               nullptr, WINHTTP_FLAG_SECURE);
            if (!req) return {};
            bool ok = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                         WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                      WinHttpReceiveResponse(req, nullptr);
            if (!ok) {
                WinHttpCloseHandle(req);
                return {};
            }
            DWORD status = 0;
            DWORD statusSize = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                WINHTTP_NO_HEADER_INDEX);
            res.status = static_cast<int>(status);

            wchar_t ctBuf[128] = {};
            DWORD ctLen = sizeof(ctBuf);
            if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_TYPE,
                                    WINHTTP_HEADER_NAME_BY_INDEX, ctBuf, &ctLen,
                                    WINHTTP_NO_HEADER_INDEX)) {
                res.contentType = narrowUtf8(ctBuf);
            }

            if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                wchar_t locBuf[1024] = {};
                DWORD locLen = sizeof(locBuf);
                bool followed = false;
                if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION,
                                        WINHTTP_HEADER_NAME_BY_INDEX, locBuf, &locLen,
                                        WINHTTP_NO_HEADER_INDEX)) {
                    std::string loc = narrowUtf8(locBuf);
                    const std::string host = "tiles.openfreemap.org";
                    size_t hp = loc.find(host);
                    if (hp != std::string::npos) {
                        size_t slash = loc.find('/', hp + host.size());
                        if (slash != std::string::npos) {
                            path = loc.substr(slash);
                            followed = true;
                        }
                    }
                }
                WinHttpCloseHandle(req);
                if (followed) continue;
                return res;
            }

            std::string body;
            char buf[16384];
            DWORD n = 0;
            while (body.size() < 16 * 1024 * 1024 &&
                   WinHttpReadData(req, buf, sizeof(buf), &n) && n > 0) {
                body.append(buf, n);
            }
            res.body.swap(body);
            WinHttpCloseHandle(req);
            return res;
        }
        return res;
    }
#else
    bool ensureHttp() { return false; }
    HttpResponse httpGet(const std::string&) { return {}; }
#endif

    bool fetchMeta(const std::string& metaRel, const std::string& upstreamPath,
                   const std::string& localAssetRel, std::string& rawOut) {
        if (!localAssetRel.empty()) {
            if (readFileBytes((fs::path(assetDir_) / localAssetRel).string(), rawOut)) return true;
        }
        std::lock_guard<std::mutex> metaLk(metaMu_);
        fs::path metaPath = fs::path(cacheDir_) / metaRel;
        std::string cached;
        bool have = readFileBytes(metaPath.string(), cached);
        if (have) {
            std::error_code ec;
            auto mt = fs::last_write_time(metaPath, ec);
            if (!ec) {
                auto age = std::chrono::duration_cast<std::chrono::seconds>(
                               fs::file_time_type::clock::now() - mt).count();
                if (age >= 0 && age < kMetaFreshSeconds) {
                    rawOut = cached;
                    return true;
                }
            }
        }
        HttpResponse hr = httpGet(upstreamPath);
        if (hr.status == 200 && !hr.body.empty()) {
            writeFileAtomic(metaPath.string(), hr.body);
            rawOut = hr.body;
            return true;
        }
        if (have) {
            rawOut = cached;
            return true;
        }
        return false;
    }

    std::string rewriteStyle(const std::string& src, const std::string& base) const {
        std::string out = src;
        const char* hosts[] = {"https://tiles.openfreemap.org", "https://__TILEJSON_DOMAIN__"};
        for (const char* host : hosts) {
            std::string h(host);
            out = replaceAll(out, h + "/planet\"", base + "/mapcache/planet\"");
            out = replaceAll(out, h + "/sprites/", base + "/mapcache/sprites/");
            out = replaceAll(out, h + "/fonts/", base + "/mapcache/glyphs/");
            out = replaceAll(out, h + "/natural_earth/ne2sr/", base + "/mapcache/ne2sr/");
        }
        return out;
    }

    std::string rewriteTileJson(const std::string& src, const std::string& base) const {
        std::string out = src;
        size_t pos = out.find("\"tiles\":");
        if (pos == std::string::npos) return out;
        size_t lb = out.find('[', pos);
        if (lb == std::string::npos) return out;
        size_t i = lb;
        bool inStr = false;
        bool esc = false;
        int depth = 0;
        for (; i < out.size(); ++i) {
            char c = out[i];
            if (inStr) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') inStr = false;
                continue;
            }
            if (c == '"') { inStr = true; continue; }
            if (c == '[') depth++;
            else if (c == ']') {
                depth--;
                if (depth == 0) break;
            }
        }
        if (i >= out.size() || depth != 0) return out;
        std::string replacement = "\"tiles\":[\"" + base +
                                  "/mapcache/tiles/{z}/{x}/{y}.pbf\"]";
        out.replace(pos, i - pos + 1, replacement);
        return out;
    }

    bool tileInCurrentView(const Entry& e, const ViewState& v) const {
        if (!e.tile || !v.valid) return false;
        int vFloor = static_cast<int>(std::floor(v.zoom));
        int zmin = std::max(0, vFloor - 2);
        int zmax = std::min(14, vFloor + 1);
        if (e.z < zmin || e.z > zmax) return false;
        double n = std::pow(2.0, e.z);
        double west = e.x / n * 360.0 - 180.0;
        double east = (e.x + 1) / n * 360.0 - 180.0;
        double north = tileLatFromY(e.z, static_cast<double>(e.y));
        double south = tileLatFromY(e.z, e.y + 1.0);
        double padX = (v.e - v.w) * 0.15;
        double padY = (v.n - v.s) * 0.15;
        if (east < v.w - padX || west > v.e + padX) return false;
        if (north < v.s - padY || south > v.n + padY) return false;
        return true;
    }

    void evictLocked() {
        if (usedBytes_ <= limitBytes_) return;
        const uint64_t target = limitBytes_ * 9 / 10;
        const auto now = Clock::now();
        const ViewState view = view_;
        struct Cand {
            double key;
            std::string rel;
        };
        std::vector<Cand> cands;
        cands.reserve(entries_.size());
        for (const auto& kv : entries_) {
            const Entry& e = kv.second;
            if (!e.tile) continue;
            if (now - e.lastAccess < std::chrono::seconds(kProtectedRecentSeconds)) continue;
            if (tileInCurrentView(e, view)) continue;
            double key;
            if (view.valid) {
                double lon = tileCenterLon(e.z, e.x);
                double lat = tileLatFromY(e.z, e.y + 0.5);
                key = haversineMeters(view.lat, view.lon, lat, lon);
            } else {
                auto age = std::chrono::duration_cast<std::chrono::seconds>(now - e.lastAccess).count();
                key = -static_cast<double>(age);
            }
            cands.push_back({key, e.rel});
        }
        if (view.valid) {
            std::sort(cands.begin(), cands.end(),
                      [](const Cand& a, const Cand& b) { return a.key > b.key; });
        } else {
            std::sort(cands.begin(), cands.end(),
                      [](const Cand& a, const Cand& b) { return a.key < b.key; });
        }
        for (const auto& c : cands) {
            if (usedBytes_ <= target) break;
            auto it = entries_.find(c.rel);
            if (it == entries_.end()) continue;
            std::error_code ec;
            fs::remove(fs::path(cacheDir_) / it->second.rel, ec);
            usedBytes_ = usedBytes_ > it->second.size ? usedBytes_ - it->second.size : 0;
            entries_.erase(it);
        }
    }

    void addCacheEntryLocked(const std::string& rel, uint64_t size) {
        Entry e;
        e.rel = rel;
        e.size = size;
        e.lastAccess = Clock::now();
        parseTileRel(rel, e.tile, e.z, e.x, e.y);
        auto it = entries_.find(rel);
        if (it != entries_.end()) {
            usedBytes_ = usedBytes_ > it->second.size ? usedBytes_ - it->second.size : 0;
        }
        entries_[rel] = e;
        usedBytes_ += e.size;
        evictLocked();
    }

    // Serves a cacheable resource: downloaded dir -> cache dir -> upstream.
    void serveResource(const std::string& cacheRel, const std::string& downloadRel,
                       const std::string& localAssetRel, const std::string& upstreamPath,
                       int& code, std::string& body) {
        body.clear();
        code = 404;
        if (!localAssetRel.empty()) {
            if (readFileBytes((fs::path(assetDir_) / localAssetRel).string(), body)) {
                code = 200;
                return;
            }
        }
        if (!downloadRel.empty()) {
            std::string dlPath = (fs::path(downloadDir_) / downloadRel).string();
            if (readFileBytes(dlPath, body)) {
                code = 200;
                return;
            }
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = entries_.find(cacheRel);
            if (it != entries_.end()) {
                std::string path = (fs::path(cacheDir_) / it->second.rel).string();
                if (readFileBytes(path, body)) {
                    it->second.lastAccess = Clock::now();
                    code = 200;
                    return;
                }
                usedBytes_ = usedBytes_ > it->second.size ? usedBytes_ - it->second.size : 0;
                entries_.erase(it);
            }
        }
        HttpResponse hr = httpGet(upstreamPath);
        if (hr.status == 200 && !hr.body.empty()) {
            std::string cachePath = (fs::path(cacheDir_) / cacheRel).string();
            if (writeFileAtomic(cachePath, hr.body)) {
                std::lock_guard<std::mutex> lk(mu_);
                addCacheEntryLocked(cacheRel, hr.body.size());
            }
            body = std::move(hr.body);
            code = 200;
            return;
        }
        if (hr.status == 404 || hr.status == 204) {
            code = 404;
            return;
        }
        code = 500;
    }

    std::string statusJsonLocked() const {
        uint64_t mb = limitBytes_ / (1024ull * 1024ull);
        char buf[512];
        double usedMB = static_cast<double>(usedBytes_) / (1024.0 * 1024.0);
        std::snprintf(buf, sizeof(buf),
                      "{\"success\":true,\"limitMB\":%llu,\"usedBytes\":%llu,"
                      "\"usedMB\":%.2f,\"files\":%zu,\"cacheDir\":\"%s\"}",
                      static_cast<unsigned long long>(mb),
                      static_cast<unsigned long long>(usedBytes_),
                      usedMB, entries_.size(), jsonEscape(cacheDir_).c_str());
        return buf;
    }

    std::string statusJson() {
        std::lock_guard<std::mutex> lk(mu_);
        return statusJsonLocked();
    }

    void clearCache() {
        std::lock_guard<std::mutex> lk(mu_);
        std::error_code ec;
        if (fs::exists(cacheDir_, ec)) {
            for (auto it = fs::directory_iterator(cacheDir_, ec);
                 it != fs::directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it->path().filename().generic_string() == "config.json") continue;
                std::error_code rec;
                fs::remove_all(it->path(), rec);
            }
        }
        entries_.clear();
        usedBytes_ = 0;
    }

    bool setLimitMB(uint64_t mb) {
        if (mb < kMinLimitMB) mb = kMinLimitMB;
        if (mb > kMaxLimitMB) mb = kMaxLimitMB;
        std::lock_guard<std::mutex> lk(mu_);
        limitBytes_ = mb * 1024ull * 1024ull;
        saveConfigLocked();
        evictLocked();
        return true;
    }

    void updateView(const std::string& path) {
        double lat, lon, zoom;
        if (!parseDouble(getQueryParam(path, "lat"), lat) || lat < -90 || lat > 90) return;
        if (!parseDouble(getQueryParam(path, "lon"), lon) || lon < -180 || lon > 180) return;
        if (!parseDouble(getQueryParam(path, "zoom"), zoom) || zoom < 0 || zoom > 24) return;
        ViewState v;
        v.valid = true;
        v.lat = lat;
        v.lon = lon;
        v.zoom = zoom;
        std::string bounds = getQueryParam(path, "bounds");
        if (!bounds.empty()) {
            std::stringstream ss(bounds);
            std::string item;
            std::vector<double> vals;
            while (std::getline(ss, item, ',')) {
                double d;
                if (parseDouble(item, d)) vals.push_back(d);
            }
            if (vals.size() == 4) {
                v.w = vals[0];
                v.s = vals[1];
                v.e = vals[2];
                v.n = vals[3];
            } else {
                // derive a rough box around the center if bounds are missing
                v.w = lon - 1.0; v.e = lon + 1.0;
                v.s = lat - 1.0; v.n = lat + 1.0;
            }
        } else {
            v.w = lon - 1.0; v.e = lon + 1.0;
            v.s = lat - 1.0; v.n = lat + 1.0;
        }
        std::lock_guard<std::mutex> lk(mu_);
        view_ = v;
    }

    bool route(const std::string& method, const std::string& rawPath,
               int& code, std::string& contentType, std::string& body, const std::string& mapHost) {
        const std::string base = stripQuery(rawPath);
        if (!startsWithStr(base, "/mapcache/") && !startsWithStr(base, "/api/mapcache") &&
            !startsWithStr(base, "/api/map_view")) {
            return false;
        }
        code = 404;
        contentType = "text/plain";
        body.clear();
        if (method != "GET") {
            code = 405;
            return true;
        }

        if (base == "/api/map_view") {
            updateView(rawPath);
            code = 200;
            contentType = "application/json";
            body = "{\"success\":true}";
            return true;
        }
        if (base == "/api/mapcache/status") {
            code = 200;
            contentType = "application/json";
            body = statusJson();
            return true;
        }
        if (base == "/api/mapcache/config") {
            std::string s = getQueryParam(rawPath, "limitMB");
            if (!s.empty()) {
                int mb = 0;
                if (!parsePositiveInt(s, mb)) {
                    code = 400;
                    body = "{\"success\":false,\"error\":\"invalid limitMB\"}";
                    return true;
                }
                setLimitMB(static_cast<uint64_t>(mb));
            }
            code = 200;
            contentType = "application/json";
            body = statusJson();
            return true;
        }
        if (base == "/api/mapcache/clear") {
            clearCache();
            code = 200;
            contentType = "application/json";
            body = statusJson();
            return true;
        }
        if (base == "/mapcache/planet") {
            std::string raw;
            if (!fetchMeta("meta/planet.json", "/planet", "planet.json", raw)) {
                code = 500;
                return true;
            }
            code = 200;
            contentType = "application/json; charset=utf-8";
            body = rewriteTileJson(raw, localBase(mapHost));
            return true;
        }
        if (startsWithStr(base, "/mapcache/style/")) {
            std::string name = base.substr(std::strlen("/mapcache/style/"));
            bool allowed = false;
            for (const char* s : kAllowedStyles) {
                if (name == s) { allowed = true; break; }
            }
            if (!allowed) {
                code = 404;
                return true;
            }
            std::string raw;
            if (!fetchMeta("meta/style_" + name + ".json", "/styles/" + name, "styles/" + name + ".json", raw)) {
                code = 500;
                return true;
            }
            code = 200;
            contentType = "application/json; charset=utf-8";
            body = rewriteStyle(raw, localBase(mapHost));
            return true;
        }
        if (startsWithStr(base, "/mapcache/tiles/")) {
            std::string rel = base.substr(std::strlen("/mapcache/tiles/"));
            auto parts = splitPath(rel);
            if (parts.size() != 3 || !endsWithStr(parts[2], ".pbf")) {
                code = 404;
                return true;
            }
            int z, x, y;
            std::string yStr = parts[2].substr(0, parts[2].size() - 4);
            if (!parsePositiveInt(parts[0], z) || !parsePositiveInt(parts[1], x) ||
                !parsePositiveInt(yStr, y) || z < 0 || z > 22) {
                code = 404;
                return true;
            }
            int max = 1 << z;
            if (x < 0 || x >= max || y < 0 || y >= max) {
                code = 404;
                return true;
            }
            std::string key = parts[0] + "/" + parts[1] + "/" + parts[2];
            std::string dl = key;
            std::string up = "/planet/latest/" + parts[0] + "/" + parts[1] + "/" + parts[2];
            serveResource("tiles/" + key, dl, "", up, code, body);
            contentType = "application/x-protobuf";
            return true;
        }
        if (startsWithStr(base, "/mapcache/glyphs/")) {
            std::string suffix = base.substr(std::strlen("/mapcache/glyphs/"));
            size_t sl = suffix.find('/');
            if (sl == std::string::npos || sl == 0 || sl + 1 >= suffix.size() ||
                suffix.find('/', sl + 1) != std::string::npos) {
                code = 404;
                return true;
            }
            std::string fontEnc = suffix.substr(0, sl);
            std::string range = suffix.substr(sl + 1);
            if (fontEnc.find("..") != std::string::npos ||
                range.find("..") != std::string::npos ||
                !endsWithStr(range, ".pbf") || !safeSegment(range, 32)) {
                code = 404;
                return true;
            }
            std::string fontDec = sanitizeFileSegment(urlDecodeStr(fontEnc));
            std::string cacheRel = "fonts/" + fontDec + "/" + range;
            serveResource(cacheRel, "", "", "/fonts/" + suffix, code, body);
            contentType = "application/x-protobuf";
            return true;
        }
        if (startsWithStr(base, "/mapcache/sprites/")) {
            std::string suffix = base.substr(std::strlen("/mapcache/sprites/"));
            auto parts = splitPath(suffix);
            if (parts.empty() || parts.size() > 4) {
                code = 404;
                return true;
            }
            for (const auto& p : parts) {
                if (p == ".." || !safeSegment(p)) {
                    code = 404;
                    return true;
                }
            }
            serveResource("sprites/" + suffix, "", "sprites/" + suffix, "/sprites/" + suffix, code, body);
            contentType = endsWithStr(toLowerAscii(suffix), ".json") ? "application/json"
                                                                     : "image/png";
            return true;
        }
        if (startsWithStr(base, "/mapcache/ne2sr/")) {
            std::string rel = base.substr(std::strlen("/mapcache/ne2sr/"));
            auto parts = splitPath(rel);
            int z, x, y;
            if (parts.size() != 3 || !endsWithStr(parts[2], ".png")) {
                code = 404;
                return true;
            }
            std::string yStr = parts[2].substr(0, parts[2].size() - 4);
            if (!parsePositiveInt(parts[0], z) || !parsePositiveInt(parts[1], x) ||
                !parsePositiveInt(yStr, y) || z < 0 || z > 10) {
                code = 404;
                return true;
            }
            int max = 1 << z;
            if (x < 0 || x >= max || y < 0 || y >= max) {
                code = 404;
                return true;
            }
            std::string key = parts[0] + "/" + parts[1] + "/" + parts[2];
            serveResource("ne2sr/" + key, "", "", "/natural_earth/ne2sr/" + key, code, body);
            contentType = "image/png";
            return true;
        }
        code = 404;
        return true;
    }
};

MapCache::MapCache() : impl_(new Impl()) {}
MapCache::~MapCache() = default;

void MapCache::init(const std::string& webRoot, int port) {
    impl_->cacheDir_ = (fs::path(webRoot) / "cache").string();
    impl_->downloadDir_ = (fs::path(webRoot) / "assets" / "tiles").string();
    impl_->assetDir_ = (fs::path(webRoot) / "assets" / "maplibre").string();
    impl_->port_ = port;
    std::error_code ec;
    fs::create_directories(impl_->cacheDir_, ec);
    {
        std::lock_guard<std::mutex> lk(impl_->mu_);
        impl_->loadConfig();
    }
    impl_->scanCache();
    FM_LOG("MapCache: dir=%s download=%s limitMB=%llu files=%zu used=%llu",
           impl_->cacheDir_.c_str(), impl_->downloadDir_.c_str(),
           static_cast<unsigned long long>(impl_->limitBytes_ / (1024ull * 1024ull)),
           impl_->entries_.size(), static_cast<unsigned long long>(impl_->usedBytes_));
}

bool MapCache::route(const std::string& method, const std::string& path,
                     int& statusCode, std::string& contentType, std::string& body,
                     const std::string& mapHost) {
    return impl_->route(method, path, statusCode, contentType, body, mapHost);
}

std::string MapCache::userAgent() const {
    return impl_->userAgent_;
}

} // namespace flightmap
