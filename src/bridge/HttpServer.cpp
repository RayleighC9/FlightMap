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

    // API: /api/aircraft — current aircraft position
    if (path.find("/api/aircraft") == 0) {
        auto* plugin = Plugin::instance();
        char json[320];
        std::snprintf(json, sizeof(json),
            "{\"lat\":%.6f,\"lon\":%.6f,\"heading\":%.2f,\"speed\":%.1f,\"altitude\":%.1f,\"sim_time\":%.1f}",
            plugin ? plugin->acLat_ : 0.0,
            plugin ? plugin->acLon_ : 0.0,
            plugin ? plugin->acHeading_ : 0.0,
            plugin ? (double)plugin->acSpeed_ : 0.0,
            plugin ? (double)plugin->acAlt_ : 0.0,
            plugin ? plugin->simLocalTimeSec_ : 0.0);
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
        double lat = 0.0, lon = 0.0;
        try { std::string s = extract("lat"); if (!s.empty()) lat = std::stod(s); } catch (...) {}
        try { std::string s = extract("lon"); if (!s.empty()) lon = std::stod(s); } catch (...) {}

        Plugin::WindInfo wind;
        if (auto* plugin = Plugin::instance()) {
            wind = plugin->getWeatherAt(lat, lon);
        }
        char json[256];
        std::snprintf(json, sizeof(json),
            "{\"success\":true,\"valid\":%s,\"wind_dir\":%.2f,\"wind_speed_kt\":%.2f}",
            wind.valid ? "true" : "false", wind.windDirDeg, wind.windSpeedKt);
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
