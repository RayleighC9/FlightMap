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
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <tuple>
#include <mutex>
#include <functional>
#include <memory>
#include "nav/BriefingData.h"

#ifdef _MSC_VER
#pragma warning(disable: 4819)  // suppress codepage warning for UTF-8
#endif

namespace flightmap {

// ============ Data Structures (aligned with app.py) ============

/// FIX waypoint record
struct FixRecord {
    double lat = 0.0;
    double lon = 0.0;
};

/// Navaid record
struct NavRecord {
    double lat = 0.0;
    double lon = 0.0;
    std::string navType;  // "2"=VOR, "3"=VOR/DME, "4"=DME, "5"=NDB
};

/// Airway edge (aligned with earth_awy.dat)
struct AirwayEdge {
    std::string toFix;
    std::string airway;
    double distanceNm = 0.0;
    int level = 0;  // 1 = low altitude, 2 = high altitude, 0 = unknown
};

/// Waypoint (for route output / API return, aligned with app.py)
struct FixLimits { int minFt = 0, maxFt = 0, minKt = 0, maxKt = 0; };

struct Waypoint {
    std::string type;     // "1"=airport, "2"=VOR, "3"=VOR/DME, "11"=FIX
    std::string name;
    std::string airway;   // "ADEP", "ADES", "DRCT", or airway name
    double lat = 0.0;
    double lon = 0.0;
    std::string section;  // "DEP","SID","ENR","STAR","APP","ARR"
    FixLimits limits;
};

/// One CIFP procedure leg (SID/STAR/APPCH)
struct ProcedureLeg {
    int seq = 0;
    std::string routeType;   // CIFP column 1
    std::string transition;  // CIFP column 3 (runway, transition fix, empty/ALL)
    std::string fix;         // CIFP column 4
    std::string fixRegion;   // CIFP column 5 (e.g. ZS, ZG, ZP)
    std::string fixSection;  // CIFP column 6 (P=terminal, D=navaid, E=enroute fix)
    FixLimits limits;
    std::string pathTerm;    // CIFP column 11 (IF/TF/CF/...)
};

/// Procedure fix with region/section info used for coordinate resolution
struct ProcedureFix {
    std::string name;
    std::string region;
    std::string section;
    FixLimits limits;
};

/// Airport CIFP parsed data
struct CifpAirportData {
    int transitionFt = 0, transitionLevelFt = 0;
    std::vector<std::string> runways;
    std::unordered_map<std::string, std::vector<std::string>> sids;
    std::unordered_map<std::string, std::vector<std::string>> stars;
    std::unordered_map<std::string, std::vector<std::string>> approaches;
    std::unordered_map<std::string, std::string> sidTransitions;
    std::unordered_map<std::string, std::string> starTransitions;
    std::unordered_map<std::string, std::vector<std::string>> appTransitions;
    std::unordered_map<std::string, std::vector<ProcedureLeg>> sidLegs;
    std::unordered_map<std::string, std::vector<ProcedureLeg>> starLegs;
    std::unordered_map<std::string, std::vector<ProcedureLeg>> appLegs;
    std::unordered_map<std::string, std::pair<double, double>> runwayCoords;
    double lat = 0.0;
    double lon = 0.0;
};

/// Route planning parameters
struct RouteParams {
    std::string dep;
    std::string arr;
    std::string sid;
    std::string star;
    std::string rwyDep;
    std::string rwyArr;
    std::string app;
    std::string appTrans;
    std::string routeType;  // "high" or "low"
    std::string via;        // explicit enroute fixes and directed airways
    std::string join;       // published route with an open origin/destination side
};

/// FMS export parameters
struct FmsExportParams {
    std::vector<Waypoint> waypoints;
    std::string dep;
    std::string arr;
    std::string cycle;
    std::string depRwy;
    std::string arrRwy;
    std::string sid;
    std::string star;
};

/// Alternate route planning parameters (missed approach -> alternate airport approach)
struct AlternateRouteParams {
    std::string from;       // primary destination airport (missed approach origin)
    std::string alternate;  // alternate airport
    std::string runway;     // selected arrival runway at from (RWxx or xx)
    std::string approach;   // optional selected approach at from
    std::string routeType;  // "high" or "low"
    std::vector<std::string> allowedRunways; // empty for a manually selected airport
};

struct AlternateRouteResult {
    std::string from;
    std::string alternate;
    std::string missedRunway;
    std::string missedApproach;
    std::string alternateRunway;
    std::string alternateApproach;
    std::string alternateStar;
    bool connected = false;
    double distanceNm = 0.0;
    std::vector<Waypoint> waypoints;
};

/**
 * NavDataService - Thread-safe singleton nav data service.
 *
 * Fully aligned with app.py logic for:
 * - earth_fix.dat / earth_nav.dat / earth_awy.dat parsing
 * - CIFP procedural data parsing
 * - Dijkstra shortest-path route finding
 * - FMS file export
 */
class NavDataService {
public:
    static NavDataService& instance();

    // ========== Data Loading ==========
    void loadFixData(const std::string& filepath);
    void loadNavData(const std::string& filepath);
    void loadAirwayData(const std::string& filepath);
    void loadCycleInfo(const std::string& filepath);
    void loadCifpData(const std::string& cifpDir);
    bool loadSingleAirport(const std::string& icao, const std::string& cifpDir);
    const BriefingData& briefing() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return briefing_; }
    void loadAll(const std::string& customDataPath);

    // ========== Path Accessors ==========
    const std::string& customDataPath() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return customDataPath_; }
    const std::string& fmsOutputPath() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return fmsOutputPath_; }
    void setFmsOutputPath(const std::string& p) { std::lock_guard<std::recursive_mutex> lock(mutex_); fmsOutputPath_ = p; }

    // ========== Query API ==========
    CifpAirportData* getAirportInfo(const std::string& icao);
    bool getFixCoord(const std::string& name, double& lat, double& lon) const;
    bool getNavCoord(const std::string& name, double& lat, double& lon, std::string& navType) const;
    bool getCoord(const std::string& name, double& lat, double& lon) const;
    bool getCoordForAirport(const std::string& name, const std::string& icao,
                            double& lat, double& lon) const;
    bool getCoordForLeg(const std::string& name, const std::string& region,
                        const std::string& section, const std::string& icao,
                        double& lat, double& lon) const;
    const std::string& getCycle() const { return cycleInfo_; }

    // ========== Route Planning (aligned with app.py /api/route) ==========
    struct SelectedProcedures { std::string sid, star; };
    struct RouteOption {
        SelectedProcedures procedures;
        std::vector<Waypoint> waypoints;
    };
    std::vector<Waypoint> buildFullRoute(const RouteParams& params, std::string& errorOut,
                                         SelectedProcedures* selected = nullptr,
                                         std::vector<RouteOption>* alternatives = nullptr);
    bool buildAlternateRoute(const AlternateRouteParams& params, AlternateRouteResult& result, std::string& errorOut);

    // ========== FMS Export (aligned with app.py /api/export_fms) ==========
    std::string exportFmsPlan(const FmsExportParams& params, std::string& errorOut);
    bool exportFmsToFile(const FmsExportParams& params, const std::string& outputDir, std::string& errorOut);

    // ========== Utility ==========
    static double haversine(double lat1, double lon1, double lat2, double lon2);

    // ========== FMS plans folder ==========
    std::vector<std::string> listFmsFiles() const;
    bool readFmsFile(const std::string& filename, std::string& content) const;

    // ========== Stats ==========
    size_t fixCount() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return fixDb_.size(); }
    size_t navCount() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return navDb_.size(); }
    size_t airwayNodeCount() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return airwayGraph_.size(); }
    size_t airportCount() const { std::lock_guard<std::recursive_mutex> lock(mutex_); return airportCache_.size(); }

private:
    NavDataService() = default;
    ~NavDataService() = default;
    NavDataService(const NavDataService&) = delete;
    NavDataService& operator=(const NavDataService&) = delete;

    // ========== Internal Data ==========
    mutable std::recursive_mutex mutex_;

    std::unordered_map<std::string, FixRecord> fixDb_;
    std::unordered_map<std::string, NavRecord> navDb_;
    std::unordered_map<std::string, std::pair<double, double>> terminalFixDb_;  // "ICAO/NAME" -> (lat, lon)
    std::unordered_map<std::string, std::pair<double, double>> fixRegionDb_;    // "NAME|REGION" -> (lat, lon)
    struct NavRegionRecord {
        double lat = 0.0;
        double lon = 0.0;
        std::string navType;
    };
    std::unordered_map<std::string, NavRegionRecord> navRegionDb_;              // "NAME|REGION" -> record
    std::unordered_map<std::string, std::vector<AirwayEdge>> airwayGraph_;
    std::unordered_map<std::string, std::pair<double, double>> graphNodeCoords_; // "NAME|REGION|TYPE" -> (lat, lon)
    std::unordered_map<std::string, std::vector<std::string>> nodesByName_;      // NAME -> graph node keys
    std::unordered_map<std::string, CifpAirportData> airportCache_;
    std::string cycleInfo_ = "2606";
    BriefingData briefing_;
    std::string customDataPath_;
    std::string fmsOutputPath_;

    // ========== Internal Methods ==========
    bool parseCifpFile(const std::string& filepath, CifpAirportData& out);
    using TerminalCosts = std::unordered_map<std::string, double>;
    using RouteEdges = std::vector<std::tuple<std::string, std::string, std::string>>;
    bool shortestConnection(const TerminalCosts& starts, const TerminalCosts& ends,
                            const std::string& routeType, RouteEdges& edges,
                            std::string& start, std::string& end, int* usedLevel = nullptr,
                            const std::string& onlyAirway = {});
    bool expandVia(const RouteParams& params, double lat, double lon,
                   std::vector<Waypoint>& points, std::string& error);
    bool findRouteInternal(const std::string& startFix, const std::string& endFix,
                   std::vector<std::tuple<std::string, std::string, std::string>>& pathEdges,
                   const std::string& routeType = "");

    bool lookupAirwayNodeCoord(const std::string& name, const std::string& region,
                               const std::string& type, double& lat, double& lon) const;
    std::string resolveGraphNode(const std::string& name, double expectLat, double expectLon) const;
    std::string findNearestGraphNode(double lat, double lon, double maxDistNm) const;
    bool getGraphNodeCoord(const std::string& key, double& lat, double& lon) const;
    std::string getWaypointTypeFromNodeKey(const std::string& key) const;
    std::string getWaypointTypeForLeg(const std::string& name, const std::string& region,
                                      const std::string& section) const;

    // Assemble ordered fix identifiers for a procedure from parsed CIFP legs
    static std::vector<ProcedureFix> buildSidSequence(const CifpAirportData* data,
                                                      const std::string& sid,
                                                      const std::string& rwy);
    static std::vector<ProcedureFix> buildStarSequence(const CifpAirportData* data,
                                                       const std::string& star,
                                                       const std::string& rwy);
    static std::vector<ProcedureFix> buildAppSequence(const CifpAirportData* data,
                                                      const std::string& app,
                                                      const std::string& appTrans,
                                                      const std::string& rwy);

    std::string detectSidTransition(const std::string& dep, const std::string& sid,
                                    const CifpAirportData* depData);
    std::string detectStarTransition(const std::string& arr, const std::string& star,
                                     const CifpAirportData* arrData);
    std::string getWaypointType(const std::string& name) const;
    std::string cleanRwy(const std::string& rwy);

    struct FallbackEntry {
        std::string airport;
        std::string procedure;
        std::string transition;
    };
    static const FallbackEntry kSidFallbackTable[];
    static const FallbackEntry kStarFallbackTable[];

    static std::string lookupFallback(const FallbackEntry table[], const std::string& airport,
                                      const std::string& procedure);
};

} // namespace flightmap
