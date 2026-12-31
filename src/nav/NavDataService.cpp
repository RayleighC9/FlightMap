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
#include "nav/LooplessRoutes.h"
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

// CIFP 22..27: altitude descriptor, altitude 1/2, TA, speed descriptor and IAS.
static int parseLevel(std::string text) {
    text = trimStr(text);
    const bool fl = text.rfind("FL", 0) == 0;
    if (fl) text.erase(0, 2);
    if (text.empty() || text.size() > 5 || text.find_first_not_of("0123456789") != std::string::npos) return 0;
    return std::stoi(text) * (fl ? 100 : 1);
}

static void mergeLimits(FixLimits& dst, const FixLimits& src) {
    auto ceiling = [](int a, int b) { return a && b ? std::min(a, b) : std::max(a, b); };
    dst.minFt = std::max(dst.minFt, src.minFt);
    dst.maxFt = ceiling(dst.maxFt, src.maxFt);
    dst.minKt = std::max(dst.minKt, src.minKt);
    dst.maxKt = ceiling(dst.maxKt, src.maxKt);
}

static FixLimits readLimits(const std::vector<std::string>& parts) {
    FixLimits r;
    if (parts.size() < 25) return r;
    auto code = trimStr(parts[22]);
    const int a = parseLevel(parts[23]), b = parseLevel(parts[24]);
    if (code == "B" && a && b) {
        r.minFt = std::min(a,b);
        r.maxFt = std::max(a,b);
    } else if (code == "+" || code == "H" || code == "J") r.minFt = a;
    else if (code == "-") r.maxFt = a;
    else if (code.empty() || code == "@" || code == "G" || code == "I") r.minFt = r.maxFt = a;
    if (parts.size() > 27) {
        auto desc = trimStr(parts[26]);
        int speed = parseLevel(parts[27]);
        if (speed > 0 && speed < 600) {
            if (desc == "+" || desc == "@") r.minKt = speed;
            if (desc == "-" || desc == "@" || desc.empty()) r.maxKt = speed;
        }
    }
    return r;
}

std::vector<ProcedureFix> extractFixes(const std::vector<ProcedureLeg>& legs) {
    std::vector<ProcedureFix> out;
    for (const auto& leg : legs) {
        ProcedureFix f;
        f.name = upperStr(trimStr(leg.fix));
        if (f.name.empty()) continue;
        f.limits = leg.limits;
        f.region = upperStr(trimStr(leg.fixRegion));
        f.section = upperStr(trimStr(leg.fixSection));
        if (!out.empty() && out.back().name == f.name &&
            (out.back().region.empty() || f.region.empty() || out.back().region == f.region)) {
            mergeLimits(out.back().limits, f.limits);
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
                            briefing_.fixes.emplace(name, BriefingData::Beacon{{lat,lon},11,region,0});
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
                if (navType=="2" || navType=="3")
                    briefing_.fixes.emplace(name, BriefingData::Beacon{{lat,lon},navType=="2"?2:3,region,std::atoi(parts[4].c_str())});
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
                // earth_awy column 7: N = both, F = forward, B = backward.
                const auto direction = upperStr(parts[6]);
                if (direction != "B") addEdge(fromKey, toKey);
                if (direction != "F") addEdge(toKey, fromKey);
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

static void readAirportLevels(const std::string& dir, const std::string& id, CifpAirportData& data) {
    std::ifstream input(dir + "/../earth_aptmeta.dat");
    std::string line;
    while (std::getline(input, line)) {
        if (line.compare(0, id.size(), id) != 0) continue;
        std::istringstream row(line);
        std::string code, skip, ta, tl;
        if (row >> code >> skip >> skip >> skip >> skip >> skip >> skip >> skip >> ta >> tl && code == id) {
            data.transitionFt = parseLevel(ta);
            data.transitionLevelFt = parseLevel(tl);
            break;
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
            readAirportLevels(cifpDir, icao, data);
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
    readAirportLevels(cifpDir, icao, data);
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    airportCache_[icao] = std::move(data);
    std::cerr << "[FlightMap] Cached airport " << icao << std::endl;
    return true;
}

void NavDataService::loadAll(const std::string& customDataPath) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    customDataPath_ = customDataPath;
    briefing_.load(customDataPath);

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
                leg.limits = readLimits(parts);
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
                leg.limits = readLimits(parts);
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
                leg.limits = readLimits(parts);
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

    // A common leg of a runway-specific procedure is not a separate
    // all-runways procedure. Keep the UI lists and search candidates identical.
    auto includeShared = [](auto& byRunway) {
        auto common = byRunway.find("default");
        if (common == byRunway.end()) return;
        std::set<std::string> restricted;
        for (const auto& [rwy, names] : byRunway)
            if (rwy != "default") restricted.insert(names.begin(), names.end());
        auto& shared = common->second;
        shared.erase(std::remove_if(shared.begin(), shared.end(),
            [&](const auto& name) { return restricted.count(name); }), shared.end());
        for (auto& [rwy, names] : byRunway)
            if (rwy != "default") names.insert(names.end(), shared.begin(), shared.end());
    };
    includeShared(out.sids);
    includeShared(out.stars);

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
                                       RouteEdges& edges, const std::string& routeType) {
    std::string start, end;
    return shortestConnection({{startFix, 0.0}}, {{endFix, 0.0}}, routeType, edges, start, end);
}

// Multi-source Dijkstra. The virtual first and last edges represent the
// terminal procedures, including the link between STAR and approach.
bool NavDataService::shortestConnection(const TerminalCosts& starts, const TerminalCosts& ends,
                                        const std::string& routeType, RouteEdges& edges,
                                        std::string& start, std::string& end, int* usedLevel,
                                        const std::string& onlyAirway) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    edges.clear();
    if (starts.empty() || ends.empty()) return false;
    auto search = [&](int level) {
        using Entry = std::pair<double, std::string>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        TerminalCosts distance = starts;
        std::unordered_map<std::string, std::pair<std::string, std::string>> prev;
        for (const auto& [node, cost] : starts) queue.emplace(cost, node);
        double best = 1e18;
        end.clear();
        while (!queue.empty()) {
            const auto [d, node] = queue.top();
            queue.pop();
            if (d >= best) break;
            if (d > distance.at(node)) continue;
            auto target = ends.find(node);
            if (target != ends.end() && d + target->second < best) {
                best = d + target->second;
                end = node;
            }
            auto next = airwayGraph_.find(node);
            if (next == airwayGraph_.end()) continue;
            for (const auto& edge : next->second) {
                if (level && edge.level != level) continue;
                // earth_awy.dat can assign multiple airway designators to one leg.
                if (!onlyAirway.empty() && edge.airway != onlyAirway &&
                    ("-" + edge.airway + "-").find("-" + onlyAirway + "-") == std::string::npos) continue;
                const double cost = d + edge.distanceNm;
                auto old = distance.find(edge.toFix);
                if (cost >= best || (old != distance.end() && cost >= old->second - 1e-9)) continue;
                distance[edge.toFix] = cost;
                prev[edge.toFix] = {node, onlyAirway.empty() ? edge.airway : onlyAirway};
                queue.emplace(cost, edge.toFix);
            }
        }
        if (end.empty()) return false;
        start = end;
        while (true) {
            auto p = prev.find(start);
            if (p == prev.end()) break;
            edges.emplace_back(p->second.first, start, p->second.second);
            start = p->second.first;
        }
        std::reverse(edges.begin(), edges.end());
        return true;
    };
    const int band = routeType == "high" ? 2 : routeType == "low" ? 1 : 0;
    if (band && search(band)) {
        if (usedLevel) *usedLevel = band;
        return true;
    }
    if (usedLevel) *usedLevel = 0;
    return search(0);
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



// Parse the explicit part once. A named airway must be traversable in the
// requested direction. A bare pair of fixes, DCT and DRCT all denote direct legs.
bool NavDataService::expandVia(const RouteParams& params, double lat, double lon,
                               std::vector<Waypoint>& points, std::string& error) {
    std::lock_guard<std::recursive_mutex> guard(mutex_);
    std::istringstream input(params.via);
    std::vector<std::string> words;
    for (std::string w; input >> w;) {
        if (words.size() >= 512 || w.size() > 12 || w.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos) {
            error = "Invalid route token: " + w;
            return false;
        }
        words.push_back(w);
    }
    auto direct = [](const std::string& w) { return w == "DCT" || w == "DRCT"; };
    if (words.empty() || direct(words.front()) || direct(words.back())) {
        error = "Missing enroute fix";
        return false;
    }
    auto addNode = [&](const std::string& node, const std::string& via) {
        const auto& xy = graphNodeCoords_.at(node);
        points.push_back({getWaypointTypeFromNodeKey(node), nodeNameFromKey(node), via,
                          xy.first, xy.second, "ENR", {}});
        lat = xy.first;
        lon = xy.second;
    };
    std::string node;
    auto addDirect = [&](const std::string& name) {
        node = resolveGraphNode(name, lat, lon);
        if (!node.empty()) addNode(node, "DRCT");
        else {
            if (!getCoord(name, lat, lon)) {
                error = "Unknown fix: " + name;
                return false;
            }
            points.push_back({getWaypointTypeForLeg(name,"",""),name,"DRCT",lat,lon,"ENR",{}});
        }
        return true;
    };
    if (!addDirect(words.front())) return false;
    static const std::regex designator("[A-Z]{1,2}[0-9]{1,4}[A-Z]?");
    for (size_t i = 1; i < words.size();) {
        const auto& word = words[i++];
        if (direct(word)) {
            if (direct(words[i]) || !addDirect(words[i++])) {
                if (error.empty()) error = "Missing fix after DCT";
                return false;
            }
            continue;
        }
        const bool airway = std::regex_match(word, designator);
        if (!airway) {
            if (!addDirect(word)) return false;
            continue;
        }
        if (i == words.size()) { error = "Missing exit fix: " + word; return false; }
        const auto& exit = words[i++];
        TerminalCosts targets;
        auto names = nodesByName_.find(exit);
        if (names != nodesByName_.end())
            for (const auto& k : names->second) if (k != node) targets[k] = 0;
        std::string begin, end;
        RouteEdges edges;
        if (node.empty() || !shortestConnection({{node,0}}, targets, "", edges, begin, end, nullptr, word)) {
            error = "Disconnected airway: " + points.back().name + " " + word + " " + exit;
            return false;
        }
        for (const auto& edge : edges) addNode(std::get<1>(edge), word);
        node = end;
    }
    return true;
}

std::vector<Waypoint> NavDataService::buildFullRoute(const RouteParams& params, std::string& errorOut,
                                                     SelectedProcedures* selected,
                                                     std::vector<RouteOption>* alternatives) {
    if (alternatives) alternatives->clear();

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

    std::vector<ProcedureFix> appSeq;
    if (!params.app.empty() && params.app != "DEFAULT")
        appSeq = buildAppSequence(arrData, params.app, params.appTrans, rwyArr);

    double adepLat = depData->lat, adepLon = depData->lon;
    double adesLat = arrData->lat, adesLon = arrData->lon;
    if (std::abs(adepLat) < 0.01 && std::abs(adepLon) < 0.01) getCoord(params.dep, adepLat, adepLon);
    if (std::abs(adesLat) < 0.01 && std::abs(adesLon) < 0.01) getCoord(params.arr, adesLat, adesLon);

    struct Candidate {
        std::string name, node;
        std::vector<ProcedureFix> seq;
        ProcedureFix endpoint;
        double lat = 0, lon = 0, cost = 0;
    };
    // Walk arrivals backwards so that the last point visited is the STAR entry.
    auto measure = [&](Candidate& c, const ProcedureFix& fix, const std::string& airport) {
        if (fix.name.empty() || fix.name == airport) return true;
        double lat = 0, lon = 0;
        if (!getCoordForLeg(fix.name, fix.region, fix.section, airport, lat, lon)) return false;
        c.cost += haversine(c.lat, c.lon, lat, lon);
        c.lat = lat;
        c.lon = lon;
        return true;
    };
    Candidate approach;
    approach.lat = adesLat;
    approach.lon = adesLon;
    for (auto it = appSeq.rbegin(); it != appSeq.rend(); ++it)
        measure(approach, *it, params.arr);

    auto candidates = [&](bool departure) {
        const auto* data = departure ? depData : arrData;
        const auto& airport = departure ? params.dep : params.arr;
        const auto& runway = departure ? rwyDep : rwyArr;
        const auto& requested = departure ? params.sid : params.star;
        const auto& lists = departure ? data->sids : data->stars;
        const bool manual = !requested.empty() && requested != "DEFAULT";
        auto choices = lists.find(runway);
        if (choices == lists.end()) choices = lists.find("default");
        std::vector<std::string> names;
        if (manual) {
            // Never keep just the common legs of a procedure on another runway.
            if (runway == "default" || (choices != lists.end() &&
                std::find(choices->second.begin(), choices->second.end(), requested) != choices->second.end()))
                names.push_back(requested);
        } else if (choices != lists.end()) names = choices->second;

        std::vector<Candidate> options;
        for (const auto& name : names) {
            if (name == "DEFAULT") continue;
            Candidate c = departure ? Candidate{} : approach;
            c.name = name;
            c.seq = departure ? buildSidSequence(data, name, runway)
                              : buildStarSequence(data, name, runway);
            if (c.seq.empty()) continue;
            if (departure) {
                c.lat = adepLat;
                c.lon = adepLon;
                if (runway.rfind("RW", 0) == 0) {
                    const auto de = "DE" + runway.substr(2);
                    std::lock_guard<std::recursive_mutex> lock(mutex_);
                    if (terminalFixDb_.count(airport + "/" + de) &&
                        std::none_of(c.seq.begin(), c.seq.end(), [&](const auto& f) { return f.name == de; }))
                        c.seq.insert(c.seq.begin(), ProcedureFix{de, "", "P"});
                }
            }
            c.endpoint = departure ? c.seq.back() : c.seq.front();
            bool valid = true;
            for (size_t i = 0; i < c.seq.size(); ++i) {
                const auto& fix = c.seq[departure ? i : c.seq.size() - i - 1];
                if (!measure(c, fix, airport)) { valid = false; break; }
            }
            if (!valid) continue;
            c.node = resolveGraphNode(c.endpoint.name, c.lat, c.lon);
            double lat = 0, lon = 0;
            if (!c.node.empty() && (!getGraphNodeCoord(c.node, lat, lon) ||
                haversine(lat, lon, c.lat, c.lon) > 1.0)) c.node.clear();
            options.push_back(std::move(c));
        }

        // Never let an artificial nearest-node shortcut compete with a real
        // procedure. A named manual procedure must not silently disappear.
        if (options.empty() && !manual) {
            Candidate c = departure ? Candidate{} : approach;
            if (departure) { c.lat = adepLat; c.lon = adepLon; }
            if (!departure && !appSeq.empty()) {
                c.node = resolveGraphNode(appSeq.front().name, c.lat, c.lon);
                double lat = 0, lon = 0;
                if (!c.node.empty() && (!getGraphNodeCoord(c.node, lat, lon) ||
                    haversine(lat, lon, c.lat, c.lon) > 1.0)) c.node.clear();
            }
            if (c.node.empty()) c.node = findNearestGraphNode(c.lat, c.lon, 150.0);
            double lat = 0, lon = 0;
            if (!c.node.empty() && getGraphNodeCoord(c.node, lat, lon)) {
                c.cost += haversine(c.lat, c.lon, lat, lon);
                c.lat = lat;
                c.lon = lon;
                c.endpoint = {nodeNameFromKey(c.node), nodeRegionFromKey(c.node), ""};
                options.push_back(std::move(c));
            }
        }
        return options;
    };

    auto departures = candidates(true);
    auto arrivals = candidates(false);
    if (departures.empty() || arrivals.empty()) {
        errorOut = "No usable procedure or airway connection for " +
            (departures.empty() ? params.dep + "/" + params.sid : params.arr + "/" + params.star);
        return {};
    }
    TerminalCosts starts, ends;
    std::unordered_map<std::string, const Candidate*> exits, entries;
    auto index = [](const auto& options, auto& costs, auto& choices) {
        for (const auto& c : options) {
            if (c.node.empty()) continue;
            auto it = costs.find(c.node);
            if (it != costs.end() && it->second <= c.cost) continue;
            costs[c.node] = c.cost;
            choices[c.node] = &c;
        }
    };
    index(departures, starts, exits);
    index(arrivals, ends, entries);
    RouteEdges pathEdges;
    std::string fromNode, toNode;
    const Candidate *out = nullptr, *in = nullptr;
    int level = 0;
    std::vector<Waypoint> via;
    const bool explicitRoute = !params.via.empty();
    const bool directFallback = !explicitRoute &&
        !shortestConnection(starts, ends, params.routeType, pathEdges, fromNode, toNode, &level);
    if (explicitRoute) {
        if (!expandVia(params, adepLat, adepLon, via, errorOut)) return {};
        // Match terminal fixes before considering a short direct connector.
        auto match = [&](const auto& list, const Waypoint& w) {
            const Candidate* best = nullptr;
            double score = 1e18;
            for (const auto& c : list) {
                const double gap = haversine(c.lat,c.lon,w.lat,w.lon);
                const double cost = c.cost + gap + (c.endpoint.name == w.name && gap < 1 ? 0 : 1e6);
                if (cost < score) { best = &c; score = cost; }
            }
            return best;
        };
        out = match(departures, via.front());
        in = match(arrivals, via.back());
        // International tables describe only the mainland leg. Complete the
        // foreign leg on the airway graph, never by a fabricated direct leg.
        auto connect = [&](bool before) {
            const auto& w = before ? via.front() : via.back();
            const auto node = resolveGraphNode(w.name, w.lat, w.lon);
            const TerminalCosts terminal{{node,0}};
            RouteEdges link;
            if (node.empty() || !shortestConnection(before ? starts : terminal, before ? terminal : ends,
                    params.routeType, link, fromNode, toNode)) {
                errorOut = "No airway connection at " + w.name;
                return false;
            }
            if (before) out = exits.at(fromNode);
            else in = entries.at(toNode);
            std::vector<Waypoint> leg;
            for (const auto& edge : link) {
                const auto& key = std::get<1>(edge);
                double lat = 0, lon = 0;
                if (!getGraphNodeCoord(key, lat, lon)) return false;
                leg.push_back({getWaypointTypeFromNodeKey(key),nodeNameFromKey(key),
                               std::get<2>(edge),lat,lon,"ENR",{}});
            }
            if (before && !leg.empty()) {
                via.front().airway = leg.back().airway;
                via.insert(via.begin(),leg.begin(),leg.end()-1);
            } else if (!before) via.insert(via.end(),leg.begin(),leg.end());
            return true;
        };
        // Do not promote a published route with a missing terminal link.
        // If procedures do not end on the published fixes, resolve those
        // connectors on directed airways as well.
        if (!params.join.empty()) {
            const bool before = params.join == "before" || params.join == "both" ||
                out->endpoint.name != via.front().name ||
                haversine(out->lat,out->lon,via.front().lat,via.front().lon) > 1;
            const bool after = params.join == "after" || params.join == "both" ||
                in->endpoint.name != via.back().name ||
                haversine(in->lat,in->lon,via.back().lat,via.back().lon) > 1;
            if ((before && !connect(true)) || (after && !connect(false))) return {};
        }
    } else if (!directFallback) {
        out = exits.at(fromNode);
        in = entries.at(toNode);
    } else {
        // DCT is a last resort, after all pairs failed on the full graph.
        double best = 1e18;
        for (const auto& a : departures) for (const auto& b : arrivals) {
            const double d = a.cost + haversine(a.lat, a.lon, b.lat, b.lon) + b.cost;
            if (d < best) { best = d; out = &a; in = &b; }
        }
    }
    if (!out || !in) { errorOut = "No valid route"; return {}; }
    auto assemble = [&](const Candidate* departure, const Candidate* arrival, const RouteEdges& edges) {
        std::vector<Waypoint> waypoints;
        const auto& sid = departure->name;
        const auto& star = arrival->name;
        const auto& sidSeq = departure->seq;
        const auto& starSeq = arrival->seq;
        const auto& sidExit = departure->endpoint;
        const auto& starEntry = arrival->endpoint;
        const auto& sidEnd = sidExit.name;
        const auto& starStart = starEntry.name;
        const double sidExitLat = departure->lat, sidExitLon = departure->lon;
        const double starEntryLat = arrival->lat, starEntryLon = arrival->lon;

        auto makeWp = [](const std::string& type, const std::string& name,
                         const std::string& airway, double lat, double lon,
                         const std::string& section, FixLimits limits = {}) {
            Waypoint w;
            w.limits = limits;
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
                          fix.name, sid, lat, lon, "SID", fix.limits));
        }

        // SID exit fix: first enroute waypoint, direct (DRCT) onto the airway
        pushWp(makeWp(getWaypointTypeForLeg(sidExit.name, sidExit.region, sidExit.section),
                      sidEnd, "DRCT", sidExitLat, sidExitLon, "ENR", sidExit.limits));

        if (explicitRoute) {
            for (const auto& w : via) pushWp(w);
        } else if (!directFallback) {
            for (const auto& [from, to, awy] : edges) {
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

        if (!waypoints.empty() && waypoints.back().name == starStart) mergeLimits(waypoints.back().limits, starEntry.limits);

        // STAR fixes after the entry fix
        for (size_t i = 1; i < starSeq.size(); ++i) {
            const ProcedureFix& fix = starSeq[i];
            if (fix.name.empty() || fix.name == params.arr) continue;
            double lat = 0.0, lon = 0.0;
            getCoordForLeg(fix.name, fix.region, fix.section, params.arr, lat, lon);
            const std::string airway = (star.empty() || star == "DEFAULT") ? "STAR" : star;
            pushWp(makeWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section),
                          fix.name, airway, lat, lon, "STAR", fix.limits));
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
                    mergeLimits(waypoints.back().limits, fix.limits);
                    continue;
                }
                pushWp(makeWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section),
                              fix.name, airway, lat, lon, "APP", fix.limits));
            }
        }

        pushWp(makeWp("1", params.arr, "ADES", adesLat, adesLon, "ARR"));
        return waypoints;
    };
    if (selected) *selected = {out->name, in->name};
    auto primary = assemble(out, in, pathEdges);
    if (explicitRoute || !alternatives || directFallback || primary.size() < 2) return primary;

    // Keep the original single-route result for clients without usable winds.
    // Compare physical tracks, collapsing duplicate coordinates and parallel
    // airway labels before testing how much of a route actually differs.
    using Point = std::pair<int, int>;
    using Track = std::vector<Point>;
    using Segment = std::pair<Point, Point>;
    using Segments = std::set<Segment>;
    auto point = [](const Waypoint& w) -> Point {
        return {std::lround(w.lat * 10000), std::lround(w.lon * 10000)};
    };
    auto geometry = [&](const std::vector<Waypoint>& wps) {
        Track track;
        for (const auto& w : wps) {
            const auto p = point(w);
            if (track.empty() || p != track.back()) track.push_back(p);
        }
        return track;
    };
    auto segments = [](const Track& track) {
        Segments result;
        for (size_t i = 1; i < track.size(); ++i) result.emplace(track[i-1], track[i]);
        return result;
    };
    auto legNm = [&](const Waypoint& a, const Waypoint& b) {
        return haversine(a.lat, a.lon, b.lat, b.lon);
    };
    double shortest = 0;
    for (size_t i = 1; i < primary.size(); ++i) shortest += legNm(primary[i-1], primary[i]);
    const double limit = shortest * 1.15;
    std::set<Track> seen{geometry(primary)};
    std::vector<Segments> distinct{segments(*seen.begin())};
    std::vector<RouteOption> similar;

    std::lock_guard<std::recursive_mutex> guard(mutex_);
    LooplessRoutes graph(graphNodeCoords_.size());
    std::unordered_map<std::string, int> ids;
    ids.reserve(graphNodeCoords_.size());
    std::vector<const std::string*> keys{nullptr, nullptr};
    for (const auto& [key, coord] : graphNodeCoords_) {
        ids.emplace(key, static_cast<int>(keys.size()));
        keys.push_back(&key);
    }
    for (size_t i = 0; i < departures.size(); ++i) {
        const auto& c = departures[i];
        if (ids.count(c.node)) graph.add(graph.source, ids.at(c.node), c.cost, static_cast<int>(i));
    }
    for (size_t i = 0; i < arrivals.size(); ++i) {
        const auto& c = arrivals[i];
        if (ids.count(c.node)) graph.add(ids.at(c.node), graph.sink, c.cost, static_cast<int>(i));
    }
    std::vector<const std::string*> airways;
    std::vector<int> lastFrom(keys.size(), -1);
    for (const auto& [node, edges] : airwayGraph_) {
        const int u = ids.at(node);
        for (const auto& e : edges) {
            if (level && e.level != level) continue;
            const int v = ids.at(e.toFix);
            if (u == v || lastFrom[v] == u) continue;
            lastFrom[v] = u;
            graph.add(u, v, e.distanceNm, static_cast<int>(airways.size()));
            airways.push_back(&e.airway);
        }
    }

    constexpr int initial = 10, maximum = 30;
    constexpr size_t target = 5;
    graph.enumerate(limit, maximum, [&](const LooplessRoutes::Path& path, int rank) {
        const auto& dep = departures[graph.arc(path.front()).tag];
        const auto& arr = arrivals[graph.arc(path.back()).tag];
        RouteEdges edges;
        for (size_t i = 1; i + 1 < path.size(); ++i) {
            const auto& a = graph.arc(path[i]);
            edges.emplace_back(*keys[a.from], *keys[a.to], *airways[a.tag]);
        }
        auto wps = assemble(&dep, &arr, edges);
        auto track = geometry(wps);
        if (seen.insert(track).second) {
            double nm = 0;
            std::vector<double> novel(distinct.size());
            for (size_t i = 1; i < wps.size(); ++i) {
                const double length = legNm(wps[i-1], wps[i]);
                nm += length;
                const Segment leg{point(wps[i-1]), point(wps[i])};
                for (size_t j = 0; j < distinct.size(); ++j)
                    if (!distinct[j].count(leg)) novel[j] += length;
            }
            if (nm <= limit + 1e-6) {
                RouteOption candidate{{dep.name, arr.name}, std::move(wps)};
                if (*std::min_element(novel.begin(), novel.end()) >= 0.05 * nm) {
                    distinct.push_back(segments(track));
                    alternatives->push_back(std::move(candidate));
                } else {
                    similar.push_back(std::move(candidate));
                }
            }
        }
        return distinct.size() < initial && (rank < initial || distinct.size() < target);
    });
    for (auto& candidate : similar) {
        if (alternatives->size() >= initial - 1) break;
        alternatives->push_back(std::move(candidate));
    }
    return primary;
}

bool NavDataService::buildAlternateRoute(const AlternateRouteParams& params,
                                         AlternateRouteResult& result, std::string& errorOut) {
    result = AlternateRouteResult{};
    std::string from = upperStr(trimStr(params.from));
    std::string alt = upperStr(trimStr(params.alternate));
    if (from.empty() || alt.empty() || from == alt) {
        errorOut = "Invalid alternate airports";
        return false;
    }
    result.from = from;
    result.alternate = alt;
    std::lock_guard<std::recursive_mutex> lock(mutex_);

    std::string cifpDir = customDataPath() + "/CIFP";
    if (!getAirportInfo(from)) loadSingleAirport(from, cifpDir);
    if (!getAirportInfo(alt)) loadSingleAirport(alt, cifpDir);
    CifpAirportData* fromData = getAirportInfo(from);
    CifpAirportData* altData = getAirportInfo(alt);
    if (!fromData || !altData) {
        errorOut = "Airport CIFP data unavailable";
        return false;
    }

    auto fixCoord = [&](const ProcedureFix& f, const std::string& icao, double& lat, double& lon) -> bool {
        if (trimStr(f.name).empty()) return false;
        if (getCoordForLeg(f.name, f.region, f.section, icao, lat, lon)) return true;
        if (getCoordForLeg(f.name, "", "", icao, lat, lon)) return true;
        return getCoord(f.name, lat, lon);
    };
    auto legCoord = [&](const ProcedureLeg& leg, const std::string& icao, double& lat, double& lon) -> bool {
        std::string name = trimStr(leg.fix);
        if (name.empty()) return false;
        if (getCoordForLeg(name, leg.fixRegion, leg.fixSection, icao, lat, lon)) return true;
        return getCoord(name, lat, lon);
    };

    const std::string missedRwy = cleanRwy(params.runway);
    const std::string selectedApp = upperStr(trimStr(params.approach));
    std::string missedRunwayFix;
    std::string chosenMissedApp;
    std::vector<ProcedureLeg> missedLegs;
    ProcedureLeg mapLeg;

    auto tryMissedApproach = [&](const std::string& appName) -> bool {
        if (appName.empty() || appName == "DEFAULT") return false;
        auto it = fromData->appLegs.find(upperStr(trimStr(appName)));
        if (it == fromData->appLegs.end()) return false;
        std::unordered_map<std::string, std::vector<ProcedureLeg>> groups;
        std::vector<std::string> order;
        for (const auto& leg : it->second) {
            std::string t = legTransitionUpper(leg);
            if (t.empty() || t == "ALL") {
                std::string rt = upperStr(trimStr(leg.routeType));
                if (groups.find(rt) == groups.end()) order.push_back(rt);
                groups[rt].push_back(leg);
            }
        }
        std::vector<ProcedureLeg>* best = nullptr;
        int bestScore = -1;
        for (const auto& rt : order) {
            auto& g = groups[rt];
            sortLegsBySeq(g);
            int score = (rt == "A") ? -10 : 0;
            for (const auto& leg : g) {
                std::string f = upperStr(trimStr(leg.fix));
                if (missedRwy != "default" && f == missedRwy) { score += 100; break; }
                if (isRunwayFixName(f)) { score += 80; break; }
                if (isApproachEndName(f)) { score += 40; break; }
            }
            if (!g.empty()) score += 1;
            if (score > bestScore) { bestScore = score; best = &g; }
        }
        if (!best || best->empty()) return false;
        int endIdx = -1;
        ProcedureLeg endLeg;
        for (int i = 0; i < (int)best->size(); ++i) {
            const std::string f = upperStr(trimStr((*best)[i].fix));
            if ((missedRwy != "default" && f == missedRwy) || isApproachEndName(f)) {
                endIdx = i;
                endLeg = (*best)[i];
                break;
            }
        }
        if (endIdx < 0) return false;
        const std::string rwyFix = upperStr(trimStr(endLeg.fix));
        if (missedRwy != "default" && rwyFix != missedRwy && !runwayTransitionMatches(rwyFix, missedRwy)) {
            return false;
        }
        std::vector<ProcedureLeg> ml;
        for (int i = endIdx + 1; i < (int)best->size(); ++i) {
            if (!trimStr((*best)[i].fix).empty()) ml.push_back((*best)[i]);
        }
        if (ml.empty()) return false;
        mapLeg = endLeg;
        missedRunwayFix = rwyFix;
        missedLegs = ml;
        return true;
    };

    if (tryMissedApproach(selectedApp)) chosenMissedApp = selectedApp;
    if (chosenMissedApp.empty()) {
        std::vector<std::string> candidates;
        auto addCandidates = [&](const std::vector<std::string>& list) {
            for (const auto& a : list) {
                if (a.empty() || a == "DEFAULT") continue;
                if (std::find(candidates.begin(), candidates.end(), a) == candidates.end()) candidates.push_back(a);
            }
        };
        if (missedRwy != "default") {
            auto it = fromData->approaches.find(missedRwy);
            if (it != fromData->approaches.end()) addCandidates(it->second);
            for (const auto& [rkey, list] : fromData->approaches) {
                if (runwayTransitionMatches(rkey, missedRwy)) addCandidates(list);
            }
        }
        for (const auto& [rkey, list] : fromData->approaches) addCandidates(list);
        std::stable_sort(candidates.begin(), candidates.end(),
            [](const std::string& a, const std::string& b) {
                bool ai = !a.empty() && a[0] == 'I';
                bool bi = !b.empty() && b[0] == 'I';
                if (ai != bi) return ai > bi;
                return a < b;
            });
        for (const auto& cand : candidates) {
            if (tryMissedApproach(cand)) { chosenMissedApp = cand; break; }
        }
    }

    std::vector<Waypoint> altWps;
    auto addWp = [&](const std::string& type, const std::string& name, const std::string& airway,
                     double lat, double lon, const std::string& section, FixLimits limits = {}) {
        if (!std::isfinite(lat) || !std::isfinite(lon)) return;
        if (std::abs(lat) < 0.0001 && std::abs(lon) < 0.0001) return;
        if (!altWps.empty()) {
            auto& b = altWps.back();
            if (b.name == name && std::abs(b.lat - lat) < 1e-4 && std::abs(b.lon - lon) < 1e-4) {
                mergeLimits(b.limits, limits);
                return;
            }
        }
        Waypoint w;
        w.type = type;
        w.name = name;
        w.airway = airway;
        w.lat = lat;
        w.lon = lon;
        w.section = section;
        w.limits = limits;
        altWps.push_back(w);
    };

    double runwayLat = fromData->lat, runwayLon = fromData->lon;
    if (!missedRunwayFix.empty()) {
        double lat = 0.0, lon = 0.0;
        bool ok = legCoord(mapLeg, from, lat, lon);
        if (!ok) {
            auto rcit = fromData->runwayCoords.find(missedRunwayFix);
            if (rcit != fromData->runwayCoords.end()) {
                lat = rcit->second.first;
                lon = rcit->second.second;
                ok = true;
            }
        }
        if (ok) { runwayLat = lat; runwayLon = lon; }
        addWp("11", missedRunwayFix, "MISSED", runwayLat, runwayLon, "MISSED");
    } else {
        addWp("1", from, "MISSED", runwayLat, runwayLon, "MISSED");
    }

    std::string holdName = missedRunwayFix.empty() ? from : missedRunwayFix;
    double holdLat = runwayLat, holdLon = runwayLon;
    for (const auto& leg : missedLegs) {
        std::string fname = upperStr(trimStr(leg.fix));
        if (fname.empty()) continue;
        double lat = 0.0, lon = 0.0;
        if (!legCoord(leg, from, lat, lon)) continue;
        addWp(getWaypointTypeForLeg(fname, leg.fixRegion, leg.fixSection), fname,
              chosenMissedApp.empty() ? "MISSED" : chosenMissedApp, lat, lon, "MISSED", leg.limits);
        holdName = fname;
        holdLat = lat;
        holdLon = lon;
    }

    double missedDist = 0.0;
    for (size_t i = 1; i < altWps.size(); ++i) {
        missedDist += haversine(altWps[i - 1].lat, altWps[i - 1].lon, altWps[i].lat, altWps[i].lon);
    }

    std::string holdNode = resolveGraphNode(holdName, holdLat, holdLon);
    if (holdNode.empty()) holdNode = findNearestGraphNode(holdLat, holdLon, 80.0);

    struct AltCandidate {
        std::string app;
        std::string rwy;
        std::string star;
        size_t starCount = 0;
        std::vector<ProcedureFix> seq;
        std::vector<std::tuple<std::string, std::string, std::string>> pathEdges;
        bool connected = false;
        double pathDist = 0.0;
        double approachDist = 0.0;
        double directDist = 0.0;
        double totalDist = 1e18;
        double directTotal = 1e18;
    };
    std::vector<AltCandidate> candidates;
    std::unordered_map<std::string, std::pair<bool, std::vector<std::tuple<std::string, std::string, std::string>>>> routeCache;
    std::unordered_set<std::string> seenApps;

    auto deriveRwy = [](const std::string& appName) -> std::string {
        std::smatch m;
        if (std::regex_search(appName, m, std::regex("^[A-Z](\\d+[LCR]?)"))) {
            return "RW" + m[1].str();
        }
        return "default";
    };

    std::unordered_set<std::string> allowed;
    for (const auto& r : params.allowedRunways) allowed.insert(cleanRwy(r));
    TerminalCosts terminalCosts;
    std::unordered_map<std::string, size_t> terminalIndex;
    for (const auto& [rkey, list] : altData->approaches) {
        for (const auto& appName : list) {
            if (appName.empty() || appName == "DEFAULT") continue;
            if (!seenApps.insert(upperStr(appName)).second) continue;
            std::string altRwy = (rkey != "default" && rkey.compare(0, 2, "RW") == 0) ? rkey : deriveRwy(appName);
            if (!allowed.empty() && !allowed.count(altRwy)) continue;
            const auto app = buildAppSequence(altData, appName, "", altRwy);
            if (app.empty()) continue;
            // Only join a STAR when it reaches the actual approach entry.
            // Direct-to-approach remains available if no usable STAR connects.
            auto consider = [&](std::vector<ProcedureFix> seq, const std::string& star) {
                double entryLat = 0.0, entryLon = 0.0;
                if (!fixCoord(seq.front(), alt, entryLat, entryLon)) return;
                double approachDist = 0.0;
                double prevLat = entryLat, prevLon = entryLon;
                for (size_t i = 1; i < seq.size(); ++i) {
                    double lat = 0.0, lon = 0.0;
                    if (!fixCoord(seq[i], alt, lat, lon)) continue;
                    approachDist += haversine(prevLat, prevLon, lat, lon);
                    prevLat = lat;
                    prevLon = lon;
                }
                AltCandidate cand;
                cand.app = appName;
                cand.rwy = altRwy;
                cand.star = star;
                cand.starCount = seq.size() - app.size();
                cand.seq = std::move(seq);
                cand.approachDist = approachDist;
                std::string entryNode = resolveGraphNode(cand.seq.front().name, entryLat, entryLon);
                if (entryNode.empty()) entryNode = findNearestGraphNode(entryLat, entryLon, 40.0);
                cand.directDist = haversine(holdLat, holdLon, entryLat, entryLon);
                cand.directTotal = missedDist + cand.directDist + approachDist;
                if (!allowed.empty()) {
                    // All eligible STAR/approach entries share the same missed approach.
                    // Keep the shortest continuation per entry for one graph search.
                    double lat, lon;
                    if (!entryNode.empty() && getGraphNodeCoord(entryNode, lat, lon)) {
                        double cost = approachDist + haversine(lat, lon, entryLat, entryLon);
                        auto old = terminalCosts.find(entryNode);
                        if (old == terminalCosts.end() || cost < old->second) {
                            terminalCosts[entryNode] = cost;
                            terminalIndex[entryNode] = candidates.size();
                        }
                    }
                    candidates.push_back(std::move(cand));
                    return;
                }
                bool havePath = false;
                std::vector<std::tuple<std::string, std::string, std::string>> pathEdges;
                if (!holdNode.empty() && !entryNode.empty()) {
                    if (holdNode == entryNode) {
                        havePath = true;
                    } else {
                        std::string key = holdNode + "|" + entryNode;
                        auto cit = routeCache.find(key);
                        if (cit != routeCache.end()) {
                            havePath = cit->second.first;
                            pathEdges = cit->second.second;
                        } else {
                            havePath = findRouteInternal(holdNode, entryNode, pathEdges, params.routeType);
                            routeCache[key] = {havePath, pathEdges};
                        }
                    }
                }
                cand.connected = havePath;
                cand.pathEdges = pathEdges;
                if (havePath) {
                    double pathDist = 0.0;
                    double prevNodeLat = holdLat, prevNodeLon = holdLon;
                    double hnLat = 0.0, hnLon = 0.0;
                    if (!holdNode.empty() && getGraphNodeCoord(holdNode, hnLat, hnLon)) {
                        prevNodeLat = hnLat;
                        prevNodeLon = hnLon;
                    }
                    for (const auto& edge : pathEdges) {
                        double lat = 0.0, lon = 0.0;
                        if (!getGraphNodeCoord(std::get<1>(edge), lat, lon)) continue;
                        pathDist += haversine(prevNodeLat, prevNodeLon, lat, lon);
                        prevNodeLat = lat;
                        prevNodeLon = lon;
                    }
                    cand.pathDist = pathDist;
                    cand.totalDist = missedDist + pathDist + approachDist;
                }
                candidates.push_back(std::move(cand));
            };
            if (!allowed.empty()) {
                auto stars = altData->stars.find(altRwy);
                if (stars == altData->stars.end()) stars = altData->stars.find("default");
                if (stars != altData->stars.end()) for (const auto& name : stars->second) {
                    if (name == "DEFAULT") continue;
                    auto seq = buildStarSequence(altData, name, altRwy);
                    auto join = std::find_if(seq.begin(), seq.end(), [&](const auto& fix) {
                        return fix.name == app.front().name;
                    });
                    if (join == seq.end() || join == seq.begin()) continue;
                    seq.erase(join, seq.end());
                    seq.insert(seq.end(), app.begin(), app.end());
                    consider(std::move(seq), name);
                }
            }
            consider(app, "");
        }
    }

    auto pickBest = [&](bool requireConnected) -> AltCandidate* {
        AltCandidate* best = nullptr;
        double bestDist = 1e18;
        for (auto& c : candidates) {
            if (requireConnected && !c.connected) continue;
            double d = requireConnected ? c.totalDist : c.directTotal;
            if (d < bestDist) {
                bestDist = d;
                best = &c;
            }
        }
        return best;
    };
    AltCandidate* chosen = nullptr;
    if (allowed.empty()) {
        chosen = pickBest(true);
    } else if (!holdNode.empty() && !terminalCosts.empty()) {
        RouteEdges edges;
        std::string start, end;
        if (shortestConnection({{holdNode, 0.0}}, terminalCosts, params.routeType, edges, start, end)) {
            chosen = &candidates[terminalIndex.at(end)];
            chosen->pathEdges = std::move(edges);
            chosen->connected = true;
            double lat, lon;
            if (getGraphNodeCoord(start, lat, lon) && haversine(holdLat, holdLon, lat, lon) > 0.1)
                addWp(getWaypointTypeFromNodeKey(start), nodeNameFromKey(start), "DCT", lat, lon, "ALTN");
        }
    }
    if (!chosen) chosen = pickBest(false);
    if (!chosen && !allowed.empty()) {
        errorOut = "No approach for eligible alternate runways";
        return false;
    }

    if (chosen) {
        if (chosen->connected) {
            for (const auto& edge : chosen->pathEdges) {
                double lat = 0.0, lon = 0.0;
                if (!getGraphNodeCoord(std::get<1>(edge), lat, lon)) continue;
                std::string nm = nodeNameFromKey(std::get<1>(edge));
                if (nm.empty()) continue;
                addWp(getWaypointTypeFromNodeKey(std::get<1>(edge)), nm,
                      upperStr(trimStr(std::get<2>(edge))), lat, lon, "ALTN");
            }
        }
        for (size_t i=0; i<chosen->seq.size(); ++i) {
            const auto& fix = chosen->seq[i];
            double lat = 0.0, lon = 0.0;
            if (!fixCoord(fix, alt, lat, lon)) continue;
            addWp(getWaypointTypeForLeg(fix.name, fix.region, fix.section), fix.name,
                  i < chosen->starCount ? chosen->star : chosen->app, lat, lon, "ALTN", fix.limits);
        }
        result.alternateStar = chosen->star;
        result.connected = chosen->connected;
        result.alternateApproach = chosen->app;
        result.alternateRunway = chosen->rwy;
    }

    double altLat = altData->lat, altLon = altData->lon;
    if (std::abs(altLat) < 0.01 && std::abs(altLon) < 0.01) getCoord(alt, altLat, altLon);
    addWp("1", alt, "ADES", altLat, altLon, "ALTN");
    result.missedApproach = chosenMissedApp;
    result.missedRunway = (missedRwy == "default") ? missedRunwayFix : missedRwy;
    result.waypoints = std::move(altWps);
    double totalDist = 0.0;
    for (size_t i = 1; i < result.waypoints.size(); ++i) {
        totalDist += haversine(result.waypoints[i - 1].lat, result.waypoints[i - 1].lon,
                               result.waypoints[i].lat, result.waypoints[i].lon);
    }
    result.distanceNm = totalDist;
    if (result.waypoints.size() < 2) {
        errorOut = "No alternate route found";
        return false;
    }
    return true;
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
