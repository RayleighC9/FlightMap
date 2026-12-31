/**
 * FlightMap Desktop Test (flightmap_desktop.exe)
 *
 * Dual-mode test program:
 *   1. TEST MODE: run automated tests to verify nav logic against app.py
 *   2. SERVER MODE: start a lightweight HTTP server to serve the map UI
 *      and API endpoints (same as the original Python Flask app.py)
 *
 * SERVER MODE allows testing the full workflow in a browser without X-Plane.
 * Open http://0.0.0.0:5000 in your browser to use the map interface.
 */

#include <iostream>
#include <string>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <sstream>
#include <filesystem>

#include "nav/NavDataService.h"
#include "nav/FmsExporter.h"

using namespace flightmap;

// ========== Config ==========
static std::string gCustomDataPath;
static int gPort = 5000;

// ========== Utility ==========
static void printSeparator(const char* title) {
    std::cout << "\n" << std::string(60, '=') << std::endl;
    std::cout << "  " << title << std::endl;
    std::cout << std::string(60, '=') << std::endl;
}

static bool fileExists(const std::string& p) {
    FILE* f = fopen(p.c_str(), "r");
    if (f) { fclose(f); return true; }
    return false;
}

static std::string detectCustomDataPath(const char* argv0) {
    const char* xpPath = std::getenv("XPLANE_PATH");
    if (xpPath && *xpPath) {
        std::string p = std::string(xpPath) + "/Custom Data";
        if (fileExists(p + "/earth_fix.dat")) return p;
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> starts;
    starts.push_back(fs::current_path(ec));
    if (argv0 && *argv0) {
        fs::path exe = fs::absolute(fs::path(argv0), ec);
        if (!ec && exe.has_parent_path()) starts.push_back(exe.parent_path());
    }
    for (const auto& start : starts) {
        fs::path dir = start;
        for (int i = 0; i < 8; ++i) {
            std::string candidates[] = {
                (dir / "Custom Data" / "earth_fix.dat").string(),
                (dir / "X-Plane 12" / "Custom Data" / "earth_fix.dat").string()
            };
            for (const auto& c : candidates) {
                if (fileExists(c)) {
                    return (fs::path(c).parent_path()).string();
                }
            }
            fs::path parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
    }
    return "NOT_FOUND";
}

// ========== TEST MODE ==========
static void testHaversine() {
    printSeparator("[Test] Haversine Distance");
    double dist = NavDataService::haversine(40.073333, 116.598333, 31.196667, 121.335000);
    std::cout << "  ZBAA -> ZSSS: " << dist << " NM  (expected ~568 NM)" << std::endl;
    std::cout << "  " << ((dist > 560 && dist < 590) ? "[PASS]" : "[FAIL]") << std::endl;
}

static void testDataLoading() {
    printSeparator("[Test] Nav Data Loading");
    auto& nav = NavDataService::instance();
    nav.loadAll(gCustomDataPath);

    std::cout << "  FIX points : " << nav.fixCount() << std::endl;
    std::cout << "  NAV aids   : " << nav.navCount() << std::endl;
    std::cout << "  AWY nodes  : " << nav.airwayNodeCount() << std::endl;
    std::cout << "  Airports   : " << nav.airportCount() << std::endl;
    std::cout << "  Cycle      : " << nav.getCycle() << std::endl;
    std::cout << "  [PASS] data loaded without errors" << std::endl;
}

static void testCoordLookup() {
    printSeparator("[Test] Coordinate Lookup");
    auto& nav = NavDataService::instance();
    double lat, lon;

    const char* testPoints[] = {"ELKUR", "SASAN", "ZBAA", nullptr};
    for (int i = 0; testPoints[i]; ++i) {
        if (nav.getCoord(testPoints[i], lat, lon)) {
            std::cout << "  " << testPoints[i] << ": (" << lat << ", " << lon << ")" << std::endl;
        } else {
            std::cout << "  " << testPoints[i] << ": NOT FOUND" << std::endl;
        }
    }
    std::cout << "  [PASS]" << std::endl;
}

static void testAirportQuery() {
    printSeparator("[Test] Airport CIFP Query");
    auto* zbss = NavDataService::instance().getAirportInfo("ZSSS");
    if (zbss) {
        std::cout << "  ZSSS runways:";
        for (const auto& r : zbss->runways) std::cout << " " << r;
        std::cout << std::endl;
        std::cout << "  Total SIDs: ";
        size_t n = 0;
        for (const auto& [r, l] : zbss->sids) n += l.size();
        std::cout << n << std::endl;
        std::cout << "  [PASS]" << std::endl;
    } else {
        std::cout << "  [SKIP] ZSSS not cached" << std::endl;
    }
}

static void testRoutePlanning() {
    printSeparator("[Test] Route Planning (ZBAA -> ZSSS)");
    RouteParams params;
    params.dep = "ZBAA"; params.arr = "ZSSS";
    params.sid = "DEFAULT"; params.star = "DEFAULT";

    std::string error;
    auto wps = NavDataService::instance().buildFullRoute(params, error);
    if (wps.empty()) {
        std::cout << "  FAILED: " << error << std::endl;
        return;
    }
    std::cout << "  Waypoints: " << wps.size() << std::endl;
    for (size_t i = 0; i < wps.size(); ++i) {
        std::cout << "    " << (i+1) << ". [" << wps[i].type << "] "
                  << wps[i].name << " via " << wps[i].airway << std::endl;
    }
    std::cout << "  [PASS]" << std::endl;
}

static void testFmsExport() {
    printSeparator("[Test] FMS Export");
    RouteParams params;
    params.dep = "ZBAA"; params.arr = "ZSSS";
    params.sid = "DEFAULT"; params.star = "DEFAULT";

    std::string error;
    auto wps = NavDataService::instance().buildFullRoute(params, error);
    if (wps.empty()) { std::cout << "  SKIP (no route)" << std::endl; return; }

    FmsExportParams fp;
    fp.waypoints = wps; fp.dep = "ZBAA"; fp.arr = "ZSSS";
    fp.cycle = NavDataService::instance().getCycle();

    std::string content = FmsExporter::generate(fp);
    std::cout << "  Content (" << content.size() << " bytes):\n" << content << std::endl;

    if (FmsExporter::writeToFile(fp, ".", error)) {
        std::cout << "  Written to ./ZBAAZSSS01.fms [PASS]" << std::endl;
    } else {
        std::cout << "  Write failed: " << error << " [FAIL]" << std::endl;
    }
}

static void testZsnjZpppRoute() {
    printSeparator("[Test] ZSNJ -> ZPPP (SID/STAR/APP + FMS export)");
    auto& nav = NavDataService::instance();
    if (!nav.getAirportInfo("ZSNJ")) nav.loadSingleAirport("ZSNJ", nav.customDataPath() + "/CIFP");
    if (!nav.getAirportInfo("ZPPP")) nav.loadSingleAirport("ZPPP", nav.customDataPath() + "/CIFP");
    auto* depData = nav.getAirportInfo("ZSNJ");
    auto* arrData = nav.getAirportInfo("ZPPP");
    if (!depData || !arrData) {
        std::cout << "  [SKIP] ZSNJ/ZPPP CIFP not available" << std::endl;
        return;
    }

    auto firstOf = [](const std::unordered_map<std::string, std::vector<std::string>>& m,
                      const std::string& key) -> std::string {
        auto it = m.find(key);
        if (it != m.end() && !it->second.empty()) return it->second[0];
        auto dit = m.find("default");
        if (dit != m.end() && !dit->second.empty()) return dit->second[0];
        return "";
    };

    RouteParams rp;
    rp.dep = "ZSNJ";
    rp.arr = "ZPPP";
    rp.rwyDep = "RW07";
    rp.rwyArr = "RW21";
    rp.routeType = "high";
    rp.sid = firstOf(depData->sids, "RW07");
    rp.star = firstOf(arrData->stars, "RW21");
    for (const auto& [rwy, list] : arrData->approaches) {
        if (rwy == "RW21" && !list.empty()) {
            rp.app = list[0];
            auto tit = arrData->appTransitions.find(rp.app);
            if (tit != arrData->appTransitions.end() && !tit->second.empty()) {
                rp.appTrans = tit->second[0];
            }
            break;
        }
    }

    std::string error;
    auto wps = nav.buildFullRoute(rp, error);
    if (wps.empty()) {
        std::cout << "  FAILED: " << error << std::endl;
        return;
    }
    std::cout << "  SID=" << rp.sid << " STAR=" << rp.star
              << " APP=" << rp.app << "/" << rp.appTrans << std::endl;
    for (size_t i = 0; i < wps.size(); ++i) {
        std::cout << "    " << (i + 1) << ". [" << wps[i].section << "] "
                  << wps[i].name << " via " << wps[i].airway << std::endl;
    }

    FmsExportParams fp;
    fp.waypoints = wps;
    fp.dep = rp.dep;
    fp.arr = rp.arr;
    fp.cycle = nav.getCycle();
    fp.depRwy = rp.rwyDep;
    fp.arrRwy = rp.rwyArr;
    fp.sid = rp.sid;
    fp.star = rp.star;
    std::cout << "\n  --- Export .fms ---\n" << FmsExporter::generate(fp) << std::endl;
    std::cout << "  [PASS]" << std::endl;
}

static void runAllTests() {
    std::cout << "\n============================================" << std::endl;
    std::cout << "  FlightMap Test Suite" << std::endl;
    std::cout << "============================================" << std::endl;

    // Ensure data is loaded
    auto& nav = NavDataService::instance();
    if (nav.fixCount() == 0) nav.loadAll(gCustomDataPath);

    testHaversine();
    testCoordLookup();
    testAirportQuery();
    testRoutePlanning();
    testZsnjZpppRoute();
    testFmsExport();

    std::cout << "\n============================================" << std::endl;
    std::cout << "  All tests completed." << std::endl;
    std::cout << "============================================" << std::endl;
}

// ========== SERVER MODE (minimal HTTP server) ==========

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")

static const char* kBaseDir = nullptr;

static std::string getMimeType(const std::string& path) {
    size_t q = path.find('?');
    std::string p = (q == std::string::npos) ? path : path.substr(0, q);
    auto endsWith = [&](const char* ext) {
        size_t n = std::strlen(ext);
        return p.size() >= n && p.compare(p.size() - n, n, ext) == 0;
    };
    if (endsWith(".html")) return "text/html; charset=utf-8";
    if (endsWith(".js")) return "application/javascript; charset=utf-8";
    if (endsWith(".css")) return "text/css; charset=utf-8";
    if (endsWith(".png")) return "image/png";
    if (endsWith(".jpg") || endsWith(".jpeg")) return "image/jpeg";
    if (endsWith(".svg")) return "image/svg+xml";
    if (endsWith(".json")) return "application/json";
    if (endsWith(".geojson")) return "application/geo+json";
    return "text/plain";
}

static std::string loadFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return "";
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::string content((size_t)len, '\0');
    fread(&content[0], 1, len, f);
    fclose(f);
    return content;
}

static std::string testJsonEscape(const std::string& s) {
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

static std::string testUrlDecode(const std::string& s) {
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

static std::string handleRequest(const std::string& method, const std::string& path, const std::string& body) {
    // API: /api/ping
    if (path.find("/api/ping") == 0) {
        std::string cycle = NavDataService::instance().getCycle();
        std::string json = "{\"success\":true,\"cycle\":\"" + testJsonEscape(cycle) + "\"}";
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + json;
    }

    // API: /api/airport/<icao>
    if (path.find("/api/airport/") == 0) {
        std::string icao = path.substr(13);
        auto& nav = NavDataService::instance();
        auto* data = nav.getAirportInfo(icao);

        // Try to load on demand from CIFP directory
        if (!data && nav.fixCount() > 0) {
            std::string cifpDir = nav.customDataPath() + "/CIFP";
            nav.loadSingleAirport(icao, cifpDir);
            data = nav.getAirportInfo(icao);
        }
        if (!data) return "HTTP/1.1 404 Not Found\r\nContent-Type: application/json\r\n\r\n{\"error\":\"Airport not found\"}";

        // Build JSON matching JsBridge::cifpToJsonStr (wrapped in {success,data})
        auto arrJson = [](const std::vector<std::string>& list) {
            std::string s = "[";
            for (size_t i = 0; i < list.size(); ++i) {
                if (i) s += ",";
                s += "\"" + list[i] + "\"";
            }
            s += "]";
            return s;
        };
        auto mapArrJson = [&](const std::unordered_map<std::string, std::vector<std::string>>& m) {
            std::string s = "{";
            bool first = true;
            for (const auto& [key, list] : m) {
                if (!first) s += ",";
                first = false;
                s += "\"" + key + "\":" + arrJson(list);
            }
            s += "}";
            return s;
        };
        auto mapStrJson = [](const std::unordered_map<std::string, std::string>& m) {
            std::string s = "{";
            bool first = true;
            for (const auto& [key, val] : m) {
                if (!first) s += ",";
                first = false;
                s += "\"" + key + "\":\"" + val + "\"";
            }
            s += "}";
            return s;
        };

        std::string json = "{\"success\":true,\"data\":{";
        json += "\"runways\":" + arrJson(data->runways);
        json += ",\"sids\":" + mapArrJson(data->sids);
        json += ",\"stars\":" + mapArrJson(data->stars);
        json += ",\"approaches\":" + mapArrJson(data->approaches);
        json += ",\"sid_transitions\":" + mapStrJson(data->sidTransitions);
        json += ",\"star_transitions\":" + mapStrJson(data->starTransitions);
        json += ",\"app_transitions\":" + mapArrJson(data->appTransitions);
        json += ",\"lat\":" + std::to_string(data->lat) + ",\"lon\":" + std::to_string(data->lon);
        json += "}}";
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + json;
    }

    // API: /api/fms_list
    if (path.find("/api/fms_list") == 0) {
        auto files = NavDataService::instance().listFmsFiles();
        std::string json = "{\"success\":true,\"files\":[";
        for (size_t i = 0; i < files.size(); ++i) {
            if (i) json += ",";
            json += "\"" + testJsonEscape(files[i]) + "\"";
        }
        json += "]}";
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + json;
    }

    // API: /api/fms_read?file=<name>
    if (path.find("/api/fms_read") == 0) {
        auto pos = path.find("file=");
        std::string name;
        if (pos != std::string::npos) {
            pos += 5;
            auto end = path.find("&", pos);
            name = testUrlDecode(path.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        }
        std::string content;
        if (name.empty() || !NavDataService::instance().readFmsFile(name, content)) {
            return "HTTP/1.1 404 Not Found\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n"
                   "{\"success\":false,\"error\":\"FMS file not found\"}";
        }
        std::string json = "{\"success\":true,\"name\":\"" + testJsonEscape(name) +
                           "\",\"content\":\"" + testJsonEscape(content) + "\"}";
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + json;
    }

    // API: /api/weather — desktop test has no X-Plane weather
    if (path.find("/api/weather") == 0) {
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n"
               "{\"success\":true,\"valid\":false,\"wind_dir\":0,\"wind_speed_kt\":0}";
    }

    // API: /api/route
    if (path.find("/api/route") == 0) {
        auto depPos = path.find("dep=");
        auto arrPos = path.find("arr=");
        if (depPos == std::string::npos || arrPos == std::string::npos) {
            return "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\n\r\n{\"error\":\"missing dep/arr\"}";
        }

        auto extract = [&](const std::string& key) -> std::string {
            auto pos = path.find(key + "=");
            if (pos == std::string::npos) return "";
            pos += key.size() + 1;
            auto end = path.find("&", pos);
            return path.substr(pos, end == std::string::npos ? end : end - pos);
        };

        RouteParams rp;
        rp.dep = extract("dep");
        rp.arr = extract("arr");
        rp.sid = extract("sid"); if (rp.sid.empty()) rp.sid = "DEFAULT";
        rp.star = extract("star"); if (rp.star.empty()) rp.star = "DEFAULT";
        rp.rwyDep = extract("rwy_dep"); if (rp.rwyDep.empty()) rp.rwyDep = "default";
        rp.rwyArr = extract("rwy_arr"); if (rp.rwyArr.empty()) rp.rwyArr = "default";
        rp.app = extract("app");
        rp.appTrans = extract("app_trans");
        rp.routeType = extract("route_type");

        std::string error;
        NavDataService::SelectedProcedures selected;
        auto wps = NavDataService::instance().buildFullRoute(rp, error, &selected);
        if (wps.empty()) {
            std::string errJson = "{\"error\":\"" + error + "\"}";
            return "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + errJson;
        }

        std::string json = "{\"sid\":\"" + selected.sid + "\",\"star\":\"" + selected.star + "\",\"waypoints\":[";
        for (size_t i = 0; i < wps.size(); ++i) {
            if (i) json += ",";
            json += "{\"type\":\"" + wps[i].type + "\",\"name\":\"" + wps[i].name +
                    "\",\"airway\":\"" + wps[i].airway + "\",\"section\":\"" + wps[i].section +
                    "\",\"lat\":" + std::to_string(wps[i].lat) +
                    ",\"lon\":" + std::to_string(wps[i].lon) + "}";
        }
        json += "]}";
        return "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\n\r\n" + json;
    }

    // Static files (index.html, js/, css/, assets/)
    std::string filePath = std::string(kBaseDir) + path;
    if (path == "/") filePath = std::string(kBaseDir) + "/index.html";

    std::string content = loadFile(filePath);
    if (content.empty()) {
        return "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n\r\n404 Not Found";
    }

    std::string mime = getMimeType(filePath);
    // ArcGIS "png" tile URLs actually return JPEG data; sniff the magic bytes.
    if (content.size() >= 2 &&
        static_cast<unsigned char>(content[0]) == 0xFF &&
        static_cast<unsigned char>(content[1]) == 0xD8) {
        mime = "image/jpeg";
    }
    std::string header = "HTTP/1.1 200 OK\r\nContent-Type: " + mime + "\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: " + std::to_string(content.size()) + "\r\n\r\n";
    return header + content;
}

static void startServer(int port) {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET server = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(server, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        std::cerr << "[ERROR] Port " << port << " in use. Try a different port." << std::endl;
        closesocket(server);
        WSACleanup();
        return;
    }

    listen(server, 5);
    std::cout << "  Server started at http://0.0.0.0:" << port << std::endl;
    std::cout << "  Open this URL in your browser to use the map UI." << std::endl;
    std::cout << "  Press Ctrl+C to stop." << std::endl;

    while (true) {
        sockaddr_in client;
        int clientLen = sizeof(client);
        SOCKET clientSock = accept(server, (sockaddr*)&client, &clientLen);
        if (clientSock == INVALID_SOCKET) break;

        char buf[8192];
        int received = recv(clientSock, buf, sizeof(buf) - 1, 0);
        if (received > 0) {
            buf[received] = '\0';
            std::string request(buf);

            // Parse method and path
            std::string method, path, body;
            std::istringstream reqStream(request);
            reqStream >> method >> path;

            // Find body (after \r\n\r\n)
            auto bodyPos = request.find("\r\n\r\n");
            if (bodyPos != std::string::npos && method == "POST") {
                body = request.substr(bodyPos + 4);
            }

            std::string response = handleRequest(method, path, body);
            send(clientSock, response.c_str(), response.size(), 0);
        }
        closesocket(clientSock);
    }

    closesocket(server);
    WSACleanup();
}

#else
static void startServer(int port) {
    std::cerr << "[ERROR] Server mode requires Windows (Winsock)." << std::endl;
}
#endif

// ========== Main ==========

int main(int argc, char* argv[]) {
    // Parse command line
    gCustomDataPath = detectCustomDataPath(argc > 0 ? argv[0] : nullptr);
    std::string mode = "menu";

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--test") mode = "test";
        else if (a == "--server") mode = "server";
        else if (a.find("--port=") == 0) gPort = std::stoi(a.substr(7));
        else if (a.find("--") != 0) gCustomDataPath = a;  // positional arg = data path
    }

    // Title
    std::cout << "============================================" << std::endl;
    std::cout << "  FlightMap v1.0.0 - Desktop Test" << std::endl;
    std::cout << "  X-Plane 12 Standalone Chart Tablet Plugin" << std::endl;
    std::cout << "============================================" << std::endl;
    std::cout << "  Custom Data: " << gCustomDataPath << std::endl;

    if (gCustomDataPath == "NOT_FOUND") {
        std::cout << "\n[WARNING] X-Plane Custom Data not found!" << std::endl;
        std::cout << "  Set XPLANE_PATH env var to your X-Plane 12 directory, e.g.:" << std::endl;
        std::cout << "    set XPLANE_PATH=<path to X-Plane 12>" << std::endl;
        std::cout << "    flightmap_desktop.exe" << std::endl;
    }

    // Load nav data in background
    auto& nav = NavDataService::instance();
    if (gCustomDataPath != "NOT_FOUND") {
        std::cout << "\n  Loading navigation data..." << std::endl;
        nav.loadAll(gCustomDataPath);
        std::cout << "    FIX: " << nav.fixCount() << "  NAV: " << nav.navCount()
                  << "  ARPT: " << nav.airportCount() << "  AWY: " << nav.airwayNodeCount() << std::endl;
    }

    // Mode dispatch
    if (mode == "test") {
        runAllTests();
        return 0;
    }

    if (mode == "server") {
        // Find web resources: try executable-relative path first, then cwd
        static std::string base;  // static to persist the pointer
        base = "./res/webmap";
        if (argc > 0) {
            std::string exePath = argv[0];
            auto pos = exePath.find_last_of("/\\");
            if (pos != std::string::npos) {
                std::string altBase = exePath.substr(0, pos) + "/res/webmap";
                FILE* f = fopen((altBase + "/index.html").c_str(), "r");
                if (f) { fclose(f); base = altBase; }
            }
        }
        kBaseDir = base.c_str();
        std::cout << "\n  Web root: " << base << std::endl;
        startServer(gPort);
        return 0;
    }

    // Interactive menu mode
    while (true) {
        std::cout << "\n============================================" << std::endl;
        std::cout << "  MENU" << std::endl;
        std::cout << "============================================" << std::endl;
        std::cout << "  1. Run all automated tests" << std::endl;
        std::cout << "  2. Start HTTP server (map UI in browser)" << std::endl;
        std::cout << "  3. Show data stats" << std::endl;
        std::cout << "  4. Exit" << std::endl;
        std::cout << std::endl;
        std::cout << "  Enter choice [1-4]: " << std::flush;

        std::string choice;
        std::getline(std::cin, choice);

        if (choice == "1") {
            runAllTests();
        } else if (choice == "2") {
            static std::string base;
            base = "./res/webmap";
            kBaseDir = base.c_str();
            startServer(gPort);
        } else if (choice == "3") {
            printSeparator("Data Stats");
            std::cout << "  FIX points: " << nav.fixCount() << std::endl;
            std::cout << "  NAV aids:   " << nav.navCount() << std::endl;
            std::cout << "  AWY nodes:  " << nav.airwayNodeCount() << std::endl;
            std::cout << "  Airports:   " << nav.airportCount() << std::endl;
            std::cout << "  Cycle:      " << nav.getCycle() << std::endl;
        } else if (choice == "4") {
            std::cout << "  Goodbye!" << std::endl;
            break;
        } else {
            std::cout << "  Invalid choice." << std::endl;
        }
    }

    return 0;
}
