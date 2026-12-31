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

#include "core/Plugin.h"
#include "core/Log.h"
#include "core/FlightMapBriefInterceptor.h"
#include "nav/NavDataService.h"
#include "browser/MapBrowser.h"
#include "bridge/JsBridge.h"
#include "bridge/HttpServer.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#endif

// XPLM headers
#ifdef BUILD_XPLM_PLUGIN
#include <XPLMPlugin.h>
#include <XPLMUtilities.h>
#include <XPLMProcessing.h>
#include <XPLMDataAccess.h>
#include <XPLMDisplay.h>
#include <XPLMMenus.h>
#include <XPLMWeather.h>
#include <XPLMScenery.h>
#include <XPLMNavigation.h>
#include <XPLMGraphics.h>
#endif

#include <cmath>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstring>

namespace flightmap {

#ifdef BUILD_XPLM_PLUGIN
namespace {

// Parse wind group from METAR (dddssKT / dddssGggKT / 00000KT); direction is true, speed in knots
bool parseMetarWind(const char* metar, double& outDirDeg, double& outSpeedKt) {
    if (!metar || !metar[0]) return false;
    const char* p = metar;
    while (*p) {
        while (*p == ' ') ++p;
        const char* start = p;
        while (*p && *p != ' ') ++p;
        size_t len = (size_t)(p - start);
        if (len < 5 || len > 12) continue;
        if (start[len - 2] != 'K' || start[len - 1] != 'T') continue;
        // Skip variable (VRB) or undefined (///) direction groups
        if (start[0] == 'V' || start[0] == '/') continue;
        int dir = -1, spd = -1, consumed = 0;
        if (std::sscanf(start, "%3d%2d%n", &dir, &spd, &consumed) == 2 &&
            consumed >= 5 && dir >= 0 && dir <= 360 && spd >= 0 && spd <= 250) {
            outDirDeg = (dir == 360) ? 0.0 : (double)dir;
            outSpeedKt = (double)spd;
            return true;
        }
    }
    return false;
}

bool equalsNoCase(const char* a, const std::string& b) {
    if (!a || std::strlen(a) != b.size()) return false;
    for (size_t i = 0; i < b.size(); ++i) {
        char c = a[i];
        char d = b[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (d >= 'a' && d <= 'z') d = (char)(d - 'a' + 'A');
        if (c != d) return false;
    }
    return true;
}

// TCAS target string datarefs (flight_id / icao_type) are byte arrays of 64 fixed 8-byte slots.
std::string readTcasString(const unsigned char* buf, int bufLen, int slot) {
    const int stride = 8;
    int start = slot * stride;
    std::string out;
    if (!buf || start < 0 || start >= bufLen) return out;
    for (int i = 0; i < stride - 1 && start + i < bufLen; ++i) {
        unsigned char c = buf[start + i];
        if (c == 0) break;
        if (c >= 32 && c < 127) out.push_back((char)c);
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    if (lead > 0 && lead < out.size()) out.erase(0, lead);
    if (lead >= out.size()) out.clear();
    return out;
}

} // namespace
#endif

Plugin* Plugin::instance_ = nullptr;

Plugin::Plugin() {
    instance_ = this;
}

Plugin::~Plugin() {
    instance_ = nullptr;
}

void Plugin::resolvePaths() {
#ifdef BUILD_XPLM_PLUGIN
    char sysPath[512] = {};
    XPLMGetSystemPath(sysPath);
    xplanePath_ = sysPath;
    if (!xplanePath_.empty() && (xplanePath_.back() == '/' || xplanePath_.back() == '\\')) {
        xplanePath_.pop_back();
    }

    customDataPath_ = xplanePath_ + "/Custom Data";
    fmsOutputPath_ = xplanePath_ + "/Output/FMS plans";
    CreateDirectoryA(fmsOutputPath_.c_str(), nullptr);

    char selfPath[512] = {};
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, selfPath, nullptr, nullptr);
    pluginPath_ = selfPath;
    auto pos = pluginPath_.find_last_of("/\\");
    if (pos != std::string::npos) {
        pluginPath_ = pluginPath_.substr(0, pos);
    }
    // Web resources are in plugin_dir/../res/webmap/
    webRootPath_ = pluginPath_ + "/../res/webmap";
#else
    const char* xpEnv = std::getenv("XPLANE_PATH");
    if (xpEnv) {
        xplanePath_ = xpEnv;
    } else {
        xplanePath_ = ".";
    }
    customDataPath_ = xplanePath_ + "/Custom Data";
    fmsOutputPath_ = xplanePath_ + "/Output/FMS plans";
    CreateDirectoryA(fmsOutputPath_.c_str(), nullptr);
    pluginPath_ = ".";
    webRootPath_ = "./res/webmap";
#endif

    FM_LOG("X-Plane path: %s", xplanePath_.c_str());
    FM_LOG("Custom Data: %s", customDataPath_.c_str());
    FM_LOG("FMS output: %s", fmsOutputPath_.c_str());
    FM_LOG("Web root: %s", webRootPath_.c_str());

    // Load saved HTTP port (default 15000)
    {
        std::ifstream pf(pluginPath_ + "/../http_port.txt");
        int p = 0;
        if (pf >> p && p >= 1024 && p <= 65535) httpPort_ = p;
    }
    FM_LOG("HTTP port: %d", httpPort_);

    {
        std::ifstream sf(pluginPath_ + "/../rayleighbrief_intercept.txt");
        if (!sf.is_open()) sf.open(pluginPath_ + "/../simbrief_intercept.txt");
        int v = 0;
        if (sf >> v) rayleighBriefInterceptEnabled_ = (v != 0);
    }
    FM_LOG("RayleighBrief intercept: %s", rayleighBriefInterceptEnabled_ ? "enabled" : "disabled");

    historyDir_ = pluginPath_ + "/../flyhistory";
#ifdef _WIN32
    std::string historyDirWin = historyDir_;
    for (auto& c : historyDirWin) if (c == '/') c = '\\';
    CreateDirectoryA(historyDirWin.c_str(), nullptr);
#endif
    FM_LOG("History dir: %s", historyDir_.c_str());
}

bool Plugin::saveHttpPort(int port) {
    if (port < 1024 || port > 65535) return false;
    httpPort_ = port;
    std::ofstream f(pluginPath_ + "/../http_port.txt");
    if (!f.is_open()) return false;
    f << port << "\n";
    return true;
}

void Plugin::setRayleighBriefInterceptEnabled(bool enabled) {
    rayleighBriefInterceptEnabled_ = enabled;
    rayleighBriefInterceptSetPort(httpActivePort_);
    rayleighBriefInterceptSetEnabled(enabled);
    std::ofstream f(pluginPath_ + "/../rayleighbrief_intercept.txt");
    if (f.is_open()) f << (enabled ? "1\n" : "0\n");
    FM_LOG("RayleighBrief intercept %s", enabled ? "enabled" : "disabled");
}

bool Plugin::startHttpServerWithFallback(int preferredPort) {
    if (httpServer_) {
        httpServer_->stop();
        httpServer_.reset();
    }
    if (!jsBridge_) jsBridge_ = std::make_unique<JsBridge>();
    for (int offset = 0; offset < 50; ++offset) {
        int candidate = preferredPort + offset;
        if (candidate > 65535) break;
        auto server = std::make_unique<HttpServer>();
        if (server->start(candidate, webRootPath_, jsBridge_.get())) {
            if (offset > 0) {
                FM_LOG("HTTP: port %d unavailable, using %d instead", preferredPort, candidate);
            }
            httpActivePort_ = candidate;
            httpServer_ = std::move(server);
            return true;
        }
    }
    FM_LOG("HTTP: no free port found near %d", preferredPort);
    httpActivePort_ = preferredPort;
    return false;
}

void Plugin::restartHttpServer() {
    if (startHttpServerWithFallback(httpPort_)) {
        FM_LOG("HTTP server restarted on port %d", httpActivePort_);
        rayleighBriefInterceptSetPort(httpActivePort_);
        if (rayleighBriefInterceptEnabled_) rayleighBriefInterceptSetEnabled(true);
    } else {
        FM_LOG("HTTP server restart failed on port %d", httpPort_);
    }
}

bool Plugin::start(const char* pluginPath) {
    if (pluginPath) pluginPath_ = pluginPath;
    resolvePaths();

    // Set log file path: plugin_dir/../FlightMap.log
    std::string logPath = pluginPath_ + "/../FlightMap.log";
    for (auto& c : logPath) if (c == '\\') c = '/';
    setLogFilePath(logPath.c_str());

    FM_LOG("Plugin starting...");

    auto& nav = NavDataService::instance();
    nav.loadAll(customDataPath_);
    nav.setFmsOutputPath(fmsOutputPath_);

    // Position history log: start fresh each session (columns: timestamp, lat, lon, altitude_m, heading_deg, groundspeed_mps)
    hasLastHistoryPoint_ = false;
    lastBeaconOn_ = -1;
    historyFile_.open(historyDir_ + "/flyhistory.txt", std::ios::out | std::ios::trunc);
    if (historyFile_.is_open()) {
        historyFile_ << "# timestamp, lat, lon, altitude_m, heading_deg, groundspeed_mps\n";
        historyFile_.flush();
        FM_LOG("Position history: %s/flyhistory.txt", historyDir_.c_str());
    } else {
        FM_LOG("Failed to open position history file");
    }

    FM_LOG("Plugin started successfully");
    return true;
}

void Plugin::stop() {
    disable();

    FM_LOG("Plugin stopping...");

    // Stop HTTP server
    if (httpServer_) {
        httpServer_->stop();
        httpServer_.reset();
    }
    jsBridge_.reset();

#ifdef BUILD_XPLM_PLUGIN
    // Remove menu
    if (menuId_) {
        XPLMDestroyMenu(menuId_);
        menuId_ = nullptr;
    }
#endif

    if (historyFile_.is_open()) {
        historyFile_.flush();
        historyFile_.close();
    }

    FM_LOG("Plugin stopped");
}

bool Plugin::enable() {
    enabled_ = true;
    FM_LOG("Plugin enabled");

    // Start HTTP server for JS bridge (always on while plugin is enabled)
    jsBridge_ = std::make_unique<JsBridge>();
    if (!startHttpServerWithFallback(httpPort_)) {
        FM_LOG("HTTP server start failed!");
    } else {
        rayleighBriefInterceptSetPort(httpActivePort_);
        if (rayleighBriefInterceptEnabled_) rayleighBriefInterceptSetEnabled(true);
    }

#ifdef BUILD_XPLM_PLUGIN
    // Do NOT create window on start - wait for menu click
    // Window will be created on first toggleMapWindow() call

    // Create menu item in Plugins menu
    XPLMMenuID pluginsMenu = XPLMFindPluginsMenu();
    if (pluginsMenu) {
        menuItemIdx_ = XPLMAppendMenuItem(pluginsMenu, "FlightMap", reinterpret_cast<void*>(1), 1);
        menuId_ = XPLMCreateMenu("FlightMap", pluginsMenu, menuItemIdx_,
            [](void*, void* itemRef) {
                auto* plugin = Plugin::instance();
                if (plugin) plugin->toggleMapWindow();
            }, nullptr);
        if (menuId_) {
            XPLMAppendMenuItem(menuId_, "Show/Hide Map Window",
                reinterpret_cast<void*>(1), 0);
        }
    }
#endif

    return true;
}

void Plugin::disable() {
    enabled_ = false;
    rayleighBriefInterceptSetEnabled(false);

#ifdef BUILD_XPLM_PLUGIN
    // Destroy browser window
    if (mapBrowser_) {
        mapBrowser_->destroy();
        mapBrowser_.reset();
    }
#endif

    FM_LOG("Plugin disabled");
}

void Plugin::toggleMapWindow() {
#ifdef BUILD_XPLM_PLUGIN
    if (!mapBrowser_) {
        mapBrowser_ = std::make_unique<MapBrowser>();
        mapBrowser_->setWebRoot(webRootPath_);
        mapBrowser_->setHttpPort(httpActivePort_);

        // Push airport stats after page loads
        mapBrowser_->setOnPageReady([this]() {
            auto& nav = NavDataService::instance();
            int count = nav.airportCount();
            std::string cycle = nav.getCycle();
            char js[256];
            std::snprintf(js, sizeof(js),
                "document.getElementById('airportCount')&&(document.getElementById"
                "('airportCount').textContent='%d');"
                "document.getElementById('cycleDisplay')&&(document.getElementById"
                "('cycleDisplay').textContent='%s');",
                count, cycle.c_str());
            if (mapBrowser_) {
                mapBrowser_->executeJavaScript(js);
            }
        });

        mapBrowser_->create();
        return;
    }
    mapBrowser_->toggle();
#endif
}

Plugin::WindInfo Plugin::getWeatherAt(double lat, double lon, const std::string& icao, double altitudeFt) {
    WindInfo out;
#ifdef BUILD_XPLM_PLUGIN
    if (!enabled_) return out;

    std::unique_lock<std::mutex> lock(weatherMutex_);
    weatherReqLat_ = lat;
    weatherReqLon_ = lon;
    weatherReqIcao_ = icao;
    weatherReqAltFt_ = altitudeFt;
    weatherDone_ = false;
    weatherPending_ = true;
    weatherCv_.notify_all();

    if (!weatherCv_.wait_for(lock, std::chrono::milliseconds(600),
                             [this] { return weatherDone_ || !enabled_; })) {
        return out;
    }
    if (!weatherDone_) return out;

    out.windDirDeg = weatherResDir_;
    out.metar = weatherResMetar_;
    out.windSpeedKt = weatherResSpdKt_;
    out.tempC = weatherResTempC_;
    out.isaDevC = weatherResIsaDevC_;
    out.valid = weatherResValid_;
#else
    (void)lat; (void)lon; (void)icao; (void)altitudeFt;
#endif
    return out;
}

// The HTTP server is serial. Only the flight loop may call the scenery SDK.
std::vector<float> Plugin::sceneryValues(const std::vector<std::pair<double, double>>& points, bool terrain) {
    std::unique_lock<std::mutex> lock(weatherMutex_);
    variations_.clear();
    terrainRequested_ = terrain;
    variationPoints_ = points;
    if (!weatherCv_.wait_for(lock, std::chrono::milliseconds(600), [this] { return variationPoints_.empty(); }))
        variationPoints_.clear();
    return variations_;
}

void Plugin::processWeatherRequest() {
#ifdef BUILD_XPLM_PLUGIN
    double lat = 0.0, lon = 0.0, reqAltFt = 0.0;
    std::string icao;
    {
        std::lock_guard<std::mutex> lock(weatherMutex_);
        if (!variationPoints_.empty()) {
            auto probe = terrainRequested_ ? XPLMCreateProbe(xplm_ProbeY) : nullptr;
            for (const auto& point : variationPoints_) {
                if (!terrainRequested_) {
                    variations_.push_back(XPLMGetMagneticVariation(point.first, point.second));
                    continue;
                }
                float ft = NAN;
                // Probe only near the loaded scenery. Far-away MSL values are unknown.
                if (probe && std::abs(point.first-acLat_) < 1.5 && std::abs(std::remainder(point.second-acLon_,360.)) < 1.5) {
                    double x,y,z,latHit,lonHit,height;
                    XPLMWorldToLocal(point.first,point.second,0,&x,&y,&z);
                    XPLMProbeInfo_t hit{};
                    hit.structSize=sizeof(hit);
                    if (XPLMProbeTerrainXYZ(probe,float(x),float(y),float(z),&hit)==xplm_ProbeHitTerrain) {
                        XPLMLocalToWorld(hit.locationX,hit.locationY,hit.locationZ,&latHit,&lonHit,&height);
                        ft=float(height*3.280839895);
                    }
                }
                variations_.push_back(ft);
            }
            if (probe) XPLMDestroyProbe(probe);
            variationPoints_.clear();
            weatherCv_.notify_all();
        }
        if (!weatherPending_) return;
        lat = weatherReqLat_;
        lon = weatherReqLon_;
        icao = weatherReqIcao_;
        reqAltFt = weatherReqAltFt_;
        weatherPending_ = false;
    }
    const bool aloft = reqAltFt > 0.0;

    // Aloft query uses the requested MSL altitude directly; surface query uses airport elevation
    double altitudeM = aloft ? reqAltFt * 0.3048 : 0.0;
    if (!aloft && !icao.empty()) {
        float qLat = (float)lat, qLon = (float)lon;
        XPLMNavRef ref = XPLMFindNavAid(nullptr, icao.c_str(), &qLat, &qLon, nullptr, xplm_Nav_Airport);
        if (ref != XPLM_NAV_NOT_FOUND) {
            float aidHeight = 0.0f;
            char aidId[32] = {};
            XPLMGetNavAidInfo(ref, nullptr, nullptr, nullptr, &aidHeight, nullptr, nullptr, aidId, nullptr, nullptr);
            if (equalsNoCase(aidId, icao) && std::isfinite(aidHeight) &&
                aidHeight > -2000.0f && aidHeight < 30000.0f) {
                altitudeM = (double)aidHeight * 0.3048;
            }
        }
    }

    XPLMWeatherInfo_t info = {};
    info.structSize = sizeof(info);
    // Returns true if detailed weather (airport METAR region) was found near this location
    int detailed = XPLMGetWeatherAtLocation(lat, lon, altitudeM, &info);

    // Interpolate wind from the defined wind layers at the target altitude (meters MSL);
    // fall back to wind_dir_alt/wind_spd_alt for the requested altitude.
    auto extractInfoWind = [&](double targetAltM, double& outDir, double& outSpdMs) -> bool {
        struct Layer { double alt; double spd; double dir; };
        Layer layers[XPLM_NUM_WIND_LAYERS];
        int n = 0;
        for (int i = 0; i < XPLM_NUM_WIND_LAYERS; ++i) {
            const auto& w = info.wind_layers[i];
            if (!std::isfinite(w.alt_msl) || !std::isfinite(w.speed) || !std::isfinite(w.direction)) continue;
            if (w.alt_msl < 0.0f || w.alt_msl > 30000.0f) continue;
            if (w.speed < 0.0f || w.direction < 0.0f) continue;
            layers[n].alt = (double)w.alt_msl;
            layers[n].spd = (double)w.speed;
            layers[n].dir = (double)w.direction;
            n++;
        }
        for (int i = 1; i < n; ++i) {
            Layer key = layers[i];
            int j = i - 1;
            while (j >= 0 && layers[j].alt > key.alt) { layers[j + 1] = layers[j]; --j; }
            layers[j + 1] = key;
        }
        if (n > 0) {
            if (targetAltM <= layers[0].alt) {
                outDir = layers[0].dir;
                outSpdMs = layers[0].spd;
                return true;
            }
            if (targetAltM >= layers[n - 1].alt) {
                outDir = layers[n - 1].dir;
                outSpdMs = layers[n - 1].spd;
                return true;
            }
            for (int i = 1; i < n; ++i) {
                if (targetAltM <= layers[i].alt) {
                    double span = layers[i].alt - layers[i - 1].alt;
                    double t = span > 0.0 ? (targetAltM - layers[i - 1].alt) / span : 0.0;
                    constexpr double kPi = 3.14159265358979323846;
                    double d0 = layers[i - 1].dir * kPi / 180.0;
                    double d1 = layers[i].dir * kPi / 180.0;
                    double u0 = -layers[i - 1].spd * std::sin(d0), v0 = -layers[i - 1].spd * std::cos(d0);
                    double u1 = -layers[i].spd * std::sin(d1), v1 = -layers[i].spd * std::cos(d1);
                    double u = u0 + (u1 - u0) * t, v = v0 + (v1 - v0) * t;
                    outSpdMs = std::sqrt(u * u + v * v);
                    double dir = std::atan2(-u, -v) * 180.0 / kPi;
                    if (dir < 0.0) dir += 360.0;
                    outDir = dir;
                    return true;
                }
            }
        }
        if (std::isfinite(info.wind_dir_alt) && std::isfinite(info.wind_spd_alt) &&
            info.wind_spd_alt >= 0.0f && info.wind_dir_alt >= 0.0f) {
            outDir = info.wind_dir_alt;
            outSpdMs = info.wind_spd_alt;
            return true;
        }
        return false;
    };

    double infoDir = 0.0, infoSpdMs = 0.0;
    bool infoValid = extractInfoWind(aloft ? altitudeM : 0.0, infoDir, infoSpdMs);

    double dir = 0.0, spdMs = 0.0;
    bool valid = false;
    std::string metarText;
    if (aloft) {
        // Aloft wind: best available data at the requested altitude (no METAR fallback)
        if (infoValid) {
            dir = infoDir;
            spdMs = infoSpdMs;
            valid = true;
        }
    } else {
        // Use simulator output when detailed airport weather is available at this location
        if (detailed && infoValid) {
            dir = infoDir;
            spdMs = infoSpdMs;
            valid = true;
        }
        // Far airports: XPLMGetWeatherAtLocation only has best-effort data outside the local region,
        // so read the last-downloaded METAR wind group for the airport instead
        if (!icao.empty()) {
            XPLMFixedString150_t metar = {};
            XPLMGetMETARForAirport(icao.c_str(), &metar);
            metar.buffer[sizeof(metar.buffer) - 1] = '\0';
            metarText = metar.buffer;
            double mDir = 0.0, mSpdKt = 0.0;
            if (!valid && parseMetarWind(metar.buffer, mDir, mSpdKt)) {
                dir = mDir;
                spdMs = mSpdKt / 1.9438444924406;
                valid = true;
            }
        }
        if (!valid && infoValid) {
            dir = infoDir;
            spdMs = infoSpdMs;
            valid = true;
        }
    }

    double tempC = 0.0, isaDevC = 0.0;
    const double isaAltFt = aloft ? reqAltFt : 0.0;
    if (std::isfinite(info.temperature_alt)) {
        tempC = (double)info.temperature_alt;
        const double isaTemp = isaAltFt > 36089.0 ? -56.5 : (15.0 - 1.9812 * isaAltFt / 1000.0);
        isaDevC = tempC - isaTemp;
    }

    if (!std::isfinite(dir)) dir = 0.0;
    if (!std::isfinite(spdMs) || spdMs < 0.0) spdMs = 0.0;
    while (dir < 0.0) dir += 360.0;
    while (dir >= 360.0) dir -= 360.0;

    {
        std::lock_guard<std::mutex> lock(weatherMutex_);
        weatherResDir_ = dir;
        weatherResMetar_ = metarText;
        weatherResSpdKt_ = spdMs * 1.9438444924406;
        weatherResTempC_ = tempC;
        weatherResIsaDevC_ = isaDevC;
        weatherResValid_ = valid;
        weatherDone_ = true;
    }
    weatherCv_.notify_all();
#endif
}

void Plugin::update() {
    if (!enabled_) return;

    rayleighBriefInterceptTick();
    processWeatherRequest();

    if (mapBrowser_) {
        mapBrowser_->update();
    }

#ifdef BUILD_XPLM_PLUGIN
    // Aircraft position datarefs - read every frame
    static XPLMDataRef latRef = XPLMFindDataRef("sim/flightmodel/position/latitude");
    static XPLMDataRef lonRef = XPLMFindDataRef("sim/flightmodel/position/longitude");
    static XPLMDataRef psiRef = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    static XPLMDataRef spdRef = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    static XPLMDataRef altRef = XPLMFindDataRef("sim/flightmodel/position/elevation");
    static XPLMDataRef localTimeRef = XPLMFindDataRef("sim/time/local_time_sec");
    static XPLMDataRef zuluTimeRef = XPLMFindDataRef("sim/time/zulu_time_sec");
    static XPLMDataRef groundRef = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    static XPLMDataRef flightTimeRef = XPLMFindDataRef("sim/time/total_flight_time_sec");
    static XPLMDataRef beaconRef = XPLMFindDataRef("sim/cockpit/electrical/beacon_lights_on");
    if (!beaconRef) beaconRef = XPLMFindDataRef("sim/cockpit2/switches/beacon_on");

    if (latRef && lonRef) {
        acLat_ = XPLMGetDatad(latRef);
        acLon_ = XPLMGetDatad(lonRef);
        acHeading_ = psiRef ? XPLMGetDataf(psiRef) : 0.0;
        acSpeed_ = spdRef ? XPLMGetDataf(spdRef) : 0.0f;
        acAlt_ = altRef ? static_cast<float>(XPLMGetDatad(altRef)) : 0.0f;
    }
    simLocalTimeSec_ = localTimeRef ? (double)XPLMGetDataf(localTimeRef) : 0.0;
    simZuluTimeSec_ = zuluTimeRef ? (double)XPLMGetDataf(zuluTimeRef) : -1.0;
    acOnGround_ = groundRef ? XPLMGetDatai(groundRef) : -1;
    simFlightTimeSec_ = flightTimeRef ? (double)XPLMGetDataf(flightTimeRef) : 0.0;

    // Beacon light switch delimits flights: turning it on starts a fresh history record
    if (beaconRef) {
        int beacon = XPLMGetDatai(beaconRef) ? 1 : 0;
        if (lastBeaconOn_ == 0 && beacon == 1) {
            resetHistoryFile();
            FM_LOG("Flight history reset: beacon light switched on");
        }
        lastBeaconOn_ = beacon;
    }
    readTrafficTargets();
    writeHistoryPoint();
#endif
}

std::vector<Plugin::TrafficTarget> Plugin::getTrafficSnapshot() {
    std::lock_guard<std::mutex> lock(trafficMutex_);
    return traffic_;
}

void Plugin::readTrafficTargets() {
#ifdef BUILD_XPLM_PLUGIN
    auto now = std::chrono::steady_clock::now();
    if (lastTrafficRead_.time_since_epoch().count() != 0) {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastTrafficRead_).count();
        if (ms < 200) return;
    }
    lastTrafficRead_ = now;

    static XPLMDataRef modeSRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/modeS_id");
    static XPLMDataRef flightIdRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/flight_id");
    static XPLMDataRef icaoTypeRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/icao_type");
    static XPLMDataRef tcasLatRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/lat");
    static XPLMDataRef tcasLonRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/lon");
    static XPLMDataRef tcasEleRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/ele");
    static XPLMDataRef tcasPsiRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/psi");
    static XPLMDataRef tcasHpathRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/hpath");
    static XPLMDataRef vxRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/vx");
    static XPLMDataRef vyRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/vy");
    static XPLMDataRef vzRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/vz");
    static XPLMDataRef vsRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/vertical_speed");
    static XPLMDataRef tcasXRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/x");
    static XPLMDataRef tcasYRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/y");
    static XPLMDataRef tcasZRef = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/z");

    if (!modeSRef) return;
    const int kMaxTargets = 64;
    int count = XPLMGetDatavi(modeSRef, nullptr, 0, 0);
    if (count <= 0) {
        std::lock_guard<std::mutex> lock(trafficMutex_);
        traffic_.clear();
        return;
    }
    if (count > kMaxTargets) count = kMaxTargets;

    int modeS[kMaxTargets] = {};
    float lat[kMaxTargets] = {};
    float lon[kMaxTargets] = {};
    float ele[kMaxTargets] = {};
    float psi[kMaxTargets] = {};
    float hpath[kMaxTargets] = {};
    float vx[kMaxTargets] = {}, vy[kMaxTargets] = {}, vz[kMaxTargets] = {}, vs[kMaxTargets] = {};
    float px[kMaxTargets] = {};
    float py[kMaxTargets] = {};
    float pz[kMaxTargets] = {};
    XPLMGetDatavi(modeSRef, modeS, 0, count);
    if (tcasLatRef) XPLMGetDatavf(tcasLatRef, lat, 0, count);
    if (tcasLonRef) XPLMGetDatavf(tcasLonRef, lon, 0, count);
    if (tcasEleRef) XPLMGetDatavf(tcasEleRef, ele, 0, count);
    if (tcasPsiRef) XPLMGetDatavf(tcasPsiRef, psi, 0, count);
    if (tcasHpathRef) XPLMGetDatavf(tcasHpathRef, hpath, 0, count);
    if (vxRef) XPLMGetDatavf(vxRef, vx, 0, count);
    if (vzRef) XPLMGetDatavf(vzRef, vz, 0, count);
    const int vsCount = vsRef ? XPLMGetDatavf(vsRef, vs, 0, count) : 0;
    const int vyCount = vyRef ? XPLMGetDatavf(vyRef, vy, 0, count) : 0;
    if (tcasXRef) XPLMGetDatavf(tcasXRef, px, 0, count);
    if (tcasYRef) XPLMGetDatavf(tcasYRef, py, 0, count);
    if (tcasZRef) XPLMGetDatavf(tcasZRef, pz, 0, count);

    unsigned char flightBuf[512] = {};
    unsigned char icaoBuf[512] = {};
    int flightLen = flightIdRef ? XPLMGetDatab(flightIdRef, flightBuf, 0, (int)sizeof(flightBuf)) : 0;
    int icaoLen = icaoTypeRef ? XPLMGetDatab(icaoTypeRef, icaoBuf, 0, (int)sizeof(icaoBuf)) : 0;

    std::vector<TrafficTarget> next;
    next.reserve(16);
    for (int i = 1; i < count; ++i) {
        std::string callsign = readTcasString(flightBuf, flightLen, i);
        std::string icaoType = readTcasString(icaoBuf, icaoLen, i);
        int ms = modeS[i];
        if (ms == 0 && callsign.empty() && icaoType.empty()) continue;

        double la = (double)lat[i];
        double lo = (double)lon[i];
        double altM = (double)ele[i];
        bool posOk = std::isfinite(la) && std::isfinite(lo) && std::isfinite(altM) &&
                     la >= -90.0 && la <= 90.0 && lo >= -180.0 && lo <= 180.0;
        if (!posOk || (std::fabs(la) < 1e-6 && std::fabs(lo) < 1e-6)) {
            // Fallback: derive lat/lon/alt from local scene coordinates
            if (std::isfinite(px[i]) && std::isfinite(py[i]) && std::isfinite(pz[i]) &&
                (std::fabs(px[i]) > 0.01f || std::fabs(pz[i]) > 0.01f)) {
                double wl = 0.0, wn = 0.0, wa = 0.0;
                XPLMLocalToWorld((double)px[i], (double)py[i], (double)pz[i], &wl, &wn, &wa);
                if (std::isfinite(wl) && std::isfinite(wn) && wl >= -90.0 && wl <= 90.0 &&
                    wn >= -180.0 && wn <= 180.0) {
                    la = wl;
                    lo = wn;
                    altM = std::isfinite(wa) ? wa : 0.0;
                    posOk = true;
                }
            }
            if (!posOk) continue;
        }

        float h = std::isfinite(psi[i]) ? psi[i] : (std::isfinite(hpath[i]) ? hpath[i] : 0.0f);
        if (!std::isfinite(h)) h = 0.0f;
        while (h < 0.0f) h += 360.0f;
        while (h >= 360.0f) h -= 360.0f;

        TrafficTarget t;
        t.modeSCode = ms;
        t.callsign = callsign;
        t.icaoType = icaoType;
        t.lat = la;
        t.lon = lo;
        t.altFt = altM * 3.280839895;
        t.headingDeg = h;
        // V_msc includes vertical movement. Ground speed uses horizontal velocity only.
        const float horizontal = std::hypot(vx[i], vz[i]);
        t.speedKt = std::isfinite(horizontal) ? horizontal * 1.94384449f : 0.0f;
        t.relativeFt = (altM - acAlt_) * 3.280839895;
        t.distanceNm = NavDataService::haversine(acLat_, acLon_, la, lo);
        if (i < vsCount && std::isfinite(vs[i])) {
            t.verticalFpm = vs[i];
            t.hasVerticalSpeed = true;
        } else if (i < vyCount && std::isfinite(vy[i])) {
            t.verticalFpm = vy[i] * 196.850394f;
            t.hasVerticalSpeed = true;
        }
        next.push_back(std::move(t));
    }

    std::lock_guard<std::mutex> lock(trafficMutex_);
    traffic_.swap(next);
#endif
}

void Plugin::resetHistoryFile() {
    historyFile_.close();
    historyFile_.open(historyDir_ + "/flyhistory.txt", std::ios::out | std::ios::trunc);
    if (historyFile_.is_open()) {
        historyFile_ << "# timestamp, lat, lon, altitude_m, heading_deg, groundspeed_mps\n";
        historyFile_.flush();
    }
    hasLastHistoryPoint_ = false;
}

void Plugin::writeHistoryPoint() {
#ifdef BUILD_XPLM_PLUGIN
    if (!historyFile_.is_open()) return;
    auto now = std::chrono::steady_clock::now();
    if (lastHistoryWrite_.time_since_epoch().count() != 0) {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastHistoryWrite_).count();
        if (ms < 1000) return;
    }
    if (std::abs(acLat_) < 0.0001 && std::abs(acLon_) < 0.0001) return;

    lastHistoryWrite_ = now;
    std::time_t t = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char tbuf[32];
    std::strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", &tmBuf);
    char line[256];
    std::snprintf(line, sizeof(line), "%s, %.6f, %.6f, %.1f, %.1f, %.1f\n",
                  tbuf, acLat_, acLon_, (double)acAlt_,
                  (double)acHeading_, (double)acSpeed_);
    historyFile_ << line;
    historyFile_.flush();
    hasLastHistoryPoint_ = true;
    lastHistoryLat_ = acLat_;
    lastHistoryLon_ = acLon_;
#endif
}

} // namespace flightmap

// ========== XPLM Entry Points ==========

#ifdef BUILD_XPLM_PLUGIN

using namespace flightmap;

static Plugin* gPlugin = nullptr;

// Flight loop callback for per-frame updates
static float flightLoopCallback(float elapsedMe, float elapsedSim, int counter, void* refcon) {
    auto* plugin = static_cast<Plugin*>(refcon);
    if (plugin) plugin->update();
    return 0.033f; // ~30 fps callback interval
}

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDesc) {
    std::strcpy(outName, "FlightMap V2.0.0");
    std::strcpy(outSig, "Rayleigh.flightmap");
    std::strcpy(outDesc, "FlightMap - Taxi Map, Navigation, Route ,Dispatch & FMS Export");

    gPlugin = new Plugin();
    char pluginPath[512] = {};
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, pluginPath, nullptr, nullptr);
    gPlugin->start(pluginPath);

    return 1;
}

PLUGIN_API void XPluginStop(void) {
    if (gPlugin) {
        gPlugin->stop();
        delete gPlugin;
        gPlugin = nullptr;
    }
}

PLUGIN_API int XPluginEnable(void) {
    if (!gPlugin) return 0;
    bool ok = gPlugin->enable();

    // Register flight loop callback for per-frame updates
    if (ok) {
        XPLMRegisterFlightLoopCallback(flightLoopCallback, 0.033f, gPlugin);
    }

    return ok ? 1 : 0;
}

PLUGIN_API void XPluginDisable(void) {
    if (gPlugin) {
        // Unregister flight loop
        XPLMUnregisterFlightLoopCallback(flightLoopCallback, gPlugin);
        gPlugin->disable();
    }
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int msg, void* param) {
    (void)from;
    (void)msg;
    (void)param;
}

#endif // BUILD_XPLM_PLUGIN

// ========== DllMain ==========

#ifdef _WIN32
#include <windows.h>

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
    (void)hModule;
    (void)reason;
    (void)lpReserved;
    return TRUE;
}

#endif
