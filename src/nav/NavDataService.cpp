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

#ifdef _MSC_VER
#pragma warning(disable: 4819)
#define _USE_MATH_DEFINES
#endif

#include "nav/NavDataService.h"
#include "nav/CifpParser.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <iostream>
#include <regex>
#include <queue>
#include <set>
#include <tuple>
#include <cstring>
#include <filesystem>

namespace flightmap {

namespace {

std::string trimStr(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string upperStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), ::toupper);
    return s;
}

void sortLegsBySeq(std::vector<ProcedureLeg>& legs) {
    std::stable_sort(legs.begin(), legs.end(),
                     [](const ProcedureLeg& a, const ProcedureLeg& b) { return a.seq < b.seq; });
}

std::string legTransitionUpper(const ProcedureLeg& leg) {
    return upperStr(trimStr(leg.transition));
}

// X-Plane 1100 text files use single-letter/short header and footer lines.
// Match them exactly so data rows starting with letters (e.g. fix "IRTAT") aren't skipped.
bool isNavFileHeader(const std::string& line) {
    return line.empty() || line[0] == '#' ||
           line == "I" || line == "99" ||
           line.compare(0, 5, "1100 ") == 0 ||
           line.compare(0, 5, "1200 ") == 0;
}

// ARINC runway suffix "B" means both parallel runways (e.g. RW18B matches RW18L/RW18R)
bool runwayTransitionMatches(const std::string& transition, const std::string& rwy) {
    if (transition.empty() || rwy.empty()) return false;
    if (transition == rwy) return true;
    if (transition.size() == rwy.size() && transition.size() >= 4) {
        if (transition.compare(0, transition.size() - 1, rwy, 0, rwy.size() - 1) == 0) {
            char tc = transition.back();
            char rc = rwy.back();
            if (tc == 'B' && (rc == 'L' || rc == 'R' || rc == 'C')) return true;
            if (rc == 'B' && (tc == 'L' || tc == 'R' || tc == 'C')) return true;
        }
    }
    if (transition.size() == rwy.size() + 1 && transition.back() == 'B' &&
        transition.compare(0, rwy.size(), rwy) == 0) {
        return true;
    }
    if (rwy.size() == transition.size() + 1 && rwy.back() == 'B' &&
        rwy.compare(0, transition.size(), transition) == 0) {
        return true;
    }
    return false;
}

bool isRunwayFixName(const std::string& fix) {
    std::string f = upperStr(fix);
    return std::regex_match(f, std::regex("^RW\\d+[LRC]?$"));
}

bool isApproachEndName(const std::string& fix) {
    std::string f = upperStr(fix);
    return std::regex_match(f, std::regex("^(RW\\d+[LRC]?|MD\\d+[LRC]?)$"));
}

std::string nodeKey(const std::string& name, const std::string& region, const std::string& type) {
    return upperStr(trimStr(name)) + "|" + upperStr(trimStr(region)) + "|" + trimStr(type);
}

std::string nodeNameFromKey(const std::string& key) {
    size_t p = key.find('|');
    return p == std::string::npos ? key : key.substr(0, p);
}

std::string nodeRegionFromKey(const std::string& key) {
    size_t p = key.find('|');
    if (p == std::string::npos) return "";
    size_t q = key.find('|', p + 1);
    return q == std::string::npos ? key.substr(p + 1) : key.substr(p + 1, q - p - 1);
}

std::string nodeTypeFromKey(const std::string& key) {
    size_t q = key.rfind('|');
    return q == std::string::npos ? "" : key.substr(q + 1);
}

std::string mapNavTypeStr(const std::string& nt) {
    if (nt == "2" || nt == "3" || nt == "4") return nt;
    if (nt == "5" || nt == "6" || nt == "7" || nt == "8") return "3";
    return "11";
}

std::vector<ProcedureFix> extractFixes(const std::vector<ProcedureLeg>& legs) {
    std::vector<ProcedureFix> out;
    for (const auto& leg : legs) {
        ProcedureFix f;
        f.name = upperStr(trimStr(leg.fix));
        if (f.name.empty()) continue;
        f.region = upperStr(trimStr(leg.fixRegion));
        f.section = upperStr(trimStr(leg.fixSection));
        if (!out.empty() && out.back().name == f.name &&
            (out.back().region.empty() || f.region.empty() || out.back().region == f.region)) {
            continue;
        }
        out.push_back(f);
    }
    return out;
}

} // namespace

  // utility

double NavDataService::haversine(double lat1, double lon1, double lat2, double lon2) {
    const double R = 3440.065;
    const double phi1 = lat1 * M_PI / 180.0;
    const double phi2 = lat2 * M_PI / 180.0;
    const double dphi = (lat2 - lat1) * M_PI / 180.0;
    const double dlambda = (lon2 - lon1) * M_PI / 180.0;
    const double a = std::sin(dphi / 2.0) * std::sin(dphi / 2.0) +
                     std::cos(phi1) * std::cos(phi2) *
                     std::sin(dlambda / 2.0) * std::sin(dlambda / 2.0);
    const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
    return R * c;
}

std::string NavDataService::cleanRwy(const std::string& rwy) {
    std::string result = upperStr(trimStr(rwy));
    if (result.empty() || result == "DEFAULT") return "default";

    result.erase(std::remove(result.begin(), result.end(), ','), result.end());

    const char* prefixes[] = {"RWY", ":"};
    for (const char* p : prefixes) {
        size_t pos = result.find(p);
        while (pos != std::string::npos) {
            result.erase(pos, strlen(p));
            pos = result.find(p);
        }
    }
    if (result.size() > 2 && result.compare(0, 2, "RW") == 0) {
        result = result.substr(2);
    }
    if (result.empty()) return "default";
    // Normalize CIFP runway designator form: "07" -> "RW07"
    if (std::isdigit(static_cast<unsigned char>(result[0]))) {
        result = "RW" + result;
    }
    return result;
}



const NavDataService::FallbackEntry NavDataService::kSidFallbackTable[] = {
    {"ZBAA", "ELKU2G", "ELKUR"},
    {"ZSSS", "SAS2G", "SASAN"},
    {"ZSSS", "ADBAS8", "ADBAS"},
    {"ZSSS", "ANDZ", "AND"},
    {"ZSPD", "AND1G", "AND"},
    {"ZGGG", "YIN1G", "YIN"},
    {"", "", ""}
};

const NavDataService::FallbackEntry NavDataService::kStarFallbackTable[] = {
    {"ZSSS", "SASANT", "SASAN"},
    {"ZSSS", "PIMOS", "PIMOS"},
    {"ZSSS", "NIXON", "NIXON"},
    {"ZBAA", "ELK1G", "ELKUR"},
    {"ZBAA", "DOX2G", "DOXAB"},
    {"ZSPD", "AND1G", "AND"},
    {"ZBAA", "DUGE5D", "DUGEB"},
    {"ZGGG", "YIN1G", "YIN"},
    {"", "", ""}
};

std::string NavDataService::lookupFallback(const FallbackEntry table[], const std::string& airport,
                                            const std::string& procedure) {
    for (int i = 0; !table[i].airport.empty(); ++i) {
        if (table[i].airport == airport && table[i].procedure == procedure) {
            return table[i].transition;
        }
    }
    return "";
}



NavDataService& NavDataService::instance() {
    static NavDataService inst;
    return inst;
}

  // loading

void NavDataService::loadFixData(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        std::cerr << "[FlightMap] FIX file not found: " << filepath << std::endl;
        return;
    }

    size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {

        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

  // aligned with app.py
        if (isNavFileHeader(line)) {
            continue;
        }

        std::istringstream iss(line);
        std::vector<std::string> parts;
        std::string part;
        while (iss >> part) {
            parts.push_back(part);
        }

        if (parts.size() >= 3) {
            try {
                double lat = std::stod(parts[0]);
                double lon = std::stod(parts[1]);
                std::string name = upperStr(parts[2]);

                std::lock_guard<std::recursive_mutex> lock(mutex_);
                fixDb_[name] = {lat, lon};
                // Terminal fixes are associated with an airport (enroute fixes carry "ENRT")
                if (parts.size() >= 4) {
                    std::string airport = upperStr(parts[3]);
                    if (!airport.empty() && airport != "ENRT") {
                        terminalFixDb_[airport + "/" + name] = {lat, lon};
                    }
                    if (parts.size() >= 5) {
                        std::string region = upperStr(parts[4]);
                        if (!region.empty()) {
                            fixRegionDb_[name + "|" + region] = {lat, lon};
                        }
                    }
                }
                count++;
            } catch (...) {
  // aligned with app.py
            }
        }
    }
    std::cerr << "[FlightMap] Loaded " << count << " FIX points" << std::endl;
}

void NavDataService::loadNavData(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        std::cerr << "[FlightMap] NAV file not found: " << filepath << std::endl;
        return;
    }

    size_t count = 0;
    std::string line;
    while (std::getline(file, line)) {
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

        if (isNavFileHeader(line)) {
            continue;
        }

        std::istringstream iss(line);
        std::vector<std::string> parts;
        std::string part;
        while (iss >> part) {
            parts.push_back(part);
        }

        if (parts.size() >= 8) {
            try {
                std::string navType = parts[0];
                double lat = std::stod(parts[1]);
                double lon = std::stod(parts[2]);
                std::string name = upperStr(parts[7]);
                std::string region;
                if (parts.size() >= 10) region = upperStr(parts[9]);

                std::lock_guard<std::recursive_mutex> lock(mutex_);
                auto isPrimary = [](const std::string& t) {
                    return t == "2" || t == "3" || t == "4" || t == "5" ||
                           t == "6" || t == "7" || t == "8";
                };
                auto existing = navDb_.find(name);
                if (existing == navDb_.end() || isPrimary(navType) || !isPrimary(existing->second.navType)) {
                    navDb_[name] = {lat, lon, navType};
                }
                if (!region.empty()) {
                    std::string key = name + "|" + region;
                    auto rit = navRegionDb_.find(key);
                    if (rit == navRegionDb_.end() ||
                        (isPrimary(navType) && !isPrimary(rit->second.navType))) {
                        navRegionDb_[key] = {lat, lon, navType};
                    }
                }
                count++;
            } catch (...) {
  // aligned with app.py
            }
        }
    }
    std::cerr << "[FlightMap] Loaded " << count << " navigation aids" << std::endl;
}

void NavDataService::loadAirwayData(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        std::cerr << "[FlightMap] AWY file not found: " << filepath << std::endl;
        return;
    }

    size_t edgeCount = 0;
    std::string line;
    while (std::getline(file, line)) {
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

        if (isNavFileHeader(line)) {
            continue;
        }

        std::istringstream iss(line);
        std::vector<std::string> parts;
        std::string part;
        while (iss >> part) {
            parts.push_back(part);
        }

        if (parts.size() < 11) continue;

        try {
            std::string fromName = upperStr(parts[0]);
            std::string fromRegion = upperStr(parts[1]);
            std::string fromType = upperStr(parts[2]);
            std::string toName = upperStr(parts[3]);
            std::string toRegion = upperStr(parts[4]);
            std::string toType = upperStr(parts[5]);
            std::string awyName = upperStr(parts[parts.size() - 1]);
            int level = 0;
            try { level = std::stoi(parts[7]); } catch (...) { level = 0; }

            double lat1 = 0.0, lon1 = 0.0, lat2 = 0.0, lon2 = 0.0;
            if (lookupAirwayNodeCoord(fromName, fromRegion, fromType, lat1, lon1) &&
                lookupAirwayNodeCoord(toName, toRegion, toType, lat2, lon2)) {
                double dist = haversine(lat1, lon1, lat2, lon2);
                std::string fromKey = nodeKey(fromName, fromRegion, fromType);
                std::string toKey = nodeKey(toName, toRegion, toType);

                std::lock_guard<std::recursive_mutex> lock(mutex_);
                auto registerNode = [&](const std::string& key, const std::string& name,
                                        double lat, double lon) {
                    graphNodeCoords_[key] = {lat, lon};
                    auto& vec = nodesByName_[name];
                    if (std::find(vec.begin(), vec.end(), key) == vec.end()) {
                        vec.push_back(key);
                    }
                };
                registerNode(fromKey, fromName, lat1, lon1);
                registerNode(toKey, toName, lat2, lon2);

                auto addEdge = [&](const std::string& from, const std::string& to) {
                    auto& edges = airwayGraph_[from];
                    bool found = false;
                    for (const auto& e : edges) {
                        if (e.toFix == to && e.airway == awyName && e.level == level) {
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        edges.push_back({to, awyName, dist, level});
                        edgeCount++;
                    }
                };
                addEdge(fromKey, toKey);
                addEdge(toKey, fromKey);
            }
        } catch (...) {
  // aligned with app.py
        }
    }
    std::cerr << "[FlightMap] Loaded " << airwayGraph_.size() << " nodes, "
              << edgeCount << " edges in airway graph" << std::endl;
}

void NavDataService::loadCycleInfo(const std::string& filepath) {
    std::ifstream file(filepath);
    if (!file.is_open()) return;

    std::string line;
    if (std::getline(file, line)) {
        std::string value = trimStr(line);
        size_t colon = value.find(':');
        if (colon != std::string::npos) {
            value = trimStr(value.substr(colon + 1));
        }
        if (!value.empty()) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            cycleInfo_ = value;
        }
    }
}

void NavDataService::loadCifpData(const std::string& cifpDir) {
  // loading
    std::vector<std::string> icaos = {"ZBAA", "ZSSS", "ZSPD", "ZGGG"};
    for (const auto& icao : icaos) {
        std::string filepath = cifpDir + "/" + icao + ".dat";
        CifpAirportData data;
        if (parseCifpFile(filepath, data)) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            airportCache_[icao] = std::move(data);
            std::cerr << "[FlightMap] Cached airport " << icao << std::endl;
        }
    }
}

bool NavDataService::loadSingleAirport(const std::string& icao, const std::string& cifpDir) {
    std::string filepath = cifpDir + "/" + icao + ".dat";
    CifpAirportData data;
    if (!parseCifpFile(filepath, data)) return false;
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    airportCache_[icao] = std::move(data);
    std::cerr << "[FlightMap] Cached airport " << icao << std::endl;
    return true;
}

void NavDataService::loadAll(const std::string& customDataPath) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    customDataPath_ = customDataPath;

    std::string sep = "/";

    if (customDataPath.find('\\') != std::string::npos) sep = "\\";



    size_t pos = customDataPath.rfind(sep);
    if (pos != std::string::npos) {
        std::string xpRoot = customDataPath.substr(0, pos);
        fmsOutputPath_ = xpRoot + sep + "Output" + sep + "FMS plans";
    } else {
        fmsOutputPath_ = ".";
    }

    loadFixData(customDataPath + sep + "earth_fix.dat");
    loadNavData(customDataPath + sep + "earth_nav.dat");
    loadCycleInfo(customDataPath + sep + "cycle_info.txt");
    loadAirwayData(customDataPath + sep + "earth_awy.dat");
    loadCifpData(customDataPath + sep + "CIFP");
}



bool NavDataService::getFixCoord(const std::string& name, double& lat, double& lon) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = fixDb_.find(name);
    if (it != fixDb_.end()) {
        lat = it->second.lat;
        lon = it->second.lon;
        return true;
    }
    return false;
}

bool NavDataService::getNavCoord(const std::string& name, double& lat, double& lon,
                                  std::string& navType) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = navDb_.find(name);
    if (it != navDb_.end()) {
        lat = it->second.lat;
        lon = it->second.lon;
        navType = it->second.navType;
        return true;
    }
    return false;
}

bool NavDataService::getCoord(const std::string& name, double& lat, double& lon) const {
  // aligned with app.py
    if (getFixCoord(name, lat, lon)) return true;
    std::string navType;
    if (getNavCoord(name, lat, lon, navType)) return true;
    return false;
}

bool NavDataService::getCoordForAirport(const std::string& name, const std::string& icao,
                                        double& lat, double& lon) const {
    return getCoordForLeg(name, "", "", icao, lat, lon);
}

bool NavDataService::getCoordForLeg(const std::string& name, const std::string& region,
                                    const std::string& section, const std::string& icao,
                                    double& lat, double& lon) const {
    std::string fix = upperStr(trimStr(name));
    std::string reg = upperStr(trimStr(region));
    std::string sec = upperStr(trimStr(section));
    if (fix.empty()) return false;
    std::lock_guard<std::recursive_mutex> lock(mutex_);

    if (!icao.empty() && (sec.empty() || sec == "P")) {
        auto termIt = terminalFixDb_.find(icao + "/" + fix);
        if (termIt != terminalFixDb_.end()) {
            lat = termIt->second.first;
            lon = termIt->second.second;
            return true;
        }
        auto aptIt = airportCache_.find(icao);
        if (aptIt != airportCache_.end()) {
            auto rwyIt = aptIt->second.runwayCoords.find(fix);
            if (rwyIt != aptIt->second.runwayCoords.end()) {
                lat = rwyIt->second.first;
                lon = rwyIt->second.second;
                return true;
            }
        }
    }

    if (!reg.empty()) {
        std::string rk = fix + "|" + reg;
        if (sec == "D") {
            auto nit = navRegionDb_.find(rk);
            if (nit != navRegionDb_.end()) {
                lat = nit->second.lat;
                lon = nit->second.lon;
                return true;
            }
            auto fit = fixRegionDb_.find(rk);
            if (fit != fixRegionDb_.end()) {
                lat = fit->second.first;
                lon = fit->second.second;
                return true;
            }
        } else {
            auto fit = fixRegionDb_.find(rk);
            if (fit != fixRegionDb_.end()) {
                lat = fit->second.first;
                lon = fit->second.second;
                return true;
            }
            auto nit = navRegionDb_.find(rk);
            if (nit != navRegionDb_.end()) {
                lat = nit->second.lat;
                lon = nit->second.lon;
                return true;
            }
        }
    }

    auto fitIt = fixDb_.find(fix);
    if (fitIt != fixDb_.end()) {
        lat = fitIt->second.lat;
        lon = fitIt->second.lon;
        return true;
    }
    auto navIt = navDb_.find(fix);
    if (navIt != navDb_.end()) {
        lat = navIt->second.lat;
        lon = navIt->second.lon;
        return true;
    }
    return false;
}

bool NavDataService::lookupAirwayNodeCoord(const std::string& name, const std::string& region,
                                           const std::string& type, double& lat, double& lon) const {
    std::string n = upperStr(trimStr(name));
    std::string r = upperStr(trimStr(region));
    std::string t = trimStr(type);
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string rk = n + "|" + r;

    if (!r.empty()) {
        if (t == "11") {
            auto fit = fixRegionDb_.find(rk);
            if (fit != fixRegionDb_.end()) {
                lat = fit->second.first;
                lon = fit->second.second;
                return true;
            }
        } else {
            auto nit = navRegionDb_.find(rk);
            if (nit != navRegionDb_.end()) {
                lat = nit->second.lat;
                lon = nit->second.lon;
                return true;
            }
        }
    }

    if (t == "11") {
        auto fit = fixDb_.find(n);
        if (fit != fixDb_.end()) {
            lat = fit->second.lat;
            lon = fit->second.lon;
            return true;
        }
    } else {
        auto nit = navDb_.find(n);
        if (nit != navDb_.end()) {
            lat = nit->second.lat;
            lon = nit->second.lon;
            return true;
        }
    }

    // Cross-type fallback
    if (!r.empty()) {
        auto fit = fixRegionDb_.find(rk);
        if (fit != fixRegionDb_.end()) {
            lat = fit->second.first;
            lon = fit->second.second;
            return true;
        }
        auto nit = navRegionDb_.find(rk);
        if (nit != navRegionDb_.end()) {
            lat = nit->second.lat;
            lon = nit->second.lon;
            return true;
        }
    }
    auto fit = fixDb_.find(n);
    if (fit != fixDb_.end()) {
        lat = fit->second.lat;
        lon = fit->second.lon;
        return true;
    }
    auto nit = navDb_.find(n);
    if (nit != navDb_.end()) {
        lat = nit->second.lat;
        lon = nit->second.lon;
        return true;
    }
    return false;
}

std::string NavDataService::resolveGraphNode(const std::string& name, double expectLat,
                                             double expectLon) const {
    std::string n = upperStr(trimStr(name));
    if (n.empty()) return "";
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = nodesByName_.find(n);
    if (it == nodesByName_.end() || it->second.empty()) return "";
    if (it->second.size() == 1) return it->second[0];

    bool hasExpected = std::abs(expectLat) > 0.01 || std::abs(expectLon) > 0.01;
    std::string best = it->second[0];
    double bestDist = 1e18;
    for (const auto& key : it->second) {
        auto cit = graphNodeCoords_.find(key);
        if (cit == graphNodeCoords_.end()) continue;
        if (!hasExpected) return key;
        double d = haversine(expectLat, expectLon, cit->second.first, cit->second.second);
        if (d < bestDist) {
            bestDist = d;
            best = key;
        }
    }
    return best;
}

std::string NavDataService::findNearestGraphNode(double lat, double lon, double maxDistNm) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::string best;
    double bestDist = maxDistNm;
    for (const auto& [key, coord] : graphNodeCoords_) {
        double d = haversine(lat, lon, coord.first, coord.second);
        if (d < bestDist) {
            bestDist = d;
            best = key;
        }
    }
    return best;
}

bool NavDataService::getGraphNodeCoord(const std::string& key, double& lat, double& lon) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = graphNodeCoords_.find(key);
    if (it == graphNodeCoords_.end()) return false;
    lat = it->second.first;
    lon = it->second.second;
    return true;
}

std::string NavDataService::getWaypointTypeFromNodeKey(const std::string& key) const {
    std::string name = nodeNameFromKey(key);
    std::string region = nodeRegionFromKey(key);
    std::string type = nodeTypeFromKey(key);
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!name.empty() && !region.empty()) {
        auto nit = navRegionDb_.find(name + "|" + region);
        if (nit != navRegionDb_.end()) {
            return mapNavTypeStr(nit->second.navType);
        }
    }
    return type == "11" ? "11" : mapNavTypeStr(type);
}

std::string NavDataService::getWaypointTypeForLeg(const std::string& name,
                                                  const std::string& region,
                                                  const std::string& section) const {
    std::string n = upperStr(trimStr(name));
    std::string reg = upperStr(trimStr(region));
    std::string sec = upperStr(trimStr(section));
    if (sec == "D") {
        if (!reg.empty()) {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            auto nit = navRegionDb_.find(n + "|" + reg);
            if (nit != navRegionDb_.end()) {
                return mapNavTypeStr(nit->second.navType);
            }
        }
        return getWaypointType(n);
    }
    if (sec == "P" || sec == "E") return "11";
    return getWaypointType(n);
}

CifpAirportData* NavDataService::getAirportInfo(const std::string& icao) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = airportCache_.find(icao);
    if (it != airportCache_.end()) {
        return &it->second;
    }
    return nullptr;
}



std::vector<ProcedureFix> NavDataService::buildSidSequence(const CifpAirportData* data,
                                                          const std::string& sid,
                                                          const std::string& rwy) {
    if (!data) return {};
    auto it = data->sidLegs.find(upperStr(trimStr(sid)));
    if (it == data->sidLegs.end()) return {};
    const auto& legs = it->second;
    std::string rwyNorm = upperStr(trimStr(rwy));

    std::vector<ProcedureLeg> rwyLegs, commonLegs;
    for (const auto& leg : legs) {
        std::string t = legTransitionUpper(leg);
        if (!rwyNorm.empty() && runwayTransitionMatches(t, rwyNorm)) rwyLegs.push_back(leg);
        else if (t.empty() || t == "ALL") commonLegs.push_back(leg);
    }
    sortLegsBySeq(rwyLegs);
    sortLegsBySeq(commonLegs);

    std::vector<ProcedureLeg> chosen;
    if (!rwyLegs.empty()) chosen.insert(chosen.end(), rwyLegs.begin(), rwyLegs.end());
    if (!commonLegs.empty()) chosen.insert(chosen.end(), commonLegs.begin(), commonLegs.end());

    if (chosen.empty()) {
        std::string firstTrans;
        for (const auto& leg : legs) {
            std::string t = legTransitionUpper(leg);
            if (!t.empty() && t != "ALL") { firstTrans = t; break; }
        }
        if (!firstTrans.empty()) {
            for (const auto& leg : legs) {
                if (legTransitionUpper(leg) == firstTrans) chosen.push_back(leg);
            }
        } else {
            chosen = legs;
        }
        sortLegsBySeq(chosen);
    }
    return extractFixes(chosen);
}

std::vector<ProcedureFix> NavDataService::buildStarSequence(const CifpAirportData* data,
                                                           const std::string& star,
                                                           const std::string& rwy) {
    if (!data) return {};
    auto it = data->starLegs.find(upperStr(trimStr(star)));
    if (it == data->starLegs.end()) return {};
    const auto& legs = it->second;
    std::string rwyNorm = upperStr(trimStr(rwy));

    std::vector<ProcedureLeg> commonLegs, rwyLegs;
    for (const auto& leg : legs) {
        std::string t = legTransitionUpper(leg);
        if (t.empty() || t == "ALL") commonLegs.push_back(leg);
        else if (!rwyNorm.empty() && runwayTransitionMatches(t, rwyNorm)) rwyLegs.push_back(leg);
    }
    sortLegsBySeq(commonLegs);
    sortLegsBySeq(rwyLegs);

    std::vector<ProcedureLeg> chosen;
    if (!commonLegs.empty()) chosen.insert(chosen.end(), commonLegs.begin(), commonLegs.end());
    if (!rwyLegs.empty()) chosen.insert(chosen.end(), rwyLegs.begin(), rwyLegs.end());

    if (chosen.empty()) {
        std::string firstTrans;
        for (const auto& leg : legs) {
            std::string t = legTransitionUpper(leg);
            if (!t.empty()) { firstTrans = t; break; }
        }
        if (!firstTrans.empty()) {
            for (const auto& leg : legs) {
                if (legTransitionUpper(leg) == firstTrans) chosen.push_back(leg);
            }
        } else {
            chosen = legs;
        }
        sortLegsBySeq(chosen);
    }
    return extractFixes(chosen);
}

std::vector<ProcedureFix> NavDataService::buildAppSequence(const CifpAirportData* data,
                                                          const std::string& app,
                                                          const std::string& appTrans,
                                                          const std::string& rwy) {
    if (!data) return {};
    auto it = data->appLegs.find(upperStr(trimStr(app)));
    if (it == data->appLegs.end()) return {};
    const auto& legs = it->second;
    std::string transNorm = upperStr(trimStr(appTrans));
    std::string rwyNorm = upperStr(trimStr(rwy));

    std::vector<ProcedureLeg> transLegs;
    if (!transNorm.empty()) {
        for (const auto& leg : legs) {
            if (legTransitionUpper(leg) == transNorm) transLegs.push_back(leg);
        }
    }
    sortLegsBySeq(transLegs);

    // Group final approach legs (transition empty/ALL) by route type
    std::unordered_map<std::string, std::vector<ProcedureLeg>> groups;
    std::vector<std::string> groupOrder;
    for (const auto& leg : legs) {
        std::string t = legTransitionUpper(leg);
        if (t.empty() || t == "ALL") {
            std::string rt = upperStr(trimStr(leg.routeType));
            if (groups.find(rt) == groups.end()) groupOrder.push_back(rt);
            groups[rt].push_back(leg);
        }
    }

    std::vector<ProcedureLeg>* best = nullptr;
    int bestScore = -1;
    for (const auto& rt : groupOrder) {
        auto& g = groups[rt];
        sortLegsBySeq(g);
        int score = (rt == "A") ? -10 : 0;
        for (const auto& leg : g) {
            std::string f = upperStr(trimStr(leg.fix));
            if (!rwyNorm.empty() && f == rwyNorm) { score += 100; break; }
            if (isRunwayFixName(f)) { score += 80; break; }
            if (isApproachEndName(f)) { score += 40; break; }
        }
        if (!g.empty()) score += 1;
        if (score > bestScore) { bestScore = score; best = &g; }
    }

    std::vector<ProcedureLeg> finalLegs;
    if (best) {
        for (const auto& leg : *best) {
            finalLegs.push_back(leg);
            if (isApproachEndName(upperStr(trimStr(leg.fix)))) break;
        }
    }

    std::vector<ProcedureLeg> chosen;
    if (!transLegs.empty()) chosen.insert(chosen.end(), transLegs.begin(), transLegs.end());
    if (!finalLegs.empty()) chosen.insert(chosen.end(), finalLegs.begin(), finalLegs.end());
    if (chosen.empty()) {
        chosen = legs;
        sortLegsBySeq(chosen);
    }
    return extractFixes(chosen);
}

bool NavDataService::parseCifpFile(const std::string& filepath, CifpAirportData& out) {
    std::ifstream file(filepath);
    if (!file.is_open()) return false;

  // aligned with app.py
    struct SidStarRow {
        std::vector<std::string> parts;
    };
    std::unordered_map<std::string, std::vector<SidStarRow>> sidProcedures;
    std::unordered_map<std::string, std::vector<SidStarRow>> starProcedures;
    std::unordered_map<std::string, std::vector<std::string>> appTransitions;
    double rwyLatSum = 0.0, rwyLonSum = 0.0;
    int rwyCoordCount = 0;

    std::string line;
    while (std::getline(file, line)) {

        size_t s = line.find_first_not_of(" \t\r\n");
        if (s == std::string::npos) continue;
        size_t e = line.find_last_not_of(" \t\r\n");
        line = line.substr(s, e - s + 1);

        if (line.empty() || line[0] == '#' || line.compare(0, 2, "//") == 0) continue;


        std::vector<std::string> parts;
        std::stringstream ss(line);
        std::string part;
        while (std::getline(ss, part, ',')) {

            size_t ps = part.find_first_not_of(" \t");
            size_t pe = part.find_last_not_of(" \t");
            if (ps != std::string::npos && pe != std::string::npos) {
                part = part.substr(ps, pe - ps + 1);
            }
            parts.push_back(part);
        }
        if (parts.empty()) continue;

        std::string recordId = parts[0];
        std::transform(recordId.begin(), recordId.end(), recordId.begin(), ::toupper);

  // aligned with app.py
        if (recordId.compare(0, 4, "RWY:") == 0) {
            std::string rwyName = recordId.substr(4);
            if (!rwyName.empty()) {
                bool found = false;
                for (const auto& r : out.runways) {
                    if (r == rwyName) { found = true; break; }
                }
                if (!found) out.runways.push_back(rwyName);
            }



            size_t semiPos = line.find(';');
            if (semiPos != std::string::npos) {
                std::string coordPart = line.substr(semiPos + 1);

                while (!coordPart.empty() && coordPart.back() == ';')
                    coordPart.pop_back();

                std::stringstream cs(coordPart);
                std::string cf1, cf2;
                std::getline(cs, cf1, ',');
                std::getline(cs, cf2, ',');


                auto trim = [](std::string& s) {
                    size_t p = s.find_first_not_of(" \t");
                    size_t q = s.find_last_not_of(" \t");
                    if (p != std::string::npos) s = s.substr(p, q - p + 1);
                };
                trim(cf1); trim(cf2);

                if (!cf1.empty() && !cf2.empty()) {
                    double lat = CifpParser::parseArincLat(cf1);
                    double lon = CifpParser::parseArincLon(cf2);
                    if (std::abs(lat) > 0.01 || std::abs(lon) > 0.01) {
                        out.runwayCoords[rwyName] = {lat, lon};
                        rwyLatSum += lat;
                        rwyLonSum += lon;
                        rwyCoordCount++;
                        out.lat = rwyLatSum / rwyCoordCount;
                        out.lon = rwyLonSum / rwyCoordCount;
                    }
                }
            }
            continue;
        }

  // aligned with app.py
        if (recordId.compare(0, 4, "SID:") == 0 && parts.size() >= 4) {
            std::string sidName = parts[2];
            std::string rwy = parts[3];
            if (!sidName.empty()) {

                SidStarRow row;
                row.parts = parts;
                sidProcedures[sidName].push_back(row);

                ProcedureLeg leg;
                try { leg.seq = std::stoi(recordId.substr(4)); } catch (...) { leg.seq = 0; }
                leg.routeType = parts.size() > 1 ? parts[1] : "";
                leg.transition = parts.size() > 3 ? parts[3] : "";
                leg.fix = parts.size() > 4 ? parts[4] : "";
                leg.fixRegion = parts.size() > 5 ? upperStr(trimStr(parts[5])) : "";
                leg.fixSection = parts.size() > 6 ? upperStr(trimStr(parts[6])) : "";
                leg.pathTerm = parts.size() > 11 ? parts[11] : "";
                out.sidLegs[sidName].push_back(leg);

                if (rwy.compare(0, 2, "RW") != 0) rwy = "default";
                if (!sidName.empty() && std::regex_match(sidName, std::regex("^[A-Z0-9./]+$"))) {
                    out.sids[rwy].push_back(sidName);
                }
            }
            continue;
        }

  // aligned with app.py
        if (recordId.compare(0, 5, "STAR:") == 0 && parts.size() >= 4) {
            std::string starName = parts[2];
            std::string rwy = parts[3];
            if (!starName.empty()) {
                SidStarRow row;
                row.parts = parts;
                starProcedures[starName].push_back(row);

                ProcedureLeg leg;
                try { leg.seq = std::stoi(recordId.substr(5)); } catch (...) { leg.seq = 0; }
                leg.routeType = parts.size() > 1 ? parts[1] : "";
                leg.transition = parts.size() > 3 ? parts[3] : "";
                leg.fix = parts.size() > 4 ? parts[4] : "";
                leg.fixRegion = parts.size() > 5 ? upperStr(trimStr(parts[5])) : "";
                leg.fixSection = parts.size() > 6 ? upperStr(trimStr(parts[6])) : "";
                leg.pathTerm = parts.size() > 11 ? parts[11] : "";
                out.starLegs[starName].push_back(leg);

                if (rwy.compare(0, 2, "RW") != 0) rwy = "default";
                if (!starName.empty() && std::regex_match(starName, std::regex("^[A-Z0-9./]+$"))) {
                    out.stars[rwy].push_back(starName);
                }
            }
            continue;
        }

  // aligned with app.py
        if (recordId.compare(0, 6, "APPCH:") == 0 && parts.size() >= 3) {
            std::string appName = parts[2];
            std::string appSubtype = (parts.size() > 1) ? parts[1] : "";


            std::string rwy = "default";
            std::smatch m;
            if (std::regex_search(appName, m, std::regex("^[A-Z](\\d+[LCR]?)"))) {
                rwy = "RW" + m[1].str();
            }
            if (!appName.empty() && std::regex_match(appName, std::regex("^[A-Z0-9./-]+$"))) {
                out.approaches[rwy].push_back(appName);
            }

            if (!appName.empty()) {
                ProcedureLeg leg;
                try { leg.seq = std::stoi(recordId.substr(6)); } catch (...) { leg.seq = 0; }
                leg.routeType = parts.size() > 1 ? parts[1] : "";
                leg.transition = parts.size() > 3 ? parts[3] : "";
                leg.fix = parts.size() > 4 ? parts[4] : "";
                leg.fixRegion = parts.size() > 5 ? upperStr(trimStr(parts[5])) : "";
                leg.fixSection = parts.size() > 6 ? upperStr(trimStr(parts[6])) : "";
                leg.pathTerm = parts.size() > 11 ? parts[11] : "";
                out.appLegs[appName].push_back(leg);
            }


            if (appSubtype == "A" && parts.size() >= 4) {
                std::string transFix = parts[3];
                if (!transFix.empty() && std::regex_match(transFix, std::regex("^[A-Z0-9]+$"))) {
                    appTransitions[appName].push_back(transFix);
                }
            }
            continue;
        }
    }

  // aligned with app.py
    if (out.runways.empty()) {
        std::set<std::string> allRwys;
        for (const auto& [rwy, _] : out.sids) {
            if (rwy != "default") allRwys.insert(rwy);
        }
        for (const auto& [rwy, _] : out.stars) {
            if (rwy != "default") allRwys.insert(rwy);
        }
        out.runways.assign(allRwys.begin(), allRwys.end());
        if (out.runways.empty()) out.runways.push_back("default");
    }

  // aligned with app.py
    auto dedupeAndDefault = [](std::unordered_map<std::string, std::vector<std::string>>& map) {
        for (auto& [rwy, list] : map) {
            std::vector<std::string> deduped;
            std::set<std::string> seen;
            for (const auto& item : list) {
                if (seen.find(item) == seen.end()) {
                    seen.insert(item);
                    deduped.push_back(item);
                }
            }
            list = deduped;
            if (list.empty()) list.push_back("DEFAULT");
        }
    };
    // CIFP runway suffix "B" (both parallel runways) -> expose under matching L/R runways
    auto expandRunwayKeys = [&](std::unordered_map<std::string, std::vector<std::string>>& map) {
        std::vector<std::pair<std::string, std::vector<std::string>>> additions;
        for (const auto& [key, list] : map) {
            if (key.size() >= 4 && key.compare(0, 2, "RW") == 0 && key.back() == 'B') {
                std::string base = key.substr(0, key.size() - 1);
                for (const auto& actualRwy : out.runways) {
                    if (actualRwy.size() == key.size() &&
                        actualRwy.compare(0, actualRwy.size() - 1, base) == 0 &&
                        (actualRwy.back() == 'L' || actualRwy.back() == 'R' ||
                         actualRwy.back() == 'C')) {
                        additions.push_back({actualRwy, list});
                    }
                }
            }
        }
        for (auto& [key, list] : additions) {
            auto& dst = map[key];
            dst.insert(dst.end(), list.begin(), list.end());
        }
    };
    expandRunwayKeys(out.sids);
    expandRunwayKeys(out.stars);

    dedupeAndDefault(out.sids);
    dedupeAndDefault(out.stars);
    dedupeAndDefault(out.approaches);

    // Derive SID exit / STAR entry fixes from the assembled procedure sequences
    for (const auto& [sidName, legs] : out.sidLegs) {
        std::string exitFix;
        for (const auto& rwy : out.runways) {
            std::string norm = cleanRwy(rwy);
            if (norm == "default") continue;
            auto seq = buildSidSequence(&out, sidName, norm);
            if (!seq.empty()) { exitFix = seq.back().name; break; }
        }
        if (exitFix.empty()) {
            for (const auto& leg : legs) {
                std::string t = legTransitionUpper(leg);
                std::string f = upperStr(trimStr(leg.fix));
                if ((t.empty() || t == "ALL") && !f.empty()) exitFix = f;
            }
        }
        if (exitFix.empty()) {
            for (const auto& leg : legs) {
                std::string f = upperStr(trimStr(leg.fix));
                if (!f.empty()) { exitFix = f; break; }
            }
        }
        if (!exitFix.empty()) out.sidTransitions[sidName] = exitFix;
    }

    for (const auto& [starName, legs] : out.starLegs) {
        std::string entryFix;
        for (const auto& rwy : out.runways) {
            std::string norm = cleanRwy(rwy);
            if (norm == "default") continue;
            auto seq = buildStarSequence(&out, starName, norm);
            if (!seq.empty()) { entryFix = seq.front().name; break; }
        }
        if (entryFix.empty()) {
            for (const auto& leg : legs) {
                std::string f = upperStr(trimStr(leg.fix));
                if (!f.empty()) { entryFix = f; break; }
            }
        }
        if (!entryFix.empty()) out.starTransitions[starName] = entryFix;
    }

    for (auto& [appName, trans] : appTransitions) {
        std::vector<std::string> deduped;
        std::set<std::string> seen;
        for (const auto& t : trans) {
            if (seen.find(t) == seen.end()) {
                seen.insert(t);
                deduped.push_back(t);
            }
        }
        out.appTransitions[appName] = deduped;
    }

    return true;
}



bool NavDataService::findRouteInternal(const std::string& startFix, const std::string& endFix,
                                std::vector<std::tuple<std::string, std::string, std::string>>& pathEdges,
                                const std::string& routeType) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);

    if (airwayGraph_.find(startFix) == airwayGraph_.end() ||
        airwayGraph_.find(endFix) == airwayGraph_.end()) {
        return false;
    }

    using PQEntry = std::pair<double, std::string>;

    auto runSearch = [&](int levelFilter) -> bool {
        std::priority_queue<PQEntry, std::vector<PQEntry>, std::greater<PQEntry>> pq;
        std::unordered_map<std::string, double> bestDist;
        std::unordered_map<std::string, std::pair<std::string, std::string>> prev; // node -> (from, airway)

        pq.push({0.0, startFix});
        bestDist[startFix] = 0.0;
        prev[startFix] = {"", ""};

        while (!pq.empty()) {
            auto [dist, current] = pq.top();
            pq.pop();

            auto bestIt = bestDist.find(current);
            if (bestIt != bestDist.end() && dist > bestIt->second + 1e-9) continue;

            if (current == endFix) {
                std::vector<std::pair<std::string, std::string>> revEdges;
                std::unordered_map<std::string, std::string> revAirways;
                std::string cur = endFix;
                while (cur != startFix) {
                    auto pit = prev.find(cur);
                    if (pit == prev.end() || pit->second.first.empty()) break;
                    revEdges.push_back({pit->second.first, cur});
                    revAirways[cur] = pit->second.second;
                    cur = pit->second.first;
                }
                std::reverse(revEdges.begin(), revEdges.end());
                for (const auto& [f, t] : revEdges) {
                    pathEdges.push_back({f, t, revAirways[t]});
                }
                return !revEdges.empty();
            }

            auto git = airwayGraph_.find(current);
            if (git == airwayGraph_.end()) continue;

            for (const auto& edge : git->second) {
                if (levelFilter != 0 && edge.level != levelFilter) continue;
                double newDist = dist + edge.distanceNm;
                auto bit = bestDist.find(edge.toFix);
                if (bit == bestDist.end() || newDist < bit->second - 1e-9) {
                    bestDist[edge.toFix] = newDist;
                    prev[edge.toFix] = {current, edge.airway};
                    pq.push({newDist, edge.toFix});
                }
            }
        }
        return false;
    };

    int levelFilter = 0;
    if (routeType == "high") levelFilter = 2;
    else if (routeType == "low") levelFilter = 1;

    if (levelFilter != 0 && runSearch(levelFilter)) return true;

    // Fallback to the full airway graph when the requested altitude band has no path
    pathEdges.clear();
    return runSearch(0);
}



std::string NavDataService::detectSidTransition(const std::string& dep, const std::string& sid,
                                                  const CifpAirportData* depData) {
    if (!depData) return "";

    for (const auto& rwy : depData->runways) {
        std::string norm = cleanRwy(rwy);
        if (norm == "default") continue;
        auto seq = buildSidSequence(depData, sid, norm);
        if (!seq.empty()) return seq.back().name;
    }

    auto it = depData->sidTransitions.find(sid);
    if (it != depData->sidTransitions.end()) return it->second;


    std::string fallback = lookupFallback(kSidFallbackTable, dep, sid);
    if (!fallback.empty()) return fallback;


    if (dep == "ZBAA") return "ELKUR";
    if (dep == "ZSSS") return "SASAN";
    if (dep == "ZSPD") return "AND";
    if (dep == "ZGGG") return "YIN";

    return "";
}

std::string NavDataService::detectStarTransition(const std::string& arr, const std::string& star,
                                                   const CifpAirportData* arrData) {
    if (!arrData) return "";

    for (const auto& rwy : arrData->runways) {
        std::string norm = cleanRwy(rwy);
        if (norm == "default") continue;
        auto seq = buildStarSequence(arrData, star, norm);
        if (!seq.empty()) return seq.front().name;
    }

    auto it = arrData->starTransitions.find(star);
    if (it != arrData->starTransitions.end()) return it->second;


    std::string fallback = lookupFallback(kStarFallbackTable, arr, star);
    if (!fallback.empty()) return fallback;


    if (arr == "ZBAA") return "ELKUR";
    if (arr == "ZSSS") return "SASAN";
    if (arr == "ZSPD") return "AND";
    if (arr == "ZGGG") return "YIN";

    return "";
}

std::string NavDataService::getWaypointType(const std::string& name) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = navDb_.find(name);
    if (it != navDb_.end()) {
        const std::string& navTyp = it->second.navType;
        if (navTyp == "2" || navTyp == "3" || navTyp == "4") return navTyp;
        if (navTyp == "5" || navTyp == "6" || navTyp == "7" || navTyp == "8") return "3";
        return "11";
    }
    return "11";
}



std::vector<Waypoint> NavDataService::buildFullRoute(const RouteParams& params, std::string& errorOut) {
    std::vector<Waypoint> waypoints;

    auto loadIfNeeded = [&](const std::string& icao) -> CifpAirportData* {
        CifpAirportData* data = getAirportInfo(icao);
        if (!data) {
            std::string cifpDir = customDataPath();
            if (!cifpDir.empty()) cifpDir += "/CIFP";
            if (loadSingleAirport(icao, cifpDir)) data = getAirportInfo(icao);
        }
        return data;
    };

    CifpAirportData* depData = loadIfNeeded(params.dep);
    CifpAirportData* arrData = loadIfNeeded(params.arr);

    if (!depData || !arrData) {
        errorOut = "Airport data not loaded";
        return {};
    }

    std::string rwyDep = cleanRwy(params.rwyDep);
    std::string rwyArr = cleanRwy(params.rwyArr);

    std::string sid = params.sid;
    if (sid.empty() || sid == "DEFAULT") {
        auto it = depData->sids.find(rwyDep);
        const std::vector<std::string>* list = nullptr;
        if (it != depData->sids.end()) list = &it->second;
        else {
            auto dit = depData->sids.find("default");
            if (dit != depData->sids.end()) list = &dit->second;
        }
        sid = (list && !list->empty()) ? (*list)[0] : "DEFAULT";
    }


    std::string star = params.star;
    if (star.empty() || star == "DEFAULT") {
        auto it = arrData->stars.find(rwyArr);
        const std::vector<std::string>* list = nullptr;
        if (it != arrData->stars.end()) list = &it->second;
        else {
            auto dit = arrData->stars.find("default");
            if (dit != arrData->stars.end()) list = &dit->second;
        }
        star = (list && !list->empty()) ? (*list)[0] : "DEFAULT";
    }

    std::vector<ProcedureFix> sidSeq = buildSidSequence(depData, sid, rwyDep);
    // Ensure the runway departure point (e.g. RW04R -> DE04R) is present when it
    // exists as a terminal fix for the departure airport.
    if (!sidSeq.empty() && rwyDep.size() > 2 && rwyDep.compare(0, 2, "RW") == 0) {
        std::string rwyFixName = "DE" + rwyDep.substr(2);
        bool present = false;
        for (const auto& f : sidSeq) {
            if (f.name == rwyFixName) { present = true; break; }
        }
        if (!present) {
            bool exists = false;
            {
                std::lock_guard<std::recursive_mutex> lock(mutex_);
                exists = terminalFixDb_.find(upperStr(params.dep) + "/" + rwyFixName) != terminalFixDb_.end();
            }
            if (exists) {
                ProcedureFix rf;
                rf.name = rwyFixName;
                rf.section = "P";
                sidSeq.insert(sidSeq.begin(), rf);
            }
        }
    }
    std::vector<ProcedureFix> starSeq = buildStarSequence(arrData, star, rwyArr);
    std::vector<ProcedureFix> appSeq;
    if (!params.app.empty() && params.app != "DEFAULT") {
        appSeq = buildAppSequence(arrData, params.app, params.appTrans, rwyArr);
    }

    ProcedureFix sidExit;
    bool haveSidExit = false;
    if (!sidSeq.empty()) {
        sidExit = sidSeq.back();
        haveSidExit = true;
    } else {
        std::string name = detectSidTransition(params.dep, sid, depData);
        if (!name.empty()) {
            sidExit = {name, "", ""};
            haveSidExit = true;
        }
    }
    ProcedureFix starEntry;
    bool haveStarEntry = false;
    if (!starSeq.empty()) {
        starEntry = starSeq.front();
        haveStarEntry = true;
    } else {
        std::string name = detectStarTransition(params.arr, star, arrData);
        if (!name.empty()) {
            starEntry = {name, "", ""};
            haveStarEntry = true;
        }
    }

    double adepLat = depData->lat;
    double adepLon = depData->lon;
    if (std::abs(adepLat) < 0.01 && std::abs(adepLon) < 0.01) {
        getCoord(params.dep, adepLat, adepLon);
    }
    double adesLat = arrData->lat;
    double adesLon = arrData->lon;
    if (std::abs(adesLat) < 0.01 && std::abs(adesLon) < 0.01) {
        getCoord(params.arr, adesLat, adesLon);
    }

    std::string forcedSidNode;
    if (sidSeq.empty()) {
        std::string nearNode = findNearestGraphNode(adepLat, adepLon, 150.0);
        if (!nearNode.empty()) {
            sidExit = {nodeNameFromKey(nearNode), nodeRegionFromKey(nearNode), ""};
            forcedSidNode = nearNode;
            haveSidExit = true;
        }
    }
    std::string forcedStarNode;
    if (starSeq.empty()) {
        std::string nearNode;
        if (!appSeq.empty()) {
            // Prefer the approach's first fix when it is part of the airway graph
            double fx = 0.0, fy = 0.0;
            getCoordForLeg(appSeq.front().name, appSeq.front().region,
                           appSeq.front().section, params.arr, fx, fy);
            nearNode = resolveGraphNode(appSeq.front().name, fx, fy);
        }
        if (nearNode.empty()) {
            nearNode = findNearestGraphNode(adesLat, adesLon, 150.0);
        }
        if (!nearNode.empty()) {
            starEntry = {nodeNameFromKey(nearNode), nodeRegionFromKey(nearNode), ""};
            forcedStarNode = nearNode;
            haveStarEntry = true;
        }
    }
    if (!haveSidExit || !haveStarEntry) {
        errorOut = "Unsupported SID/STAR: " + params.dep + "/" + sid +
                   " -> " + params.arr + "/" + star;
        return {};
    }
    std::string sidEnd = sidExit.name;
    std::string starStart = starEntry.name;

    double sidExitLat = 0.0, sidExitLon = 0.0;
    double starEntryLat = 0.0, starEntryLon = 0.0;
    if (!forcedSidNode.empty()) {
        getGraphNodeCoord(forcedSidNode, sidExitLat, sidExitLon);
    } else {
        getCoordForLeg(sidExit.name, sidExit.region, sidExit.section, params.dep,
                       sidExitLat, sidExitLon);
    }
    if (!forcedStarNode.empty()) {
        getGraphNodeCoord(forcedStarNode, starEntryLat, starEntryLon);
    } else {
        getCoordForLeg(starEntry.name, starEntry.region, starEntry.section, params.arr,
                       starEntryLat, starEntryLon);
    }

    std::string sidNode = !forcedSidNode.empty()
                              ? forcedSidNode
                              : resolveGraphNode(sidExit.name, sidExitLat, sidExitLon);
    std::string starNode = !forcedStarNode.empty()
                               ? forcedStarNode
                               : resolveGraphNode(starEntry.name, starEntryLat, starEntryLon);

    std::vector<std::tuple<std::string, std::string, std::string>> pathEdges;
    bool found = false;
    bool directFallback = false;

    bool samePoint = (!sidNode.empty() && !starNode.empty() && sidNode == starNode) ||
                     (sidNode.empty() && starNode.empty() && sidEnd == starStart &&
                      std::abs(sidExitLat - starEntryLat) < 0.01 &&
                      std::abs(sidExitLon - starEntryLon) < 0.01);
    if (samePoint) {
        found = true;
    } else {
        if (!sidNode.empty() && !starNode.empty()) {
            found = findRouteInternal(sidNode, starNode, pathEdges, params.routeType);
            if (!found) {
                pathEdges.clear();
                found = findRouteInternal(starNode, sidNode, pathEdges, params.routeType);
                if (found) {
                    std::vector<std::tuple<std::string, std::string, std::string>> reversed;
                    for (auto it = pathEdges.rbegin(); it != pathEdges.rend(); ++it) {
                        reversed.push_back({std::get<1>(*it), std::get<0>(*it), std::get<2>(*it)});
                    }
                    pathEdges = reversed;
                }
            }
        }
        if (!found) {
            bool c1 = std::abs(sidExitLat) > 0.01 || std::abs(sidExitLon) > 0.01;
            bool c2 = std::abs(starEntryLat) > 0.01 || std::abs(starEntryLon) > 0.01;
            if (c1 && c2) {
                found = true;
                directFallback = true;
            }
        }
    }

    if (!found) {
        errorOut = "No route between " + sidEnd + " and " + starStart;
        return {};
    }

    auto makeWp = [](const std::string& type, const std::string& name,
                     const std::string& airway, double lat, double lon,
                     const std::string& section) {
        Waypoint w;
        w.type = type;
        w.name = name;
        w.airway = airway;
        w.lat = lat;
        w.lon = lon;
        w.section = section;
        return w;
    };
    auto pushWp = [&](const Waypoint& wp) {
        if (!wp.name.empty() && !waypoints.empty()) {
            const Waypoint& back = waypoints.back();
            if (back.name == wp.name && back.section == wp.section &&
                std::abs(back.lat - wp.lat) < 1e-4 && std::abs(back.lon - wp.lon) < 1e-4) {
                return;
            }
        }
        waypoints.push_back(wp);
    };

    pushWp(makeWp("1", params.dep, "ADEP", adepLat, adepLon, "DEP"));

    // SID internal fixes (everything before the exit fix)
    for (size_t i = 0; i + 1 < sidSeq.size(); ++i) {
        const ProcedureFix& fix = sidSeq[i];
        if (fix.name.empty() || fix.name == params.dep) continue;
        double lat = 0.0, lon = 0.0;
        getCoordForLeg(fix.name, fix.region, fix.section, params.dep, lat, lon);
        pushWp(makeWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section),
                      fix.name, sid, lat, lon, "SID"));
    }

    // SID exit fix: first enroute waypoint, direct (DRCT) onto the airway
    pushWp(makeWp(getWaypointTypeForLeg(sidExit.name, sidExit.region, sidExit.section),
                  sidEnd, "DRCT", sidExitLat, sidExitLon, "ENR"));

    if (!directFallback) {
        for (const auto& [from, to, awy] : pathEdges) {
            (void)from;
            std::string name = nodeNameFromKey(to);
            double lat = 0.0, lon = 0.0;
            {
                std::lock_guard<std::recursive_mutex> lock(mutex_);
                auto cit = graphNodeCoords_.find(to);
                if (cit != graphNodeCoords_.end()) {
                    lat = cit->second.first;
                    lon = cit->second.second;
                }
            }
            pushWp(makeWp(getWaypointTypeFromNodeKey(to), name, awy, lat, lon, "ENR"));
        }
    } else if (!(sidEnd == starStart &&
                 std::abs(sidExitLat - starEntryLat) < 0.01 &&
                 std::abs(sidExitLon - starEntryLon) < 0.01)) {
        pushWp(makeWp(getWaypointTypeForLeg(starEntry.name, starEntry.region, starEntry.section),
                      starStart, "DRCT", starEntryLat, starEntryLon, "ENR"));
    }

    // STAR entry point must be present as the last enroute waypoint
    if (!starStart.empty()) {
        bool hasLast = !waypoints.empty() &&
                       waypoints.back().name == starStart &&
                       std::abs(waypoints.back().lat - starEntryLat) < 1e-4 &&
                       std::abs(waypoints.back().lon - starEntryLon) < 1e-4;
        if (!hasLast) {
            pushWp(makeWp(getWaypointTypeForLeg(starEntry.name, starEntry.region, starEntry.section),
                          starStart, "DRCT", starEntryLat, starEntryLon, "ENR"));
        }
    }

    // STAR fixes after the entry fix
    for (size_t i = 1; i < starSeq.size(); ++i) {
        const ProcedureFix& fix = starSeq[i];
        if (fix.name.empty() || fix.name == params.arr) continue;
        double lat = 0.0, lon = 0.0;
        getCoordForLeg(fix.name, fix.region, fix.section, params.arr, lat, lon);
        const std::string airway = (star.empty() || star == "DEFAULT") ? "STAR" : star;
        pushWp(makeWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section),
                      fix.name, airway, lat, lon, "STAR"));
    }

    // Approach fixes (transition + final approach)
    if (!appSeq.empty()) {
        const std::string airway = params.app.empty() ? "APP" : params.app;
        for (const auto& fix : appSeq) {
            if (fix.name.empty() || fix.name == params.arr) continue;
            double lat = 0.0, lon = 0.0;
            getCoordForLeg(fix.name, fix.region, fix.section, params.arr, lat, lon);
            if (!waypoints.empty() && waypoints.back().name == fix.name &&
                std::abs(waypoints.back().lat - lat) < 1e-4 &&
                std::abs(waypoints.back().lon - lon) < 1e-4) {
                continue;
            }
            pushWp(makeWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section),
                          fix.name, airway, lat, lon, "APP"));
        }
    }

    pushWp(makeWp("1", params.arr, "ADES", adesLat, adesLon, "ARR"));
    return waypoints;
}



std::string NavDataService::exportFmsPlan(const FmsExportParams& params, std::string& errorOut) {
    std::vector<const Waypoint*> exportWps;
    for (const auto& wp : params.waypoints) {
        if (wp.section == "SID" || wp.section == "STAR" || wp.section == "APP") continue;
        exportWps.push_back(&wp);
    }
    if (exportWps.empty()) {
        errorOut = "No waypoints";
        return "";
    }

    std::string content;
    content += "I\n";
    content += "1100 Version\n";
    content += "CYCLE " + (params.cycle.empty() ? cycleInfo_ : params.cycle) + "\n";
    content += "ADEP " + params.dep + "\n";
    if (!params.depRwy.empty() && params.depRwy != "default") {
        content += "DEPRWY " + params.depRwy + "\n";
    }
    if (!params.sid.empty() && params.sid != "DEFAULT") {
        content += "SID " + params.sid + "\n";
    }
    content += "ADES " + params.arr + "\n";
    if (!params.arrRwy.empty() && params.arrRwy != "default") {
        content += "DESRWY " + params.arrRwy + "\n";
    }
    if (!params.star.empty() && params.star != "DEFAULT") {
        content += "STAR " + params.star + "\n";
    }
    content += "NUMENR " + std::to_string(exportWps.size()) + "\n";

    for (const auto* wpp : exportWps) {
        const Waypoint& wp = *wpp;
        std::string typ = wp.type.empty() ? "11" : wp.type;
        std::string name = wp.name.empty() ? "FIX" : wp.name;
        std::string airway = wp.airway.empty() ? "DRCT" : wp.airway;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s %s %s 0.000000 %.6f %.6f\n",
                      typ.c_str(), name.c_str(), airway.c_str(), wp.lat, wp.lon);
        content += buf;
    }

    return content;
}

bool NavDataService::exportFmsToFile(const FmsExportParams& params, const std::string& outputDir,
                                      std::string& errorOut) {
    std::string content = exportFmsPlan(params, errorOut);
    if (content.empty()) return false;

    std::string filename = outputDir + "/" + params.dep + params.arr + "01.fms";
    std::ofstream file(filename);
    if (!file.is_open()) {
        errorOut = "Cannot write to " + filename;
        return false;
    }

    file << content;
    file.close();

    std::cerr << "[FlightMap] FMS exported to " << filename << std::endl;
    return true;
}

std::vector<std::string> NavDataService::listFmsFiles() const {
    std::vector<std::string> files;
    std::string dir;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        dir = fmsOutputPath_;
    }
    if (dir.empty()) return files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        std::error_code fec;
        if (!entry.is_regular_file(fec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext == ".fms") {
            files.push_back(entry.path().filename().string());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool NavDataService::readFmsFile(const std::string& filename, std::string& content) const {
    if (filename.empty()) return false;
    if (filename.find('/') != std::string::npos ||
        filename.find('\\') != std::string::npos ||
        filename.find("..") != std::string::npos) {
        return false;
    }
    std::string dir;
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        dir = fmsOutputPath_;
    }
    if (dir.empty()) return false;
    std::ifstream file(dir + "/" + filename, std::ios::binary);
    if (!file.is_open()) return false;
    std::ostringstream ss;
    ss << file.rdbuf();
    content = ss.str();
    return true;
}

} // namespace flightmap
