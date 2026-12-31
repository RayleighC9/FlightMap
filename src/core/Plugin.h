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

#pragma once

#ifdef _MSC_VER
#pragma warning(disable: 4819)
#endif

#include <string>
#include <vector>
#include <memory>
#include <fstream>
#include <chrono>
#include <atomic>
#include <mutex>
#include <condition_variable>

// XPLM type forward declarations for stub builds
#if defined(BUILD_XPLM_PLUGIN) || defined(NAVDATA_STATIC_LIB)
// Using standard types when XPLM or static lib
#endif

namespace flightmap {

class MapBrowser;
class HttpServer;
class JsBridge;

/**
 * Plugin core manager.
 * Manages plugin lifecycle, global state, and module coordination.
 */
class Plugin {
public:
    Plugin();
    ~Plugin();

    // Lifecycle (called by XPluginStart/Stop/Enable/Disable)
    bool start(const char* pluginPath);
    void stop();
    bool enable();
    void disable();

    // Path accessors
    const std::string& pluginPath() const { return pluginPath_; }
    const std::string& xplanePath() const { return xplanePath_; }
    const std::string& customDataPath() const { return customDataPath_; }

    // Singleton
    static Plugin* instance() { return instance_; }

    // Aircraft position (updated every frame, read by HTTP /api/aircraft)
    double acLat_ = 0, acLon_ = 0, acHeading_ = 0;
    float acSpeed_ = 0, acAlt_ = 0;
    double simLocalTimeSec_ = 0;
    std::atomic<double> simZuluTimeSec_{-1.0};
    std::atomic<int> acOnGround_{-1};
    int beaconOn() const { return lastBeaconOn_.load(); }
    double simFlightTimeSec_ = 0;   // sim/time/total_flight_time_sec

    // Other aircraft (X-Plane TCAS target datarefs, including AI/multiplayer and TCAS-override traffic)
    struct TrafficTarget {
        int modeSCode = 0;
        std::string callsign;
        std::string icaoType;
        double lat = 0.0;
        double lon = 0.0;
        double altFt = 0.0;
        float headingDeg = 0.0f;
        float speedKt = 0.0f;
        double relativeFt = 0.0;
        double distanceNm = 0.0;
        float verticalFpm = 0.0f;
        bool hasVerticalSpeed = false;
    };
    std::vector<TrafficTarget> getTrafficSnapshot();

    // Wind at a location (waits for the main-thread flight loop to query X-Plane weather)
    struct WindInfo {
        std::string metar;
        double windDirDeg = 0.0;   // direction the wind comes from (true)
        double windSpeedKt = 0.0;
        double tempC = 0.0;
        double isaDevC = 0.0;
        bool valid = false;
    };
    WindInfo getWeatherAt(double lat, double lon, const std::string& icao = "", double altitudeFt = 0.0);

    std::vector<float> sceneryValues(const std::vector<std::pair<double, double>>& points, bool terrain);

    // Per-frame update
    void update();

    // Menu callback
    void toggleMapWindow();

    // Menu ID
    void* menuId() const { return menuId_; }

    // HTTP server port setting (persisted in plugin root)
    int httpPort() const { return httpPort_; }
    bool saveHttpPort(int port);
    void restartHttpServer();

    // RayleighBrief request interception (persisted in plugin root)
    bool rayleighBriefInterceptEnabled() const { return rayleighBriefInterceptEnabled_; }
    void setRayleighBriefInterceptEnabled(bool enabled);

    std::string historyFilePath() const { return historyDir_ + "/flyhistory.txt"; }

private:
    static Plugin* instance_;

    std::string pluginPath_;
    std::string xplanePath_;
    std::string customDataPath_;
    std::string fmsOutputPath_;

    bool enabled_ = false;

    void resolvePaths();

    // Map browser window
    std::unique_ptr<MapBrowser> mapBrowser_;

    // HTTP server for JS bridge (always-on while plugin is enabled)
    std::unique_ptr<HttpServer> httpServer_;

    // JS bridge (shared between HTTP server and CEF message router)
    std::unique_ptr<JsBridge> jsBridge_;

    // X-Plane menu
    void* menuId_ = nullptr;
    int menuItemIdx_ = -1;

    // Web root path for embedded web server
    std::string webRootPath_;
    int httpPort_ = 15000;
    bool rayleighBriefInterceptEnabled_ = false;

    // Flight position history log (plugin_dir/../flyhistory/flyhistory.txt)
    std::string historyDir_;
    std::ofstream historyFile_;
    std::chrono::steady_clock::time_point lastHistoryWrite_{};
    bool hasLastHistoryPoint_ = false;
    double lastHistoryLat_ = 0.0;
    double lastHistoryLon_ = 0.0;
    std::atomic<int> lastBeaconOn_{-1}; // -1 = uninitialized, 0 = off, 1 = on
    void writeHistoryPoint();
    void resetHistoryFile();

    void readTrafficTargets();
    std::mutex trafficMutex_;
    std::vector<TrafficTarget> traffic_;
    std::chrono::steady_clock::time_point lastTrafficRead_{};

    // Weather request hand-off between HTTP thread and main-thread flight loop
    void processWeatherRequest();
    bool startHttpServerWithFallback(int preferredPort);
    int httpActivePort_ = 15000;
    std::vector<std::pair<double, double>> variationPoints_;
    bool terrainRequested_ = false;
    std::vector<float> variations_;
    std::mutex weatherMutex_;
    std::condition_variable weatherCv_;
    bool weatherPending_ = false;
    bool weatherDone_ = false;
    bool weatherResValid_ = false;
    double weatherReqLat_ = 0.0;
    double weatherReqLon_ = 0.0;
    double weatherReqAltFt_ = 0.0;
    std::string weatherReqIcao_;
    std::string weatherResMetar_;
    double weatherResDir_ = 0.0;
    double weatherResSpdKt_ = 0.0;
    double weatherResTempC_ = 0.0;
    double weatherResIsaDevC_ = 0.0;
};

} // namespace flightmap
