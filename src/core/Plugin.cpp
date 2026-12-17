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
#endif

#include <cmath>
#include <chrono>
#include <ctime>
#include <cstdio>

namespace flightmap {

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

void Plugin::restartHttpServer() {
    int newPort = httpPort_;
    if (httpServer_) {
        httpServer_->stop();
        httpServer_.reset();
    }
    if (!jsBridge_) jsBridge_ = std::make_unique<JsBridge>();
    httpServer_ = std::make_unique<HttpServer>();
    if (!httpServer_->start(newPort, webRootPath_, jsBridge_.get())) {
        FM_LOG("HTTP server restart failed on port %d", newPort);
    } else {
        FM_LOG("HTTP server restarted on port %d", newPort);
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

    // Position history log (columns: timestamp, lat, lon, altitude_m, heading_deg, groundspeed_mps)
    bool historyIsNew = true;
    {
        std::ifstream chk(historyDir_ + "/flyhistory.txt");
        historyIsNew = !chk.good();
    }
    historyFile_.open(historyDir_ + "/flyhistory.txt", std::ios::app);
    if (historyFile_.is_open()) {
        if (historyIsNew) {
            historyFile_ << "# timestamp, lat, lon, altitude_m, heading_deg, groundspeed_mps\n";
        }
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
    httpServer_ = std::make_unique<HttpServer>();
    if (!httpServer_->start(httpPort_, webRootPath_, jsBridge_.get())) {
        FM_LOG("HTTP server start failed!");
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
        mapBrowser_->setHttpPort(httpPort_);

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

Plugin::WindInfo Plugin::getWeatherAt(double lat, double lon) {
    WindInfo out;
#ifdef BUILD_XPLM_PLUGIN
    if (!enabled_) return out;

    std::unique_lock<std::mutex> lock(weatherMutex_);
    weatherReqLat_ = lat;
    weatherReqLon_ = lon;
    weatherDone_ = false;
    weatherPending_ = true;
    weatherCv_.notify_all();

    if (!weatherCv_.wait_for(lock, std::chrono::milliseconds(600),
                             [this] { return weatherDone_ || !enabled_; })) {
        return out;
    }
    if (!weatherDone_) return out;

    out.windDirDeg = weatherResDir_;
    out.windSpeedKt = weatherResSpdKt_;
    out.valid = weatherResValid_;
#else
    (void)lat; (void)lon;
#endif
    return out;
}

void Plugin::processWeatherRequest() {
#ifdef BUILD_XPLM_PLUGIN
    double lat = 0.0, lon = 0.0;
    {
        std::lock_guard<std::mutex> lock(weatherMutex_);
        if (!weatherPending_) return;
        lat = weatherReqLat_;
        lon = weatherReqLon_;
        weatherPending_ = false;
    }

    XPLMWeatherInfo_t info = {};
    info.structSize = sizeof(info);
    XPLMGetWeatherAtLocation(lat, lon, 0.0, &info);

    double dir = info.wind_dir_alt;
    double spdMs = info.wind_spd_alt;
    bool valid = std::isfinite(dir) && std::isfinite(spdMs) && spdMs >= 0.0f;
    if (!valid) {
        for (int i = 0; i < XPLM_NUM_WIND_LAYERS; ++i) {
            const auto& w = info.wind_layers[i];
            if (std::isfinite(w.direction) && std::isfinite(w.speed) &&
                w.speed >= 0.0f && w.direction >= 0.0f) {
                dir = w.direction;
                spdMs = w.speed;
                valid = true;
                break;
            }
        }
    }
    if (!std::isfinite(dir)) dir = 0.0;
    if (!std::isfinite(spdMs) || spdMs < 0.0) spdMs = 0.0;
    while (dir < 0.0) dir += 360.0;
    while (dir >= 360.0) dir -= 360.0;

    {
        std::lock_guard<std::mutex> lock(weatherMutex_);
        weatherResDir_ = dir;
        weatherResSpdKt_ = spdMs * 1.9438444924406;
        weatherResValid_ = valid;
        weatherDone_ = true;
    }
    weatherCv_.notify_all();
#endif
}

void Plugin::update() {
    if (!enabled_) return;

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

    if (latRef && lonRef) {
        acLat_ = XPLMGetDatad(latRef);
        acLon_ = XPLMGetDatad(lonRef);
        acHeading_ = psiRef ? XPLMGetDataf(psiRef) : 0.0;
        acSpeed_ = spdRef ? XPLMGetDataf(spdRef) : 0.0f;
        acAlt_ = altRef ? XPLMGetDataf(altRef) : 0.0f;
    }
    simLocalTimeSec_ = localTimeRef ? (double)XPLMGetDataf(localTimeRef) : 0.0;
    writeHistoryPoint();
#endif
}

void Plugin::writeHistoryPoint() {
#ifdef BUILD_XPLM_PLUGIN
    if (!historyFile_.is_open()) return;
    auto now = std::chrono::steady_clock::now();
    if (lastHistoryWrite_.time_since_epoch().count() != 0) {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastHistoryWrite_).count();
        if (ms < 1000) return;
    }
    lastHistoryWrite_ = now;
    if (std::abs(acLat_) < 0.0001 && std::abs(acLon_) < 0.0001) return;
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
    std::strcpy(outName, "FlightMap");
    std::strcpy(outSig, "Rayleigh.flightmap.xplane12");
    std::strcpy(outDesc, "FlightMap - Taxi Map, Navigation, Route Planning & FMS Export");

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
