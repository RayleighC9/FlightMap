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

#include "bridge/HttpServer.h"
#include "bridge/JsBridge.h"
#include "core/Log.h"
#include "core/Plugin.h"
#include "nav/NavDataService.h"

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")
typedef SOCKET sock_t;
#define SOCK_ERR SOCKET_ERROR
#define SOCK_INVAL INVALID_SOCKET
#define SOCK_CLOSE closesocket
static void initWinsock() { WSADATA w; WSAStartup(MAKEWORD(2,2), &w); }
static void doneWinsock() { WSACleanup(); }
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <arpa/inet.h>
typedef int sock_t;
#define SOCK_ERR (-1)
#define SOCK_INVAL (-1)
#define SOCK_CLOSE close
static void initWinsock() {}
static void doneWinsock() {}
#endif

#include <cctype>
#include <algorithm>
#include "nav/grib2/grib2.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <fstream>
#include <map>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <cstdlib>

namespace flightmap {

HttpServer::HttpServer() = default;

HttpServer::~HttpServer() {
    stop();
}

static std::string getMimeType(const std::string& path) {
    size_t q = path.find('?');
    std::string p = (q == std::string::npos) ? path : path.substr(0, q);
    auto endsWith = [&](const char* ext) {
        size_t n = std::strlen(ext);
        return p.size() >= n && p.compare(p.size() - n, n, ext) == 0;
    };
    if (endsWith(".html")) return "text/html; charset=utf-8";
    if (endsWith(".js"))   return "application/javascript";
    if (endsWith(".css"))  return "text/css";
    if (endsWith(".png"))  return "image/png";
    if (endsWith(".jpg") || endsWith(".jpeg")) return "image/jpeg";
    if (endsWith(".json")) return "application/json";
    if (endsWith(".geojson")) return "application/geo+json";
    if (endsWith(".svg"))  return "image/svg+xml";
    return "application/octet-stream";
}

static std::string jsonEscapeStr(const std::string& s) {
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

static std::string urlDecodeStr(const std::string& s) {
    std::string out;
    auto hexVal = [](char h) -> int {
        if (h >= '0' && h <= '9') return h - '0';
        if (h >= 'a' && h <= 'f') return h - 'a' + 10;
        if (h >= 'A' && h <= 'F') return h - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '+') {
            out += ' ';
        } else if (c == '%' && i + 2 < s.size()) {
            int a = hexVal(s[i + 1]);
            int b = hexVal(s[i + 2]);
            if (a >= 0 && b >= 0) {
                out += static_cast<char>((a << 4) | b);
                i += 2;
            } else {
                out += c;
            }
        } else {
            out += c;
        }
    }
    return out;
}

static std::string getQueryParam(const std::string& path, const std::string& key) {
    auto pos = path.find("?");
    if (pos == std::string::npos) return "";
    auto kpos = path.find(key + "=", pos);
    if (kpos == std::string::npos) return "";
    kpos += key.size() + 1;
    auto end = path.find("&", kpos);
    std::string raw = path.substr(kpos, end == std::string::npos ? std::string::npos : end - kpos);
    return urlDecodeStr(raw);
}

static std::string readAllFile(const std::string& path) {
    if (path.empty()) return "";
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    if (s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s = s.substr(3);
    }
    return s;
}

static std::string readTailFile(const std::string& path, size_t maxLen) {
    std::string s = readAllFile(path);
    if (s.size() > maxLen) s = s.substr(s.size() - maxLen);
    return s;
}

static void writeAllFile(const std::string& path, const std::string& content) {
    std::ofstream f(path, std::ios::binary);
    if (f.is_open()) f << content;
}

static std::string toWinPath(std::string s) {
    for (auto& c : s) if (c == '/') c = '\\';
    return s;
}

#ifdef _WIN32
struct GribWeatherInfo {
    double windDirDeg = 0.0;
    double windSpeedKt = 0.0;
    double tempC = 0.0;
    double isaDevC = 0.0;
    bool valid = false;
};

struct GribCacheData {
    bool loaded = false;
    long long mtime = 0;
    std::string stamp;
    int nx = 0, ny = 0, nlev = 0;
    double lat1 = 90.0, lon1 = 0.0, dLat = -1.0, dLon = 1.0;
    std::vector<float> levels;
    std::vector<float> u, v, t;
};

static GribCacheData g_gribCache;
static std::mutex g_gribMutex;
static std::chrono::steady_clock::time_point g_lastGribAttempt{};

static bool gribFileExists(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static long long gribFileMtime(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (((long long)d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
}

struct GribPair {
    std::string wind;
    std::string temp;
    std::string stamp;
    long long mtime = 0;
};

static bool findLatestGribPair(const std::string& dir, GribPair& out) {
    std::map<std::string, GribPair> pairs;
    std::string search = dir + "/*";
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        std::string name = fd.cFileName;
        if (name.rfind("GRIB-", 0) != 0) continue;
        size_t z = name.find("-ZULU-");
        if (z == std::string::npos) continue;
        std::string stamp = name.substr(5, z - 5);
        std::string rest = name.substr(z + 6);
        bool isWind = (rest == "wind-v2.grib");
        bool isTemp = (rest == "temp-v2.grib");
        if (!isWind && !isTemp) continue;
        GribPair& p = pairs[stamp];
        p.stamp = stamp;
        long long mt = (((long long)fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
        if (mt > p.mtime) p.mtime = mt;
        if (isWind) p.wind = dir + "/" + name;
        else p.temp = dir + "/" + name;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    bool found = false;
    for (auto& kv : pairs) {
        if (!kv.second.wind.empty() && !kv.second.temp.empty()) {
            if (!found || kv.first > out.stamp) {
                out = kv.second;
                found = true;
            }
        }
    }
    return found;
}

// Decode one X-Plane wind-v2/temp-v2 GRIB2 file with NCEPLIBS-g2c.
static bool loadGribFields(const std::string& path,
                           std::map<int, std::vector<float>>& uMap,
                           std::map<int, std::vector<float>>& vMap,
                           std::map<int, std::vector<float>>& tMap,
                           int& nx, int& ny,
                           double& lat1, double& lon1, double& dLat, double& dLon) {
    std::string bytes = readAllFile(path);
    if (bytes.size() < 32) return false;
    size_t off = 0;
    bool gotGrid = false;
    while (off + 16 <= bytes.size()) {
        size_t pos = bytes.find("GRIB", off);
        if (pos == std::string::npos || pos + 16 > bytes.size()) break;
        const unsigned char* ptr = (const unsigned char*)bytes.data() + pos;
        uint64_t total = 0;
        for (int i = 0; i < 8; i++) total = (total << 8) | ptr[8 + i];
        if (total < 16 || pos + total > bytes.size()) break;
        unsigned char* msg = (unsigned char*)bytes.data() + pos;
        gribfield* gfld = nullptr;
        int ret = g2_getfld(msg, 1, 1, 1, &gfld);
        if (ret == 0 && gfld) {
            if (gfld->igdtnum == 0 && gfld->igdtmpl && gfld->ngrdpts > 0) {
                if (!gotGrid) {
                    nx = (int)gfld->igdtmpl[7];
                    ny = (int)gfld->igdtmpl[8];
                    lat1 = gfld->igdtmpl[11] * 1e-6;
                    lon1 = gfld->igdtmpl[12] * 1e-6;
                    double lat2 = gfld->igdtmpl[14] * 1e-6;
                    double lon2 = gfld->igdtmpl[15] * 1e-6;
                    double di = gfld->igdtmpl[16] * 1e-6;
                    double dj = gfld->igdtmpl[17] * 1e-6;
                    dLat = (lat2 < lat1) ? -std::fabs(dj) : std::fabs(dj);
                    dLon = (lon2 < lon1) ? -std::fabs(di) : std::fabs(di);
                    gotGrid = true;
                }
                if (gfld->ipdtnum == 0 && gfld->ipdtmpl && gfld->fld && gfld->ndpts > 0) {
                    int cat = (int)gfld->ipdtmpl[0];
                    int num = (int)gfld->ipdtmpl[1];
                    int surf = (int)gfld->ipdtmpl[9];
                    int sf = (int)gfld->ipdtmpl[10];
                    double sv = (double)gfld->ipdtmpl[11];
                    if (surf == 100) {
                        double pPa = sv * std::pow(10.0, -sf);
                        int lev = (int)std::lround(pPa / 100.0);
                        size_t n = (size_t)gfld->ndpts;
                        if ((int)n == nx * ny) {
                            std::vector<float> vals(gfld->fld, gfld->fld + n);
                            if (cat == 2 && num == 2) uMap[lev] = std::move(vals);
                            else if (cat == 2 && num == 3) vMap[lev] = std::move(vals);
                            else if (cat == 0 && num == 0) tMap[lev] = std::move(vals);
                        }
                    }
                }
            }
        }
        if (gfld) g2_free(gfld);
        off = pos + (size_t)total;
    }
    return gotGrid;
}

static bool ensureGribLoaded(const Plugin* plugin) {
    if (!plugin) return false;
    std::string weatherDir = plugin->xplanePath() + "/Output/real weather";
    GribPair pair;
    if (!findLatestGribPair(weatherDir, pair)) return g_gribCache.loaded;
    if (g_gribCache.loaded && g_gribCache.stamp == pair.stamp && g_gribCache.mtime == pair.mtime) return true;
    int wnx = 0, wny = 0, tnx = 0, tny = 0;
    double wlat1 = 0, wlon1 = 0, wdLat = 0, wdLon = 0;
    double tlat1 = 0, tlon1 = 0, tdLat = 0, tdLon = 0;
    std::map<int, std::vector<float>> wu, wv, wt, tu, tv, tt;
    if (!loadGribFields(pair.wind, wu, wv, wt, wnx, wny, wlat1, wlon1, wdLat, wdLon)) return g_gribCache.loaded;
    if (!loadGribFields(pair.temp, tu, tv, tt, tnx, tny, tlat1, tlon1, tdLat, tdLon)) return g_gribCache.loaded;
    if (wnx != tnx || wny != tny || wnx <= 0 || wny <= 0) return g_gribCache.loaded;
    std::vector<int> levels;
    for (auto& kv : wu) {
        if (wv.count(kv.first) && tt.count(kv.first)) levels.push_back(kv.first);
    }
    std::sort(levels.begin(), levels.end());
    if (levels.empty()) return g_gribCache.loaded;
    GribCacheData c;
    c.nx = wnx;
    c.ny = wny;
    c.nlev = (int)levels.size();
    c.lat1 = wlat1;
    c.lon1 = wlon1;
    c.dLat = wdLat;
    c.dLon = wdLon;
    size_t npts = (size_t)wnx * (size_t)wny;
    c.levels.resize(levels.size());
    c.u.resize(levels.size() * npts);
    c.v.resize(levels.size() * npts);
    c.t.resize(levels.size() * npts);
    for (size_t li = 0; li < levels.size(); li++) {
        int lev = levels[li];
        c.levels[li] = (float)lev;
        std::memcpy(&c.u[li * npts], wu[lev].data(), npts * sizeof(float));
        std::memcpy(&c.v[li * npts], wv[lev].data(), npts * sizeof(float));
        std::memcpy(&c.t[li * npts], tt[lev].data(), npts * sizeof(float));
    }
    c.mtime = pair.mtime;
    c.stamp = pair.stamp;
    c.loaded = true;
    g_gribCache = std::move(c);
    return true;
}

static double isaTempCFt(double altFt) {
    if (altFt > 36089.0) return -56.5;
    return 15.0 - 1.9812 * altFt / 1000.0;
}

static double pressureHpaAtAltFt(double altFt) {
    double h = altFt * 0.3048;
    if (h <= 11000.0) {
        double T = 288.15 - 0.0065 * h;
        return 1013.25 * std::pow(T / 288.15, 5.25588);
    }
    const double p11 = 1013.25 * std::pow(216.65 / 288.15, 5.25588);
    return p11 * std::exp(-9.80665 * (h - 11000.0) / (287.05287 * 216.65));
}

static double gribSampleLevel(const std::vector<float>& arr, const GribCacheData& c,
                              int li, double lat, double lon, bool& ok) {
    ok = false;
    if (li < 0 || li >= c.nlev) return 0.0;
    size_t npts = (size_t)c.nx * (size_t)c.ny;
    double rowF = c.dLat != 0.0 ? (lat - c.lat1) / c.dLat : 0.0;
    if (rowF < 0.0) rowF = 0.0;
    if (rowF > (double)(c.ny - 1)) rowF = (double)(c.ny - 1);
    int r0 = (int)std::floor(rowF);
    int r1 = std::min(c.ny - 1, r0 + 1);
    double fr = rowF - (double)r0;
    double colF = c.dLon != 0.0 ? (lon - c.lon1) / c.dLon : 0.0;
    colF = std::fmod(colF, (double)c.nx);
    if (colF < 0.0) colF += (double)c.nx;
    int c0 = (int)std::floor(colF) % c.nx;
    int c1 = (c0 + 1) % c.nx;
    double fc = colF - std::floor(colF);
    auto at = [&](int r, int col) -> double {
        return (double)arr[(size_t)li * npts + (size_t)r * (size_t)c.nx + (size_t)col];
    };
    double v00 = at(r0, c0), v01 = at(r0, c1), v10 = at(r1, c0), v11 = at(r1, c1);
    ok = true;
    return v00 * (1.0 - fr) * (1.0 - fc) + v01 * (1.0 - fr) * fc + v10 * fr * (1.0 - fc) + v11 * fr * fc;
}

static bool queryGribWeather(const Plugin* plugin, double lat, double lon, double altFt, GribWeatherInfo& out) {
    if (!plugin || !std::isfinite(lat) || !std::isfinite(lon) || !std::isfinite(altFt)) return false;
    std::lock_guard<std::mutex> lock(g_gribMutex);
    if (!ensureGribLoaded(plugin)) return false;
    const GribCacheData& c = g_gribCache;
    if (c.nlev <= 0 || c.nx <= 0 || c.ny <= 0) return false;
    double p = pressureHpaAtAltFt(altFt);
    int i0 = 0, i1 = 0;
    double tv = 0.0;
    if (p <= c.levels.front()) {
        i0 = i1 = 0;
    } else if (p >= c.levels.back()) {
        i0 = i1 = c.nlev - 1;
    } else {
        bool bracketed = false;
        for (int i = 0; i + 1 < c.nlev; i++) {
            if (p >= c.levels[i] && p <= c.levels[i + 1]) {
                i0 = i; i1 = i + 1;
                double lp0 = std::log((double)c.levels[i]);
                double lp1 = std::log((double)c.levels[i + 1]);
                double lpp = std::log(p);
                tv = (lp1 > lp0) ? (lpp - lp0) / (lp1 - lp0) : 0.0;
                bracketed = true;
                break;
            }
        }
        if (!bracketed) { i0 = i1 = 0; tv = 0.0; }
    }
    bool ok0 = false, ok1 = false;
    double u0 = gribSampleLevel(c.u, c, i0, lat, lon, ok0);
    double v0 = gribSampleLevel(c.v, c, i0, lat, lon, ok0);
    double t0 = gribSampleLevel(c.t, c, i0, lat, lon, ok0);
    if (!ok0) return false;
    double u = u0, v = v0, T = t0;
    if (i1 != i0) {
        double u1 = gribSampleLevel(c.u, c, i1, lat, lon, ok1);
        double v1 = gribSampleLevel(c.v, c, i1, lat, lon, ok1);
        double t1 = gribSampleLevel(c.t, c, i1, lat, lon, ok1);
        if (ok1) {
            u = u0 + (u1 - u0) * tv;
            v = v0 + (v1 - v0) * tv;
            T = t0 + (t1 - t0) * tv;
        }
    }
    double dir = std::atan2(-u, -v) * 180.0 / 3.141592653589793;
    if (dir < 0.0) dir += 360.0;
    constexpr double kMpsToKt = 1.9438444924406;
    out.windDirDeg = dir;
    out.windSpeedKt = std::hypot(u, v) * kMpsToKt;
    out.tempC = T - 273.15;
    out.isaDevC = out.tempC - isaTempCFt(altFt);
    out.valid = true;
    return true;
}
#else
struct GribWeatherInfo { double windDirDeg = 0, windSpeedKt = 0, tempC = 0, isaDevC = 0; bool valid = false; };
static bool queryGribWeather(const Plugin*, double, double, double, GribWeatherInfo&) { return false; }
#endif

#ifdef _WIN32
struct BgJobInfo {
    std::string status = "running";
    int exitCode = -1;
    std::string progressFile;
    std::string cancelFile;
    std::string logFile;
};

static std::mutex g_bgMutex;
static std::map<std::string, BgJobInfo> g_bgJobs;
static std::atomic<unsigned long long> g_bgSeq{0};

static std::string getTempDirPath() {
    char buf[MAX_PATH + 1] = {};
    DWORD n = GetTempPathA(MAX_PATH, buf);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\\' || s.back() == '/')) s.pop_back();
    return s;
}

static std::string startBgJob(const std::string& batContent, const std::string& progressFile,
                              const std::string& cancelFile, const std::string& logFile) {
    unsigned long long seq = ++g_bgSeq;
    std::string id = std::to_string((unsigned long long)GetTickCount64()) + "_" + std::to_string(seq);
    std::string batPath = getTempDirPath() + "\\flightmap_job_" + id + ".bat";
    writeAllFile(batPath, batContent);

    STARTUPINFOA si;
    std::memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi;
    std::memset(&pi, 0, sizeof(pi));

    std::string cmd = "cmd.exe /c \"" + batPath + "\"";
    std::vector<char> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back('\0');
    BOOL ok = CreateProcessA(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok) return "";
    CloseHandle(pi.hThread);

    {
        std::lock_guard<std::mutex> lock(g_bgMutex);
        BgJobInfo j;
        j.progressFile = progressFile;
        j.cancelFile = cancelFile;
        j.logFile = logFile;
        g_bgJobs[id] = j;
    }
    std::thread([id, hProc = pi.hProcess, batPath]() {
        WaitForSingleObject(hProc, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(hProc, &code);
        CloseHandle(hProc);
        {
            std::lock_guard<std::mutex> lock(g_bgMutex);
            auto it = g_bgJobs.find(id);
            if (it != g_bgJobs.end()) {
                it->second.exitCode = (int)code;
                it->second.status = (code == 0) ? "done" : "error";
            }
        }
        DeleteFileA(batPath.c_str());
    }).detach();
    return id;
}
#else
static std::string startBgJob(const std::string&, const std::string&, const std::string&, const std::string&) {
    return "";
}
#endif

std::string HttpServer::loadStaticFile(const std::string& relPath) {
    // Sanitise: prevent directory traversal
    std::string safe = relPath;
    if (safe.find("..") != std::string::npos) return "";
    if (safe.empty() || safe == "/") safe = "/index.html";

    std::string fullPath = webRoot_ + safe;
    FILE* f = std::fopen(fullPath.c_str(), "rb");
    if (!f) {
        // Try without leading slash
        if (!safe.empty() && safe[0] == '/') {
            fullPath = webRoot_ + safe.substr(1);
            f = std::fopen(fullPath.c_str(), "rb");
        }
        if (!f) return "";
    }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::string content(sz, '\0');
    std::fread(&content[0], 1, sz, f);
    std::fclose(f);
    return content;
}

std::string HttpServer::buildHttpResponse(int code, const std::string& body,
                                           const std::string& contentType) {
    const char* status = "200 OK";
    if (code == 400) status = "400 Bad Request";
    else if (code == 404) status = "404 Not Found";
    else if (code == 405) status = "405 Method Not Allowed";
    else if (code == 500) status = "500 Internal Server Error";

    char header[512];
    std::snprintf(header, sizeof(header),
        "HTTP/1.1 %s\r\n"
        "Content-Type: %s\r\n"
        "Cache-Control: no-cache\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n",
        status, contentType.c_str(), body.size());
    return std::string(header) + body;
}

std::string HttpServer::handleRequest(const std::string& method,
                                       const std::string& path,
                                       const std::string& body) {
    // CORS preflight
    if (method == "OPTIONS") {
        return "HTTP/1.1 204 No Content\r\n"
               "Access-Control-Allow-Origin: *\r\n"
               "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
               "Access-Control-Allow-Headers: Content-Type\r\n"
               "Content-Length: 0\r\n\r\n";
    }

    // API: /api/ping — diagnostic health check
    if (path.find("/api/ping") == 0) {
        std::string resp = bridge_->handleRequest("{\"action\":\"getCycle\",\"params\":{}}");
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/settings — shared web UI / fuel planning parameters (stored next to plugin)
    if (path.find("/api/settings") == 0) {
        auto* plugin = Plugin::instance();
        std::string settingsFile = plugin ? (plugin->pluginPath() + "/../web_settings.json") : "";
        if (method == "POST") {
            if (settingsFile.empty() || body.empty() || body.size() > 65536 ||
                body.front() != '{' || body.back() != '}') {
                return buildHttpResponse(400, "{\"success\":false,\"error\":\"invalid settings payload\"}", "application/json");
            }
            writeAllFile(settingsFile, body);
            return buildHttpResponse(200, "{\"success\":true}", "application/json");
        }
        std::string content = settingsFile.empty() ? "" : readAllFile(settingsFile);
        if (content.empty()) content = "{}";
        return buildHttpResponse(200, content, "application/json");
    }

    // API: /api/aircraft — current aircraft position
    if (path.find("/api/aircraft") == 0) {
        auto* plugin = Plugin::instance();
        char json[384];
        std::snprintf(json, sizeof(json),
            "{\"lat\":%.6f,\"lon\":%.6f,\"heading\":%.2f,\"speed\":%.1f,\"altitude\":%.1f,\"sim_time\":%.1f,\"flight_time\":%.1f}",
            plugin ? plugin->acLat_ : 0.0,
            plugin ? plugin->acLon_ : 0.0,
            plugin ? plugin->acHeading_ : 0.0,
            plugin ? (double)plugin->acSpeed_ : 0.0,
            plugin ? (double)plugin->acAlt_ : 0.0,
            plugin ? plugin->simLocalTimeSec_ : 0.0,
            plugin ? plugin->simFlightTimeSec_ : 0.0);
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/flight_history — recorded aircraft positions as [[lat,lon,alt], ...]
    if (path.find("/api/flight_history") == 0 && method == "GET") {
        auto* plugin = Plugin::instance();
        std::string content = plugin ? readAllFile(plugin->historyFilePath()) : "";
        std::string json = "{\"success\":true,\"points\":[";
        size_t pos = 0;
        bool first = true;
        size_t count = 0;
        while (pos < content.size() && count < 50000) {
            size_t nl = content.find('\n', pos);
            std::string line = content.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
            pos = (nl == std::string::npos) ? content.size() : nl + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> fields;
            std::stringstream ls(line);
            std::string f;
            while (std::getline(ls, f, ',')) fields.push_back(f);
            if (fields.size() < 4) continue;
            double lat = std::atof(fields[1].c_str());
            double lon = std::atof(fields[2].c_str());
            double alt = std::atof(fields[3].c_str());
            if (!(lat == lat) || !(lon == lon) || !(alt == alt)) continue;
            if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) continue;
            char buf[96];
            std::snprintf(buf, sizeof(buf), "%s[%.6f,%.6f,%.1f]", first ? "" : ",", lat, lon, alt);
            json += buf;
            first = false;
            count++;
        }
        json += "]}";
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/weather?lat=..&lon=.. — wind at a location from in-game weather
    if (path.find("/api/weather") == 0 && method == "GET") {
        auto extract = [&](const std::string& key) -> std::string {
            auto pos = path.find(key + "=");
            if (pos == std::string::npos) return "";
            pos += key.size() + 1;
            auto end = path.find("&", pos);
            return path.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        };
        double lat = 0.0, lon = 0.0, altitudeFt = 0.0;
        try { std::string s = extract("lat"); if (!s.empty()) lat = std::stod(s); } catch (...) {}
        try { std::string s = extract("lon"); if (!s.empty()) lon = std::stod(s); } catch (...) {}
        try { std::string s = extract("alt"); if (!s.empty()) altitudeFt = std::stod(s); } catch (...) {}
        std::string icao = extract("icao");
        if (icao.size() > 4) icao.clear();
        for (auto& c : icao) {
            c = (char)std::toupper((unsigned char)c);
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) { icao.clear(); break; }
        }

        Plugin::WindInfo wind;
        bool usedGrib = false;
        if (altitudeFt > 0.0) {
            GribWeatherInfo gw;
            if (queryGribWeather(Plugin::instance(), lat, lon, altitudeFt, gw)) {
                wind.windDirDeg = gw.windDirDeg;
                wind.windSpeedKt = gw.windSpeedKt;
                wind.tempC = gw.tempC;
                wind.isaDevC = gw.isaDevC;
                wind.valid = gw.valid;
                usedGrib = true;
            }
        }
        if (!usedGrib) {
            if (auto* plugin = Plugin::instance()) {
                wind = plugin->getWeatherAt(lat, lon, icao, altitudeFt);
            }
        }
        char json[384];
        std::snprintf(json, sizeof(json),
            "{\"success\":true,\"valid\":%s,\"wind_dir\":%.2f,\"wind_speed_kt\":%.2f,\"temp_c\":%.2f,\"isa_dev_c\":%.2f}",
            wind.valid ? "true" : "false", wind.windDirDeg, wind.windSpeedKt,
            wind.tempC, wind.isaDevC);
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/fms_list — list .fms files in X-Plane Output/FMS plans
    if (path.find("/api/fms_list") == 0 && method == "GET") {
        auto& nav = NavDataService::instance();
        auto files = nav.listFmsFiles();
        std::string json = "{\"success\":true,\"files\":[";
        for (size_t i = 0; i < files.size(); ++i) {
            if (i) json += ",";
            json += "\"" + jsonEscapeStr(files[i]) + "\"";
        }
        json += "]}";
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/fms_read?file=<name>
    if (path.find("/api/fms_read") == 0 && method == "GET") {
        auto pos = path.find("file=");
        std::string name;
        if (pos != std::string::npos) {
            pos += 5;
            auto end = path.find("&", pos);
            name = urlDecodeStr(path.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        }
        auto& nav = NavDataService::instance();
        std::string content;
        if (name.empty() || !nav.readFmsFile(name, content)) {
            return buildHttpResponse(404, "{\"success\":false,\"error\":\"FMS file not found\"}", "application/json");
        }
        std::string json = "{\"success\":true,\"name\":\"" + jsonEscapeStr(name) +
                           "\",\"content\":\"" + jsonEscapeStr(content) + "\"}";
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/debug/airport/<icao> — raw CIFP data dump
    if (path.find("/api/debug/airport/") == 0 && method == "GET") {
        std::string icao = path.substr(19);
        std::string req = "{\"action\":\"getAirport\",\"params\":{\"icao\":\"" + icao + "\"}}";
        std::string resp = bridge_->handleRequest(req);
        // Pretty-print for debugging
        return buildHttpResponse(200, resp, "application/json; charset=utf-8");
    }

    // API: /api/airport/<icao>
    if (path.find("/api/airport/") == 0 && method == "GET") {
        std::string icao = path.substr(13);
        if (icao.empty() || icao.size() > 4) {
            return buildHttpResponse(400, "{\"error\":\"bad ICAO\"}", "application/json");
        }
        std::string req = "{\"action\":\"getAirport\",\"params\":{\"icao\":\"" + icao + "\"}}";
        std::string resp = bridge_->handleRequest(req);
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/route
    if (path.find("/api/route") == 0 && method == "GET") {
        // Extract query params from path ("/api/route?dep=...&arr=...")
        auto extract = [&](const std::string& key) -> std::string {
            auto pos = path.find(key + "=");
            if (pos == std::string::npos) return "";
            pos += key.size() + 1;
            auto end = path.find("&", pos);
            return path.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        };

        std::string json = "{";
        json += "\"dep\":\"" + extract("dep") + "\",";
        json += "\"arr\":\"" + extract("arr") + "\",";
        json += "\"sid\":\"" + extract("sid") + "\",";
        json += "\"star\":\"" + extract("star") + "\",";
        json += "\"rwy_dep\":\"" + extract("rwy_dep") + "\",";
        json += "\"route_type\":\"" + extract("route_type") + "\",";
        json += "\"rwy_arr\":\"" + extract("rwy_arr") + "\",";
        std::string app = extract("app");
        if (!app.empty()) json += "\"app\":\"" + app + "\",";
        std::string appTrans = extract("app_trans");
        if (!appTrans.empty()) json += "\"app_trans\":\"" + appTrans + "\",";
        json += "\"_\":0}";

        std::string req = "{\"action\":\"findRoute\",\"params\":" + json + "}";
        std::string resp = bridge_->handleRequest(req);
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/export_fms
    if (path.find("/api/export_fms") == 0 && method == "POST") {
        // Parse JSON body to extract params
        std::string req = "{\"action\":\"exportFms\",\"params\":" + body + "}";
        std::string resp = bridge_->handleRequest(req);
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/tile_download?continent=asia&zoom=13
    if (path.find("/api/tile_download") == 0 && method == "GET") {
#ifdef _WIN32
        int zoom = std::atoi(getQueryParam(path, "zoom").c_str());
        if (zoom < 1) zoom = 13;
        if (zoom > 13) zoom = 13;
        double lonMin = 0, latMin = 0, lonMax = 0, latMax = 0;
        std::string sLonMin = getQueryParam(path, "lonMin");
        std::string sLatMin = getQueryParam(path, "latMin");
        std::string sLonMax = getQueryParam(path, "lonMax");
        std::string sLatMax = getQueryParam(path, "latMax");
        if (!sLonMin.empty() && !sLatMin.empty() && !sLonMax.empty() && !sLatMax.empty()) {
            lonMin = std::atof(sLonMin.c_str());
            latMin = std::atof(sLatMin.c_str());
            lonMax = std::atof(sLonMax.c_str());
            latMax = std::atof(sLatMax.c_str());
        } else {
            std::string continent = getQueryParam(path, "continent");
            struct Box { double lonMin, latMin, lonMax, latMax; };
            std::map<std::string, Box> boxes = {
                {"asia", {25, -10, 180, 75}},
                {"europe", {-25, 34, 60, 72}},
                {"northAmerica", {-170, 7, -50, 75}},
                {"southAmerica", {-82, -56, -34, 13}},
                {"africa", {-20, -35, 55, 38}},
                {"oceania", {110, -50, 180, 0}}
            };
            auto bit = boxes.find(continent);
            if (bit == boxes.end()) {
                return buildHttpResponse(400, "{\"success\":false,\"error\":\"unknown continent or missing bbox\"}", "application/json");
            }
            lonMin = bit->second.lonMin; latMin = bit->second.latMin;
            lonMax = bit->second.lonMax; latMax = bit->second.latMax;
        }
        if (lonMin >= lonMax || latMin >= latMax ||
            lonMin < -180 || lonMax > 180 || latMin < -90 || latMax > 90) {
            return buildHttpResponse(400, "{\"success\":false,\"error\":\"invalid bbox\"}", "application/json");
        }
        auto* plugin = Plugin::instance();
        std::string pluginDir = plugin ? plugin->pluginPath() : ".";
        std::string toolsWin = toWinPath(pluginDir + "/../tools");
        std::string psScript = toolsWin + "\\download_tiles.ps1";
        if (GetFileAttributesA(psScript.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"tools/download_tiles.ps1 not found\"}", "application/json");
        }
        std::string tag = std::to_string((unsigned long long)GetTickCount64()) + "_" + std::to_string(++g_bgSeq);
        std::string progressFile = getTempDirPath() + "\\fm_tile_" + tag + ".json";
        std::string cancelFile = getTempDirPath() + "\\fm_tile_" + tag + ".cancel";
        std::string logFile = getTempDirPath() + "\\fm_tile_" + tag + ".log";
        DeleteFileA(progressFile.c_str());
        DeleteFileA(cancelFile.c_str());
        DeleteFileA(logFile.c_str());
        std::ostringstream bat;
        bat << "@echo off\r\n";
        bat << "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" << psScript << "\""
            << " -LonMin " << lonMin
            << " -LatMin " << latMin
            << " -LonMax " << lonMax
            << " -LatMax " << latMax
            << " -MinZoom 0 -MaxZoom " << zoom
            << " -ProgressFile \"" << progressFile << "\""
            << " -CancelFile \"" << cancelFile << "\" > \"" << logFile << "\" 2>&1\r\n";
        std::string id = startBgJob(bat.str(), progressFile, cancelFile, logFile);
        if (id.empty()) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"failed to start downloader\"}", "application/json");
        }
        return buildHttpResponse(200, "{\"success\":true,\"id\":\"" + jsonEscapeStr(id) + "\"}", "application/json");
#else
        return buildHttpResponse(500, "{\"success\":false,\"error\":\"not supported\"}", "application/json");
#endif
    }

    // API: /api/generate_airport_geojson
    if (path.find("/api/generate_airport_geojson") == 0 && method == "POST") {
#ifdef _WIN32
        auto* plugin = Plugin::instance();
        if (!plugin) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"plugin not available\"}", "application/json");
        }
        std::string toolsWin = toWinPath(plugin->pluginPath() + "/../tools");
        std::string genScript = toolsWin + "\\generate_aviation_geojson.js";
        std::string tileScript = toolsWin + "\\tile_geojson.js";
        std::string aptPath = toWinPath(plugin->xplanePath() + "/Global Scenery/Global Airports/Earth nav data/apt.dat");
        if (GetFileAttributesA(genScript.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"tools/generate_aviation_geojson.js not found\"}", "application/json");
        }
        std::string tag = std::to_string((unsigned long long)GetTickCount64()) + "_" + std::to_string(++g_bgSeq);
        std::string logFile = getTempDirPath() + "\\fm_gen_" + tag + ".log";
        std::string progressFile = getTempDirPath() + "\\fm_gen_" + tag + ".json";
        DeleteFileA(logFile.c_str());
        DeleteFileA(progressFile.c_str());
        std::ostringstream bat;
        bat << "@echo off\r\n";
        bat << "set FM_PROGRESS_FILE=" << progressFile << "\r\n";
        bat << "cd /d \"" << toolsWin << "\"\r\n";
        bat << "node generate_aviation_geojson.js \"" << aptPath << "\" > \"" << logFile << "\" 2>&1\r\n";
        bat << "if errorlevel 1 exit /b 1\r\n";
        bat << "node --max-old-space-size=4096 tile_geojson.js >> \"" << logFile << "\" 2>&1\r\n";
        std::string id = startBgJob(bat.str(), progressFile, "", logFile);
        if (id.empty()) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"failed to start generator\"}", "application/json");
        }
        return buildHttpResponse(200, "{\"success\":true,\"id\":\"" + jsonEscapeStr(id) + "\"}", "application/json");
#else
        return buildHttpResponse(500, "{\"success\":false,\"error\":\"not supported\"}", "application/json");
#endif
    }

    // API: /api/job_status?id=...
    if (path.find("/api/job_status") == 0 && method == "GET") {
#ifdef _WIN32
        std::string id = getQueryParam(path, "id");
        std::string status = "unknown";
        int exitCode = -1;
        std::string progressFile, logFile;
        {
            std::lock_guard<std::mutex> lock(g_bgMutex);
            auto it = g_bgJobs.find(id);
            if (it == g_bgJobs.end()) {
                return buildHttpResponse(404, "{\"success\":false,\"error\":\"job not found\"}", "application/json");
            }
            status = it->second.status;
            exitCode = it->second.exitCode;
            progressFile = it->second.progressFile;
            logFile = it->second.logFile;
        }
        std::string prog = readAllFile(progressFile);
        std::string progJson = "null";
        if (prog.size() >= 2 && prog.front() == '{' && prog.back() == '}') progJson = prog;
        std::string log = readTailFile(logFile, 600);
        std::string json = "{\"success\":true,\"status\":\"" + status + "\",\"exitCode\":" +
            std::to_string(exitCode) + ",\"progress\":" + progJson +
            ",\"log\":\"" + jsonEscapeStr(log) + "\"}";
        return buildHttpResponse(200, json, "application/json");
#else
        return buildHttpResponse(500, "{\"success\":false,\"error\":\"not supported\"}", "application/json");
#endif
    }

    // API: /api/job_cancel?id=...
    if (path.find("/api/job_cancel") == 0 && method == "GET") {
#ifdef _WIN32
        std::string id = getQueryParam(path, "id");
        std::string cancelFile;
        {
            std::lock_guard<std::mutex> lock(g_bgMutex);
            auto it = g_bgJobs.find(id);
            if (it == g_bgJobs.end()) {
                return buildHttpResponse(404, "{\"success\":false,\"error\":\"job not found\"}", "application/json");
            }
            cancelFile = it->second.cancelFile;
        }
        if (!cancelFile.empty()) writeAllFile(cancelFile, "1");
        return buildHttpResponse(200, "{\"success\":true}", "application/json");
#else
        return buildHttpResponse(500, "{\"success\":false,\"error\":\"not supported\"}", "application/json");
#endif
    }

    // API: /api/set_port?port=15000
    if (path.find("/api/set_port") == 0 && method == "GET") {
        int newPort = std::atoi(getQueryParam(path, "port").c_str());
        if (newPort < 1024 || newPort > 65535) {
            return buildHttpResponse(400, "{\"success\":false,\"error\":\"invalid port (1024-65535)\"}", "application/json");
        }
        auto* plugin = Plugin::instance();
        if (!plugin) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"plugin not available\"}", "application/json");
        }
        if (!plugin->saveHttpPort(newPort)) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"failed to save port\"}", "application/json");
        }
        std::thread([]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            auto* p = Plugin::instance();
            if (p) p->restartHttpServer();
        }).detach();
        return buildHttpResponse(200, "{\"success\":true,\"port\":" + std::to_string(newPort) + "}", "application/json");
    }

    // Static file serving
    std::string filePath = path;
    if (filePath == "/" || filePath.empty()) filePath = "/index.html";
    std::string content = loadStaticFile(filePath);
    if (content.empty()) {
        return buildHttpResponse(404, "404 Not Found", "text/plain");
    }
    std::string mime = getMimeType(filePath);
    // ArcGIS "png" tile URLs actually return JPEG data; sniff the magic bytes.
    if (content.size() >= 2 &&
        static_cast<unsigned char>(content[0]) == 0xFF &&
        static_cast<unsigned char>(content[1]) == 0xD8) {
        mime = "image/jpeg";
    }
    return buildHttpResponse(200, content, mime);
}

void HttpServer::runLoop() {
    sock_t server = socket(AF_INET, SOCK_STREAM, 0);
    if (server == SOCK_INVAL) {
        FM_LOG("HTTP: socket() failed");
        running_ = false;
        return;
    }

    int opt = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

    // Bind to localhost only
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("0.0.0.0");
    addr.sin_port = htons(static_cast<u_short>(port_));

    if (bind(server, (sockaddr*)&addr, sizeof(addr)) == SOCK_ERR) {
        FM_LOG("HTTP: bind failed on port %d", port_);
        SOCK_CLOSE(server);
        running_ = false;
        {
            std::lock_guard<std::mutex> lock(startMutex_);
            bindFailed_ = true;
        }
        startCv_.notify_one();
        return;
    }

    listen(server, 32);
    FM_LOG("HTTP: server started on http://0.0.0.0:%d", port_);
    {
        std::lock_guard<std::mutex> lock(startMutex_);
        ready_ = true;
    }
    startCv_.notify_one();

    // Set short timeout for accept so we can check running_ flag
    while (running_) {
        timeval tv = {1, 0}; // 1 second timeout
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(server, &fds);
        int sel = select(0, &fds, nullptr, nullptr, &tv);
        if (sel <= 0) continue;

        sock_t client = accept(server, nullptr, nullptr);
        if (client == SOCK_INVAL) continue;

        char buf[8192];
        int rcvd = recv(client, buf, sizeof(buf) - 1, 0);
        if (rcvd > 0) {
            buf[rcvd] = '\0';
            std::string request(buf, rcvd);

            // Parse method and path
            std::istringstream ss(request);
            std::string method, path;
            ss >> method >> path;

            // Find body and Content-Length
            std::string body;
            auto bodyPos = request.find("\r\n\r\n");
            if (bodyPos != std::string::npos) {
                body = request.substr(bodyPos + 4);
                // Parse Content-Length (case-insensitive) to check if more data needed
                int expectedLen = -1;
                auto clPos = request.find("ength:");  // "Content-Length:" or "content-length:"
                if (clPos != std::string::npos) {
                    auto valStart = request.find(':', clPos) + 1;
                    while (valStart < request.size() && request[valStart] == ' ') valStart++;
                    expectedLen = std::stoi(request.substr(valStart));
                }
                // If body is incomplete, read remaining bytes
                while (expectedLen > 0 && static_cast<int>(body.size()) < expectedLen) {
                    int remaining = expectedLen - static_cast<int>(body.size());
                    int more = recv(client, buf, std::min(remaining, (int)sizeof(buf) - 1), 0);
                    if (more <= 0) break;
                    body.append(buf, more);
                }
                // Trim trailing whitespace
                while (!body.empty() && (body.back() == '\0' || body.back() == ' ' || body.back() == '\n' || body.back() == '\r'))
                    body.pop_back();
            }

            FM_LOG("HTTP: %s %s body=%zu", method.c_str(), path.c_str(), body.size());
            std::string response = handleRequest(method, path, body);
            int total = static_cast<int>(response.size());
            int sentTotal = 0;
            while (sentTotal < total) {
                int sent = send(client, response.c_str() + sentTotal, total - sentTotal, 0);
                if (sent <= 0) break;
                sentTotal += sent;
            }
            FM_LOG("HTTP: -> sent=%d/%d", sentTotal, total);
        }
        // Graceful shutdown: ensure all data is flushed before closing
#ifdef _WIN32
        shutdown(client, SD_SEND);
#else
        shutdown(client, SHUT_WR);
#endif
        SOCK_CLOSE(client);
    }

    SOCK_CLOSE(server);
    FM_LOG("HTTP: server stopped");
}

bool HttpServer::start(int port, const std::string& webRoot, JsBridge* bridge) {
    if (running_) return false;
    port_ = port;
    webRoot_ = webRoot;
    bridge_ = bridge;
    ready_ = false;
    bindFailed_ = false;
    running_ = true;

    initWinsock();
    thread_ = std::thread(&HttpServer::runLoop, this);

    // Wait for server to bind and start listening
    std::unique_lock<std::mutex> lock(startMutex_);
    startCv_.wait(lock, [this]{ return ready_ || bindFailed_; });
    return !bindFailed_;
}

void HttpServer::stop() {
    running_ = false;
    if (thread_.joinable()) {
        thread_.join();
    }
    doneWinsock();
}

} // namespace flightmap
