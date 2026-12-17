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

#include <string>
#include <functional>
#include <unordered_map>
#include <memory>
#include <vector>

#include "nav/NavDataService.h"

namespace flightmap {

/**
 * @brief JS ↔ C++ 
 *
 *  CEF CefMessageRouter  RPC 
 * JS  window.cefQuery C++ 
 *
 *  Flask API 
 * - getAirport(icao)  ↔ /api/airport/<icao>
 * - findRoute(params) ↔ /api/route
 * - exportFms(params) ↔ /api/export_fms
 * - getCycle()        → 
 */
class JsBridge {
public:
    JsBridge();
    ~JsBridge();

    using RequestHandler = std::function<std::string(const std::string&)>;

    /**
     * @brief  API 
     *
     *  Flask 
     * - "getAirport" → handleGetAirport
     * - "findRoute"  → handleFindRoute
     * - "exportFms"  → handleExportFms
     * - "getCycle"   → handleGetCycle
     */
    void registerHandlers();

    /**
     * @brief  JS 
     * @param requestJson  JSON 
     * @return  JSON 
     *
     * : { "action": "getAirport", "params": { "icao": "ZBAA" } }
     * : { "success": true, "data": ... }  { "success": false, "error": "..." }
     */
    std::string handleRequest(const std::string& requestJson);

    /**
     * @brief 
     */
    void registerHandler(const std::string& action, RequestHandler handler);

    /**
     * @brief  JS 
     * @param lat 
     * @param lon 
     * @param heading 
     * @param speed 
     * @param altitude 
     *
     *  CEF ExecuteJavascript 
     *  JS: window.onAircraftPosition(lat, lon, heading, speed, altitude)
     * : 10Hz
     */
    void pushAircraftPosition(double lat, double lon, double heading,
                               double speed, double altitude);

    using JsExecutor = std::function<void(const std::string&)>;
    void setJsExecutor(JsExecutor executor) { jsExecutor_ = executor; }

    static std::string handleGetAirport(NavDataService& nav, const std::string& params);
    static std::string handleFindRoute(NavDataService& nav, const std::string& params);
    static std::string handleExportFms(NavDataService& nav, const std::string& params);
    static std::string handleGetCycle(NavDataService& nav, const std::string& params);

private:
    std::unordered_map<std::string, RequestHandler> handlers_;
    JsExecutor jsExecutor_;

    void* messageRouter_ = nullptr;

    double lastPositionPushTime_ = 0.0;
    static constexpr double kPositionPushInterval = 0.1; // 10Hz
};

} // namespace flightmap
