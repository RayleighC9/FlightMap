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
#include "performance/Takeoff.h"
#include "bridge/JsBridge.h"
#include "bridge/MapCache.h"
#include "bridge/FlightMapBriefXmlToJson.h"
#include "bridge/BriefingPdf.h"
#include "bridge/BriefingStore.h"
#include "core/Log.h"
#include "core/Plugin.h"
#include "nav/NavDataService.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include "bridge/ChartFields.h"
#pragma comment(lib, "winhttp.lib")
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
#include <charconv>
#include <algorithm>
#include "nav/grib2/grib2.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <fstream>
#include <filesystem>
#include <map>
#include <deque>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <cstdlib>

namespace flightmap {

struct HttpConnTask {
    sock_t sock;
    std::string method;
    std::string path;
    std::string body;
};

// Resolve the server interface of this connection. LAN and loopback clients
// share the raw cache, but each needs its own absolute MapLibre resource URLs.
static std::string mapResourceHost(sock_t client, const std::string& path) {
    if (path.rfind("/mapcache/style/", 0) != 0 && path.rfind("/mapcache/planet", 0) != 0)
        return {};
    sockaddr_in addr{};
#ifdef _WIN32
    int size = sizeof(addr);
#else
    socklen_t size = sizeof(addr);
#endif
    char ip[INET_ADDRSTRLEN]{};
    if (getsockname(client, reinterpret_cast<sockaddr*>(&addr), &size) == 0 &&
        inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip))) return ip;
    return {};
}

struct HttpWorkerPool {
    std::deque<HttpConnTask> queue;
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
    std::vector<std::thread> workers;
    std::function<void(HttpConnTask&&)> handler;

    void start(int count, std::function<void(HttpConnTask&&)> h) {
        handler = std::move(h);
        for (int i = 0; i < count; ++i) {
            workers.emplace_back([this]() {
                for (;;) {
                    HttpConnTask task;
                    {
                        std::unique_lock<std::mutex> lk(mu);
                        cv.wait(lk, [this]() { return stop || !queue.empty(); });
                        if (queue.empty()) return;
                        task = std::move(queue.front());
                        queue.pop_front();
                    }
                    handler(std::move(task));
                }
            });
        }
    }

    void enqueue(HttpConnTask&& task) {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (stop) {
                SOCK_CLOSE(task.sock);
                return;
            }
            queue.push_back(std::move(task));
        }
        cv.notify_one();
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lk(mu);
            if (stop) return;
            stop = true;
        }
        cv.notify_all();
        for (auto& th : workers) {
            if (th.joinable()) th.join();
        }
        workers.clear();
        std::lock_guard<std::mutex> lk(mu);
        for (auto& t : queue) SOCK_CLOSE(t.sock);
        queue.clear();
    }
};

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
    bool inGrid = false;
    std::string stamp;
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
        if (total < 20 || total > bytes.size()-pos || ptr[7]!=2 ||
            std::memcmp(ptr+total-4,"7777",4)!=0) break;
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
        if (ret==0 && gfld) g2_free(gfld);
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

static bool sampleGribWeather(const GribCacheData& c, double lat, double lon, double altFt, GribWeatherInfo& out) {
    if (c.nlev <= 0 || c.nx <= 0 || c.ny <= 0) return false;
    double p = pressureHpaAtAltFt(altFt);
    out.inGrid = p >= c.levels.front() && p <= c.levels.back();
    out.stamp = c.stamp;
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

static bool queryGribWeather(const Plugin* plugin, double lat, double lon, double altFt, GribWeatherInfo& out) {
    if (!plugin || !std::isfinite(lat) || !std::isfinite(lon) || !std::isfinite(altFt)) return false;
    std::lock_guard<std::mutex> lock(g_gribMutex);
    return ensureGribLoaded(plugin) && sampleGribWeather(g_gribCache,lat,lon,altFt,out);
}

// The route editor sends unique (latitude, longitude, altitude in feet)
// triples. Use a single GRIB snapshot for all points of a comparison.
static std::string routeWeather(const Plugin* plugin, const std::string& body) {
    if (!plugin || body.empty() || body.size() > 512 * 1024) return {};
    std::istringstream input(body);
    input.imbue(std::locale::classic());
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(9);
    std::lock_guard<std::mutex> lock(g_gribMutex);
    if (!ensureGribLoaded(plugin)) return "{}";
    const auto& stamp = g_gribCache.stamp;
    if (stamp.empty() || stamp.find_first_not_of("0123456789-.") != std::string::npos) return "{}";
    out << "{\"stamp\":\"" << stamp << "\",\"rows\":[";
    double lat, lon, ft;
    int count = 0;
    while (input >> lat) {
        if (!(input >> lon >> ft) || !(std::abs(lat) <= 90 && std::abs(lon) <= 180 &&
            ft >= -2000 && ft <= 65000) || count >= 12000) return {};
        if (count++) out << ',';
        GribWeatherInfo w;
        if (sampleGribWeather(g_gribCache, lat, lon, ft, w) && w.valid &&
            std::isfinite(w.windDirDeg) && w.windSpeedKt < 500 && w.tempC > -150 && w.tempC < 80) {
            out << '[' << w.windDirDeg << ',' << w.windSpeedKt << ',' << w.tempC
                << ',' << w.isaDevC << ',' << (w.inGrid ? 1 : 0) << ']';
        } else out << "null";
    }
    if (!input.eof() || !count) return {};
    out << "]}";
    return out.str();
}

// One batch per OFP. W = wind grid, P = profile, H = hazard grid.
// First line: reference cruise altitude then three UAD altitudes, all in feet.
static std::string chartWeather(const Plugin* plugin,const std::string& body) {
    if (!plugin || body.size()>512*1024) return {};
    std::istringstream input(body);
    int cruise,levels[3];
    if (!(input>>cruise>>levels[0]>>levels[1]>>levels[2]) || cruise<=0 || cruise>65000 ||
        levels[0]<1000 || levels[2]>60000 || levels[0]>=levels[1] || levels[1]>=levels[2]) return {};
    struct Point {double lat,lon;};
    std::vector<Point> winds,profile,hazards;
    char type;
    Point p;
    while (input>>type) {
        if (!(input>>p.lat>>p.lon) || !(std::abs(p.lat)<=90 && std::abs(p.lon)<=180)) return {};
        if (type=='W' && winds.size()<512) winds.push_back(p);
        else if (type=='P' && profile.size()<512) profile.push_back(p);
        else if (type=='H' && hazards.size()<16000) hazards.push_back(p);
        else return {};
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    std::string stamp;
    auto number=[&](double v){if (std::isfinite(v)) out<<v; else out<<"null";};
    {
        std::lock_guard<std::mutex> lock(g_gribMutex);
        if (!ensureGribLoaded(plugin)) return "{}";
        stamp=g_gribCache.stamp;
        if (stamp.empty() || stamp.find_first_not_of("0123456789-.")!=std::string::npos) return "{}";
        auto wind=[&](Point loc,int feet) {
            GribWeatherInfo w;
            if (sampleGribWeather(g_gribCache,loc.lat,loc.lon,feet,w) && w.inGrid &&
                w.windSpeedKt<500 && w.tempC>-150 && w.tempC<80 && std::isfinite(w.windDirDeg)) {
                out<<'['<<std::lround(w.windDirDeg)%360<<','<<std::lround(w.windSpeedKt)<<','<<std::lround(w.tempC)<<']';
            } else out<<"null";
        };
        out<<"{\"stamp\":\""<<stamp<<"\",\"wind\":[";
        for (size_t i=0;i<winds.size();++i) {
            out<<(i?",[":"[");
            for (int ft:levels) {wind(winds[i],ft); out<<',';}
            // Upper-air levels for the estimated high-wind axis.
            for (int ft:{24000,30000,34000,39000,45000}) {wind(winds[i],ft); if(ft!=45000) out<<',';}
            out<<']';
        }
        out<<"],\"profile\":[";
        for (size_t i=0;i<profile.size();++i) {
            out<<(i?",[":"[");
            for (int ft=5000;ft<=50000;ft+=5000) {if(ft!=5000) out<<','; wind(profile[i],ft);}
            out<<']';
        }
        out<<']';
    }

    // Separate lock: decoding extra fields must not hold up flight-planning wind queries.
    static std::mutex fieldMutex;
    std::lock_guard<std::mutex> guard(fieldMutex);
    struct Cached {std::string file; long long mtime=0; int altitude=0; charts::Field grid;};
    static std::map<std::string,Cached> cache;
    const auto prefix=plugin->xplanePath()+"/Output/real weather/GRIB-"+stamp+"-ZULU-";
    auto field=[&](std::string name,int cat,int param,int surface,int ft=0)->const charts::Field& {
        auto& item=cache[name];
        auto path=prefix+name+".grib";
        auto mt=gribFileMtime(path);
        if (item.file!=path || item.mtime!=mt || item.altitude!=ft || (mt && item.grid.data.empty())) {
            auto grid=mt ? charts::loadField(path,cat,param,surface,ft?pressureHpaAtAltFt(ft):0) : charts::Field{};
            item={path,mt,ft,std::move(grid)};
        }
        return item.grid;
    };
    auto& ground=field("srfc",3,5,1);
    auto& trop=field("trop-v2",3,5,7);
    auto& edr=field("turb-v2",19,30,100,cruise);
    auto& cover=field("cbcv-v2",6,25,10);
    auto& base=field("cbbs-v2",3,3,11);
    auto& top=field("cbtp-v2",3,3,12);
    out<<",\"turbHpa\":"<<edr.pressure<<",\"cbAvailable\":"<<(!cover.data.empty()?"true":"false")<<",\"heights\":[";
    for (size_t i=0;i<profile.size();++i) {
        p=profile[i];
        out<<(i?",[":"[");
        number(std::round(ground.at(p.lat,p.lon,true)/.3048));
        out<<',';
        number(std::round(trop.at(p.lat,p.lon,true)/.3048));
        out<<']';
    }
    out<<"],\"hazards\":[";
    for (size_t i=0;i<hazards.size();++i) {
        p=hazards[i];
        out<<(i?",[":"[");
        double t=edr.at(p.lat,p.lon), c=cover.at(p.lat,p.lon);
        number(t>=0 && t<5?t:NAN);
        if (c>0 && c<=1) {
            out<<','; number(c);
            double lo=base.at(p.lat,p.lon), hi=top.at(p.lat,p.lon);
            if (lo>=0 && hi>lo && hi<25000) out<<','<<std::lround(lo/.3048)<<','<<std::lround(hi/.3048);
        }
        out<<']';
    }
    out<<"]}";
    return out.str();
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
#ifdef _WIN32
    // Do not serve any DLLs left by older installations.
    const auto end = safe.find_last_not_of(" .");
    if (end != std::string::npos && end >= 3 && _strnicmp(safe.c_str()+end-3,".dll",4)==0) return "";
#endif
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
    else if (code == 409) status = "409 Conflict";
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

static std::string downloadWeather(std::string ids) {
#ifdef _WIN32
    struct Handle {
        HINTERNET h;
        ~Handle() { if (h) WinHttpCloseHandle(h); }
    };
    Handle session{WinHttpOpen(L"FlightMap-XPlane/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                               nullptr, nullptr, 0)};
    if (!session.h || !WinHttpSetTimeouts(session.h, 3000, 3000, 3000, 5000)) return {};
    Handle host{WinHttpConnect(session.h,L"aviationweather.gov",INTERNET_DEFAULT_HTTPS_PORT,0)};
    if (!host.h) return {};
    std::wstring path = ids.empty() ? L"/api/data/isigmet?format=json" : L"/api/data/taf?ids=" + std::wstring(ids.begin(),ids.end()) + L"&format=json";
    Handle req{WinHttpOpenRequest(host.h,L"GET",path.c_str(),nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE)};
    if (!req.h || !WinHttpSendRequest(req.h,nullptr,0,nullptr,0,0,0) ||
        !WinHttpReceiveResponse(req.h,nullptr)) return {};
    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr,&status,&size,nullptr)) return {};
    if (status == 204) return "[]";
    if (status != 200) return {};
    std::string data;
    char buf[8192];
    DWORD n;
    while (data.size() < 4*1024*1024 && WinHttpReadData(req.h,buf,sizeof(buf),&n)) {
        if (!n) return data;
        data.append(buf,n);
    }
#endif
    return {};
}

std::string HttpServer::handleRequest(const std::string& method,
                                       const std::string& path,
                                       const std::string& body,
                                       const std::string& mapHost) {
    // Keep old bookmarks, cached web clients and previously exported XPN links working.
    if (path.find("/api/simbrief/") == 0 || path.find("/api/simbrief_intercept") == 0)
        return handleRequest(method, "/api/rayleighbrief" + path.substr(sizeof("/api/simbrief") - 1), body);
    if (path.find("/api/export_simbrief") == 0)
        return handleRequest(method, "/api/export_rayleighbrief" + path.substr(sizeof("/api/export_simbrief") - 1), body);

    // CORS preflight
    if (method == "OPTIONS") {
        return "HTTP/1.1 204 No Content\r\n"
               "Access-Control-Allow-Origin: *\r\n"
               "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
               "Access-Control-Allow-Headers: Content-Type\r\n"
               "Content-Length: 0\r\n\r\n";
    }

    if (path.rfind("/api/takeoff/", 0) == 0 || path.rfind("/api/landing/", 0) == 0) {
        if (method != "POST" || body.size() > 8192)
            return buildHttpResponse(400, R"({"error":"Invalid performance request"})", "application/json");
        takeoff::Fields fields;
        std::istringstream form(body);
        std::string pair;
        while (std::getline(form, pair, '&')) {
            const auto eq = pair.find('=');
            if (eq != std::string::npos)
                fields[urlDecodeStr(pair.substr(0,eq))] = urlDecodeStr(pair.substr(eq+1));
        }
        const auto json = takeoff::request(webRoot_, path.substr(path.rfind("/api/landing/",0)==0
            ? sizeof("/api/")-1 : sizeof("/api/takeoff/")-1), fields);
        return buildHttpResponse(200, json, "application/json");
    }

    // OpenFreeMap proxy/cache routes (handled on worker threads)
    if (mapCache_) {
        int mcCode = 200;
        std::string mcType, mcBody;
        if (mapCache_->route(method, path, mcCode, mcType, mcBody, mapHost)) {
            return buildHttpResponse(mcCode, mcBody, mcType);
        }
    }

    if (path.find("/api/taf?") == 0 && method == "GET") {
        const auto ids = getQueryParam(path,"ids");
        // One batch for up to ten nearby airports during alternate selection.
        if (ids.empty() || ids.size()>49 || (ids.size()+1)%5!=0)
            return buildHttpResponse(400,"{}","application/json");
        for (size_t i=0;i<ids.size();++i)
            if (i%5==4 ? ids[i]!=',' : !(ids[i]>='A' && ids[i]<='Z'))
                return buildHttpResponse(400,"{}","application/json");
        using namespace std::chrono;
        const auto now = steady_clock::now();
        if (tafJob_.valid() && tafJob_.wait_for(seconds(0)) == std::future_status::ready)
            tafResult_ = tafJob_.get();
        if (!tafJob_.valid() && (tafIds_.empty() || now-tafStarted_ >=
            (ids==tafIds_ && !tafResult_.empty() ? seconds(600) : seconds(2)))) {
            tafIds_=ids;
            tafStarted_=now;
            tafResult_.clear();
            tafJob_=std::async(std::launch::async,downloadWeather,ids);
        }
        if (tafJob_.valid() || ids!=tafIds_)
            return buildHttpResponse(200,R"({"pending":true})","application/json");
        return tafResult_.empty() ? buildHttpResponse(500,"{}","application/json")
                                  : buildHttpResponse(200,tafResult_,"application/json");
    }

    if (path == "/api/sigmets" && method == "GET") {
        using namespace std::chrono;
        const auto now = steady_clock::now();
        if (sigJob_.valid() && sigJob_.wait_for(seconds(0)) == std::future_status::ready) {
            sigResult_ = sigJob_.get();
            sigNext_ = now + seconds(sigResult_.empty() ? 60 : 300);
        }
        if (!sigJob_.valid() && now >= sigNext_)
            sigJob_ = std::async(std::launch::async, downloadWeather, std::string{});
        if (sigJob_.valid()) return buildHttpResponse(200,R"({"pending":true})","application/json");
        return sigResult_.empty() ? buildHttpResponse(500,"{}","application/json")
                                  : buildHttpResponse(200,sigResult_,"application/json");
    }

    if ((path == "/api/briefing/weather" || path == "/api/route/weather") && method == "POST") {
#ifdef _WIN32
        auto json = path == "/api/route/weather" ? routeWeather(Plugin::instance(), body)
                                                  : chartWeather(Plugin::instance(), body);
        return buildHttpResponse(json.empty()?400:200,json.empty()?"{}":json,"application/json");
#else
        return buildHttpResponse(200,"{}","application/json");
#endif
    }

    if (path == "/api/briefing/route" && method == "POST") {
        const auto& db=NavDataService::instance().briefing();
        std::istringstream input(body);
        BriefingData::Point prev{},p{};
        std::string id;
        int type,count=0;
        std::ostringstream out;
        out << '[';
        while (input >> p.lat >> p.lon >> type >> id) {
            if (++count>1024 || std::abs(p.lat)>90 || std::abs(p.lon)>180 || id.size()>64)
                return buildHttpResponse(400,"[]","application/json");
            if (count>1) out << ',';
            auto leg=db.leg(count==1?p:prev,p);
            prev=p;
            out << "{\"mora\":" << leg.mora;
            if (leg.zone) out << ",\"fir\":\"" << jsonEscapeStr(leg.zone->code) << "\"";
            if (const auto* fix=db.lookup(id,p,type)) {
                out << ",\"region\":\"" << jsonEscapeStr(fix->region) << "\"";
                if (fix->frequency) out << ",\"frequency\":" << fix->frequency;
            }
            out << ",\"entries\":[";
            bool comma=false;
            for (const auto& entry:leg.entries) {
                if (comma) out << ',';
                comma=true;
                out << "{\"code\":\"" << jsonEscapeStr(entry.zone->code)
                    << "\",\"name\":\"" << jsonEscapeStr(entry.zone->name)
                    << "\",\"lat\":" << std::to_string(entry.p.lat)
                    << ",\"lon\":" << std::to_string(entry.p.lon)
                    << ",\"fraction\":" << entry.fraction << '}';
            }
            out << "]}";
        }
        out << ']';
        return buildHttpResponse(200,out.str(),"application/json");
    }

    if (path == "/api/briefing/snapshot" && method == "POST") {
        const bool ok = briefings_->stage(body);
        return buildHttpResponse(ok ? 200 : 400, ok ? R"({"success":true})" : R"({"success":false})", "application/json");
    }
    const std::string chartPrefix="/api/rayleighbrief/images/";
    if (path.find(chartPrefix)==0) {
        const auto name=path.substr(0,path.find('?')).substr(chartPrefix.size());
        if (method=="GET") {
            const auto bytes = briefings_->image(name);
            return buildHttpResponse(bytes.empty()?404:200,bytes,"image/png");
        }
        const bool saved = method=="POST" && briefings_->saveImage(name,body);
        return buildHttpResponse(saved?200:400,"{}","application/json");
    }

    if ((path == "/api/magvar" || path == "/api/terrain") && method == "POST") {
        std::vector<std::pair<double, double>> points;
        std::istringstream input(body);
        double lat, lon;
        while (input >> lat >> lon) {
            if (points.size() >= 256 || !(std::abs(lat) <= 90 && std::abs(lon) <= 180))
                return buildHttpResponse(400, "[]", "application/json");
            points.emplace_back(lat, lon);
        }
        std::string json = "[";
        if (auto* plugin = Plugin::instance()) {
            for (float v : plugin->sceneryValues(points,path=="/api/terrain")) {
                if (json.size() > 1) json += ",";
                json += std::isfinite(v) ? std::to_string(v) : "null";
            }
        }
        return buildHttpResponse(200, json + "]", "application/json");
    }

    // API: /api/ping — diagnostic health check
    if (path.find("/api/ping") == 0) {
        std::string resp = bridge_->handleRequest("{\"action\":\"getCycle\",\"params\":{}}");
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/rayleighbrief_intercept?enabled=0|1 — toggle RayleighBrief request interception
    if (path.find("/api/rayleighbrief_intercept") == 0) {
        auto* plugin = Plugin::instance();
        std::string en = getQueryParam(path, "enabled");
        if (!en.empty() && plugin) {
            bool want = (en == "1" || en == "true" || en == "on");
            plugin->setRayleighBriefInterceptEnabled(want);
        }
        bool cur = plugin ? plugin->rayleighBriefInterceptEnabled() : false;
        std::string json = std::string("{\"success\":true,\"enabled\":") + (cur ? "true" : "false") + "}";
        return buildHttpResponse(200, json, "application/json");
    }

    const std::string xpnPrefix = "/api/rayleighbrief/fms/";
    const std::string pdfPrefix = "/api/rayleighbrief/pdf/";
    if (method == "GET" && (path.find(xpnPrefix)==0 || path.find(pdfPrefix)==0)) {
        const bool pdfOnly = path.find(pdfPrefix)==0;
        const auto name = path.substr(0,path.find('?')).substr(pdfOnly ? pdfPrefix.size() : xpnPrefix.size());
        const bool pdf = briefingPdf::validName(name);
        if (!pdf && pdfOnly) return buildHttpResponse(404,"No such PDF","text/plain");
        const auto data = briefings_->download(name);
        if (data.empty()) return buildHttpResponse(404,"No such plan","text/plain");
        auto response = buildHttpResponse(200,data,pdf ? "application/pdf" : "application/octet-stream");
        if (pdf) response.insert(response.find("\r\n\r\n"),
            "\r\nX-Content-Type-Options: nosniff\r\nContent-Disposition: attachment; filename=\"" + name + "\"");
        return response;
    }

    // API: /api/rayleighbrief/ofp.xml|ofp.json (and RayleighBrief fetcher path) — serve latest generated RayleighBrief OFP
    if ((path.find("/api/rayleighbrief/ofp.xml") == 0 ||
         path.find("/api/rayleighbrief/ofp.json") == 0 ||
         path.find("/api/xml.fetcher.php") == 0) && method == "GET") {
        bool wantJson = path.find("/api/rayleighbrief/ofp.json") == 0;
        if (!wantJson) {
            std::string jsonParam = getQueryParam(path, "json");
            wantJson = (jsonParam == "1" || jsonParam == "true");
        }
        auto xml = briefings_->latestXml();
        if (xml.empty())
            return buildHttpResponse(404, R"({"success":false,"error":"no RayleighBrief XML available"})", "application/json");
        if (wantJson) {
            std::string json;
            if (!rayleighBriefXmlToJson(xml, json)) {
                return buildHttpResponse(500, "{\"success\":false,\"error\":\"failed to convert RayleighBrief XML\"}", "application/json");
            }
            return buildHttpResponse(200, json, "application/json; charset=utf-8");
        }
        return buildHttpResponse(200, xml, "application/xml; charset=utf-8");
    }

    if (method=="GET" && path.find("/api/plan/preview?")==0) {
        const auto pdf = getQueryParam(path,"file");
        const auto part = getQueryParam(path,"part");
        if (pdf.empty() || pdf != planPdf_) return buildHttpResponse(404,"","text/plain");
        const auto bytes = briefings_->preview(pdf,part);
        return buildHttpResponse(bytes.empty()?404:200,bytes,
            part=="xml" ? "application/xml; charset=utf-8" : part=="pdf" ? "application/pdf" : "image/png");
    }

    // A lightweight revision check keeps idle clients from repeatedly fetching the route.
    if (path=="/api/plan/status")
        return buildHttpResponse(200,std::to_string(planRevision_),"application/json");
    if (path=="/api/settings" || path.find("/api/settings?")==0 || path=="/api/plan/state") {
        auto* plugin = Plugin::instance();
        const std::string file = plugin ? plugin->pluginPath()+"/../web_settings.json" : "";
        if (method=="GET") {
            auto data = file.empty() ? "" : readAllFile(file);
            if (data.empty()) data = "{}";
            if (path=="/api/plan/state")
                data = "{\"revision\":"+std::to_string(planRevision_)+",\"pdf\":\""+
                    jsonEscapeStr(planPdf_)+"\",\"data\":"+data+"}";
            return buildHttpResponse(200,data,"application/json");
        }
        if (method!="POST") return buildHttpResponse(405,"","text/plain");
        if (getQueryParam(path,"base")!=std::to_string(planRevision_))
            return buildHttpResponse(409,R"({"error":"Plan changed"})","application/json");

        // A generation contains a UTF-8 JSON prefix followed by the existing binary
        // briefing frames. Validate both before publishing either to another device.
        const auto length = getQueryParam(path,"size");
        size_t size = 0;
        auto parsed = std::from_chars(length.data(),length.data()+length.size(),size);
        if (parsed.ec!=std::errc{} || parsed.ptr!=length.data()+length.size() ||
            !size || size>4*1024*1024 || size>body.size() || body[0]!='{' || body[size-1]!='}')
            return buildHttpResponse(400,R"({"error":"Invalid settings"})","application/json");

        const auto expected = getQueryParam(path,"pdf");
        bool writeFailed = false;
        auto commit = [&](const std::string& pdf) {
            if (expected!=pdf || file.empty()) return false;
            const auto temp = file+".tmp";
            std::ofstream stream(temp,std::ios::binary|std::ios::trunc);
            stream.write(body.data(),size);
            stream.close();
            std::error_code ec;
            if (stream) std::filesystem::rename(temp,file,ec);
            if (!stream || ec) {
                writeFailed = true;
                std::filesystem::remove(temp,ec);
                return false;
            }
            planPdf_ = pdf;
            ++planRevision_;
            return true;
        };
        const bool reset = getQueryParam(path,"reset")=="1";
        const bool ok = size<body.size() ? briefings_->stage(body.substr(size),commit)
                                         : commit(reset ? std::string{} : planPdf_);
        if (!ok) return buildHttpResponse(writeFailed?500:400,R"({"error":"Cannot publish plan"})","application/json");
        if (reset) briefings_->clearCurrent();
        return buildHttpResponse(200,"{\"revision\":"+std::to_string(planRevision_)+"}","application/json");
    }

    // API: /api/aircraft — current aircraft position
    if (path.find("/api/aircraft") == 0) {
        auto* plugin = Plugin::instance();
        char json[384];
        std::snprintf(json, sizeof(json),
            "{\"lat\":%.6f,\"lon\":%.6f,\"heading\":%.2f,\"speed\":%.1f,\"altitude\":%.1f,\"sim_time\":%.1f,\"flight_time\":%.1f,"
            "\"zulu_time\":%.1f,\"on_ground\":%d,\"beacon\":%d}",
            plugin ? plugin->acLat_ : 0.0,
            plugin ? plugin->acLon_ : 0.0,
            plugin ? plugin->acHeading_ : 0.0,
            plugin ? (double)plugin->acSpeed_ : 0.0,
            plugin ? (double)plugin->acAlt_ : 0.0,
            plugin ? plugin->simLocalTimeSec_ : 0.0,
            plugin ? plugin->simFlightTimeSec_ : 0.0,
            plugin ? plugin->simZuluTimeSec_.load() : -1.0,
            plugin ? plugin->acOnGround_.load() : -1,
            plugin ? plugin->beaconOn() : -1);
        return buildHttpResponse(200, json, "application/json");
    }

    // API: /api/traffic — other aircraft from X-Plane TCAS target datarefs
    if (path.find("/api/traffic") == 0 && method == "GET") {
        auto* plugin = Plugin::instance();
        std::string json = "{\"success\":true,\"targets\":[";
        if (plugin) {
            auto targets = plugin->getTrafficSnapshot();
            for (size_t i = 0; i < targets.size(); ++i) {
                const auto& tr = targets[i];
                if (i) json += ",";
                std::string callsign = jsonEscapeStr(tr.callsign);
                std::string icaoType = jsonEscapeStr(tr.icaoType);
                char vertical[48] = "null";
                if (tr.hasVerticalSpeed) std::snprintf(vertical, sizeof(vertical), "%.0f", tr.verticalFpm);
                char item[512];
                std::snprintf(item, sizeof(item),
                    "{\"callsign\":\"%s\",\"type\":\"%s\",\"lat\":%.6f,\"lon\":%.6f,"
                    "\"alt\":%.0f,\"heading\":%.1f,\"speed\":%.1f,\"mode_s\":%d,"
                    "\"relative_ft\":%.0f,\"distance_nm\":%.3f,\"vertical_fpm\":%s}",
                    callsign.c_str(), icaoType.c_str(),
                    tr.lat, tr.lon, tr.altFt, (double)tr.headingDeg, (double)tr.speedKt, tr.modeSCode,
                    tr.relativeFt, tr.distanceNm, vertical);
                json += item;
            }
        }
        json += "]}";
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
        bool usedGrib = false, inGrid = false;
        std::string stamp;
        if (altitudeFt > 0.0) {
            GribWeatherInfo gw;
            if (queryGribWeather(Plugin::instance(), lat, lon, altitudeFt, gw)) {
                wind.windDirDeg = gw.windDirDeg;
                wind.windSpeedKt = gw.windSpeedKt;
                wind.tempC = gw.tempC;
                wind.isaDevC = gw.isaDevC;
                wind.valid = gw.valid;
                usedGrib = true;
#ifdef _WIN32
                inGrid = gw.inGrid;
                stamp = gw.stamp;
#endif
            }
        }
        if (!usedGrib) {
            if (auto* plugin = Plugin::instance()) {
                wind = plugin->getWeatherAt(lat, lon, icao, altitudeFt);
            }
        }
        char json[384];
        std::snprintf(json, sizeof(json),
            "{\"success\":true,\"valid\":%s,\"wind_dir\":%.2f,\"wind_speed_kt\":%.2f,\"temp_c\":%.2f,\"isa_dev_c\":%.2f",
            wind.valid ? "true" : "false", wind.windDirDeg, wind.windSpeedKt,
            wind.tempC, wind.isaDevC);
        const std::string result = std::string(json) +
            ",\"in_grid\":" + (inGrid ? "true" : "false") + ",\"grib_time\":\"" + jsonEscapeStr(stamp) + "\"" + ",\"metar\":\"" + jsonEscapeStr(wind.metar) + "\"}";
        return buildHttpResponse(200, result, "application/json");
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
    if (path == "/api/route/resolve" && method == "POST") {
        if (body.empty() || body.size() > 16384) return buildHttpResponse(400, "{}", "application/json");
        return buildHttpResponse(200, bridge_->handleRequest(
            "{\"action\":\"findRoute\",\"params\":" + body + "}"), "application/json");
    }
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
        if (extract("alternatives") == "1") json += "\"alternatives\":\"1\",";
        std::string app = extract("app");
        if (!app.empty()) json += "\"app\":\"" + app + "\",";
        std::string appTrans = extract("app_trans");
        if (!appTrans.empty()) json += "\"app_trans\":\"" + appTrans + "\",";
        json += "\"_\":0}";

        std::string req = "{\"action\":\"findRoute\",\"params\":" + json + "}";
        std::string resp = bridge_->handleRequest(req);
        return buildHttpResponse(200, resp, "application/json");
    }

    // API: /api/alternate_route?from=<arr>&alt=<alt>&rwy=<arrival runway>&app=<approach>&route_type=high
    if (path.find("/api/alternate_route") == 0 && method == "GET") {
        auto extract = [&](const std::string& key) -> std::string {
            auto pos = path.find(key + "=");
            if (pos == std::string::npos) return "";
            pos += key.size() + 1;
            auto end = path.find("&", pos);
            return urlDecodeStr(path.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        };
        AlternateRouteParams params;
        params.from = extract("from");
        params.alternate = extract("alt");
        params.runway = extract("rwy");
        std::istringstream allowed(extract("allowed"));
        for (std::string end; std::getline(allowed,end,','); )
            if (!end.empty()) params.allowedRunways.push_back(end);
        params.approach = extract("app");
        params.routeType = extract("route_type");
        if (params.routeType.empty()) params.routeType = "high";
        auto& nav = NavDataService::instance();
        AlternateRouteResult res;
        std::string err;
        if (!nav.buildAlternateRoute(params, res, err)) {
            std::string json = "{\"success\":false,\"error\":\"" + jsonEscapeStr(err) + "\"}";
            return buildHttpResponse(200, json, "application/json; charset=utf-8");
        }
        std::string json = "{\"success\":true";
        json += ",\"from\":\"" + jsonEscapeStr(res.from) + "\"";
        json += ",\"alternate\":\"" + jsonEscapeStr(res.alternate) + "\"";
        json += ",\"missed_runway\":\"" + jsonEscapeStr(res.missedRunway) + "\"";
        json += ",\"missed_approach\":\"" + jsonEscapeStr(res.missedApproach) + "\"";
        json += ",\"alternate_runway\":\"" + jsonEscapeStr(res.alternateRunway) + "\"";
        json += ",\"alternate_approach\":\"" + jsonEscapeStr(res.alternateApproach) + "\"";
        json += ",\"alternate_star\":\"" + jsonEscapeStr(res.alternateStar) + "\"";
        json += std::string(",\"connected\":") + (res.connected ? "true" : "false");
        char distBuf[64];
        std::snprintf(distBuf, sizeof(distBuf), "%.1f", res.distanceNm);
        json += ",\"distance_nm\":" + std::string(distBuf);
        json += ",\"waypoints\":[";
        for (size_t i = 0; i < res.waypoints.size(); ++i) {
            const auto& wp = res.waypoints[i];
            if (i) json += ",";
            char item[512];
            std::snprintf(item, sizeof(item),
                "{\"type\":\"%s\",\"name\":\"%s\",\"airway\":\"%s\",\"lat\":%.6f,\"lon\":%.6f,\"section\":\"%s\","
                "\"minFt\":%d,\"maxFt\":%d,\"minKt\":%d,\"maxKt\":%d}",
                jsonEscapeStr(wp.type).c_str(), jsonEscapeStr(wp.name).c_str(), jsonEscapeStr(wp.airway).c_str(),
                wp.lat, wp.lon, jsonEscapeStr(wp.section).c_str(),
                wp.limits.minFt,wp.limits.maxFt,wp.limits.minKt,wp.limits.maxKt);
            json += item;
        }
        json += "]}";
        return buildHttpResponse(200, json, "application/json; charset=utf-8");
    }

    // Zibo loads a fixed filename from the simulator's FMS plans directory.
    if (path == "/api/export_zibo" && method == "POST") {
        if (body.size() > 4 * 1024 * 1024 || body.find("<OFP>") == std::string::npos ||
            body.find("</OFP>") == std::string::npos) {
            return buildHttpResponse(400, R"({"success":false,"error":"Invalid OFP"})", "application/json");
        }
        const auto dir = NavDataService::instance().fmsOutputPath();
        std::error_code ec;
        if (!dir.empty() && dir != ".") std::filesystem::create_directories(dir, ec);
        if (dir.empty() || dir == "." || ec)
            return buildHttpResponse(500, R"({"success":false,"error":"FMS plans unavailable"})", "application/json");
        const auto file = dir + "/b738x.xml";
        std::ofstream out(file, std::ios::binary);
        out << body;
        out.close();
        if (!out.good())
            return buildHttpResponse(500, R"({"success":false,"error":"Cannot write b738x.xml"})", "application/json");
        return buildHttpResponse(200, "{\"success\":true,\"path\":\"" + jsonEscapeStr(file) + "\"}", "application/json");
    }

    // Manual documents stay independent of the locked plan used by the aircraft.
    if (path.find("/api/export_pdf?")==0 && method=="POST") {
        auto* plugin = Plugin::instance();
        const auto dir = plugin ? plugin->pluginPath()+"/../FilghtMapBriefing" : "FilghtMapBriefing";
        const auto name = getQueryParam(path,"file");
        if (!briefingPdf::save(dir,name,body,true))
            return buildHttpResponse(400,R"({"success":false,"error":"Cannot save PDF"})","application/json");
        return buildHttpResponse(200,"{\"success\":true,\"path\":\""+
            jsonEscapeStr(briefingPdf::path(dir,name,true))+"\"}","application/json");
    }

    // API: /api/export_fms
    if (path.find("/api/export_fms") == 0 && method == "POST") {
        // Parse JSON body to extract params
        std::string req = "{\"action\":\"exportFms\",\"params\":" + body + "}";
        std::string resp = bridge_->handleRequest(req);
        return buildHttpResponse(200, resp, "application/json");
    }

    // Explicit XML export for older clients. Browser previews use /briefing/snapshot.
    if (path.find("/api/export_rayleighbrief") == 0 && method == "POST") {
        if (!briefings_->exportPlan(body,getQueryParam(path,"xml_size")))
            return buildHttpResponse(400,R"({"success":false,"error":"Cannot save OFP"})","application/json");
        auto* plugin = Plugin::instance();
        const auto dir = plugin ? plugin->pluginPath()+"/../FilghtMapBriefing" : "FilghtMapBriefing";
        return buildHttpResponse(200,"{\"success\":true,\"file\":\"ofp.xml\",\"path\":\"" +
            jsonEscapeStr(dir + "/ofp.xml") + "\"}","application/json");
    }

    // API: /api/tile_download?mode=world|province&zoom=N&lonMin=..&latMin=..&lonMax=..&latMax=..
    // Downloads OpenFreeMap vector tiles into res/webmap/assets/tiles (original folder).
    if (path.find("/api/tile_download") == 0 && method == "GET") {
#ifdef _WIN32
        std::string mode = getQueryParam(path, "mode");
        if (mode.empty()) mode = "province";
        int zoom = std::atoi(getQueryParam(path, "zoom").c_str());
        int minZoom = std::atoi(getQueryParam(path, "minzoom").c_str());
        double lonMin = 0, latMin = 0, lonMax = 0, latMax = 0;
        if (mode == "world") {
            // World z1-4 is split into two user-initiated batches so every
            // download stays below OpenFreeMap's 50 MB limit.
            int batch = std::atoi(getQueryParam(path, "batch").c_str());
            if (batch < 1 || batch > 2) batch = 1;
            lonMin = -180.0; latMin = -85.05112878;
            lonMax = 180.0; latMax = 85.05112878;
            if (batch == 1) {
                minZoom = 1;
                zoom = 3;   // z1-3 (~33 MB)
            } else {
                minZoom = 4;
                zoom = 4;   // z4 (~23 MB)
            }
        } else {
            std::string sLonMin = getQueryParam(path, "lonMin");
            std::string sLatMin = getQueryParam(path, "latMin");
            std::string sLonMax = getQueryParam(path, "lonMax");
            std::string sLatMax = getQueryParam(path, "latMax");
            if (sLonMin.empty() || sLatMin.empty() || sLonMax.empty() || sLatMax.empty()) {
                return buildHttpResponse(400, "{\"success\":false,\"error\":\"missing bbox\"}", "application/json");
            }
            lonMin = std::atof(sLonMin.c_str());
            latMin = std::atof(sLatMin.c_str());
            lonMax = std::atof(sLonMax.c_str());
            latMax = std::atof(sLatMax.c_str());
            if (zoom < 1) zoom = 8;
            if (zoom > 14) zoom = 14;
        }
        if (minZoom < 1) minZoom = 1;
        if (minZoom > 14) minZoom = 14;
        if (minZoom > zoom) minZoom = zoom;
        if (lonMin >= lonMax || latMin >= latMax ||
            lonMin < -180 || lonMax > 180 || latMin < -90 || latMax > 90) {
            return buildHttpResponse(400, "{\"success\":false,\"error\":\"invalid bbox\"}", "application/json");
        }
        auto* plugin = Plugin::instance();
        std::string pluginDir = plugin ? plugin->pluginPath() : ".";
        std::string toolsWin = toWinPath(pluginDir + "/../tools");
        std::string script = toolsWin + "\\download_ofm_tiles.js";
        if (GetFileAttributesA(script.c_str()) == INVALID_FILE_ATTRIBUTES) {
            return buildHttpResponse(500, "{\"success\":false,\"error\":\"tools/download_ofm_tiles.js not found\"}", "application/json");
        }
        std::string outWin = toWinPath(webRoot_ + "/assets/tiles");
        std::string userAgent = mapCache_ ? mapCache_->userAgent() : "user X-Plane12";
        for (char& c : userAgent) {
            if (c == '"' || c == '\r' || c == '\n') c = ' ';
        }
        std::string tag = std::to_string((unsigned long long)GetTickCount64()) + "_" + std::to_string(++g_bgSeq);
        std::string progressFile = getTempDirPath() + "\\fm_tile_" + tag + ".json";
        std::string cancelFile = getTempDirPath() + "\\fm_tile_" + tag + ".cancel";
        std::string logFile = getTempDirPath() + "\\fm_tile_" + tag + ".log";
        DeleteFileA(progressFile.c_str());
        DeleteFileA(cancelFile.c_str());
        DeleteFileA(logFile.c_str());
        std::ostringstream bbox;
        bbox << lonMin << "," << latMin << "," << lonMax << "," << latMax;
        std::ostringstream bat;
        bat << "@echo off\r\n";
        bat << "cd /d \"" << toolsWin << "\"\r\n";
        bat << "node download_ofm_tiles.js"
            << " --mode " << mode
            << " --minzoom " << minZoom
            << " --zoom " << zoom
            << " --bbox \"" << bbox.str() << "\""
            << " --user \"" << userAgent << "\""
            << " --progress \"" << progressFile << "\""
            << " --cancel \"" << cancelFile << "\""
            << " --out \"" << outWin << "\""
            << " > \"" << logFile << "\" 2>&1\r\n";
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
    std::string filePath = path.substr(0,path.find('?'));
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

    // Listen on both loopback and LAN interfaces.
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
                // Keep binary payloads intact and reject interrupted uploads.
                const bool binary = path == "/api/briefing/snapshot" || path.find("/api/settings?")==0 ||
                    path.find("/api/rayleighbrief/images/")==0 || path.find("/api/export_pdf?")==0 ||
                    (path.find("/api/export_rayleighbrief")==0 && !getQueryParam(path,"xml_size").empty());
                if (binary && method=="POST" && expectedLen!=static_cast<int>(body.size())) body.clear();
                while (!binary && !body.empty() && (body.back() == '\0' || body.back() == ' ' || body.back() == '\n' || body.back() == '\r'))
                    body.pop_back();
            }

            FM_LOG("HTTP: %s %s body=%zu", method.c_str(), path.c_str(), body.size());
            bool asyncMapPath = (path == "/api/briefing/weather" || path == "/api/route/weather" ||
                                 path.rfind("/api/takeoff/", 0) == 0 ||
                                 path.rfind("/api/landing/", 0) == 0 ||
                                 path.rfind("/mapcache/", 0) == 0 ||
                                 path.rfind("/api/mapcache", 0) == 0 ||
                                 path.rfind("/api/map_view", 0) == 0);
            if (asyncMapPath && workerPool_) {
                workerPool_->enqueue(HttpConnTask{client, method, path, body});
                continue;
            }
            std::string response = handleRequest(method, path, body, mapResourceHost(client, path));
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
    const auto* plugin = Plugin::instance();
    const std::string root = plugin ? plugin->pluginPath()+"/../" : "";
    briefings_ = std::make_unique<BriefingStore>(root+"FilghtMapBriefing",root+"simbrief",port_);
    mapCache_.reset(new MapCache());
    mapCache_->init(webRoot_, port_);
    workerPool_.reset(new HttpWorkerPool());
    workerPool_->start(8, [this](HttpConnTask&& task) {
        std::string response = handleRequest(task.method, task.path, task.body, mapResourceHost(task.sock, task.path));
        int total = static_cast<int>(response.size());
        int sentTotal = 0;
        while (sentTotal < total) {
            int sent = send(task.sock, response.c_str() + sentTotal, total - sentTotal, 0);
            if (sent <= 0) break;
            sentTotal += sent;
        }
#ifdef _WIN32
        shutdown(task.sock, SD_SEND);
#else
        shutdown(task.sock, SHUT_WR);
#endif
        SOCK_CLOSE(task.sock);
    });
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
    if (workerPool_) {
        workerPool_->shutdown();
        workerPool_.reset();
    }
    if (sigJob_.valid()) sigJob_.wait();
    if (tafJob_.valid()) tafJob_.wait();
    doneWinsock();
}

} // namespace flightmap
