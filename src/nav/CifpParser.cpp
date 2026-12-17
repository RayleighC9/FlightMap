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
#endif

#include "nav/CifpParser.h"

#include <fstream>
#include <sstream>
#include <regex>
#include <set>
#include <algorithm>
#include <iostream>
#include <cmath>

namespace flightmap {

double CifpParser::parseArincLat(const std::string& field) {

    std::regex latRe(R"(([NS])(\d{2})(\d{2})(\d{2}\.?\d*))");
    std::smatch m;
    if (std::regex_match(field, m, latRe)) {
        double val = std::stod(m[2]) + std::stod(m[3]) / 60.0 + std::stod(m[4]) / 360000.0;
        if (m[1].str() == "S") val = -val;
        return val;
    }
    return 0.0;
}

double CifpParser::parseArincLon(const std::string& field) {

    std::regex lonRe(R"(([EW])(\d{3})(\d{2})(\d{2}\.?\d*))");
    std::smatch m;
    if (std::regex_match(field, m, lonRe)) {
        double val = std::stod(m[2]) + std::stod(m[3]) / 60.0 + std::stod(m[4]) / 360000.0;
        if (m[1].str() == "W") val = -val;
        return val;
    }
    return 0.0;
}

bool CifpParser::parse(const std::string& filepath,
                        std::vector<std::string>& runways,
                        std::unordered_map<std::string, std::vector<std::string>>& sids,
                        std::unordered_map<std::string, std::vector<std::string>>& stars,
                        std::unordered_map<std::string, std::vector<std::string>>& approaches,
                        std::unordered_map<std::string, std::string>& sidTransitions,
                        std::unordered_map<std::string, std::string>& starTransitions,
                        std::unordered_map<std::string, std::vector<std::string>>& appTransitions,
                        double& airportLat, double& airportLon) {
    std::ifstream file(filepath);
    if (!file.is_open()) return false;


    struct Row { std::vector<std::string> parts; };
    std::unordered_map<std::string, std::vector<Row>> sidRows;
    std::unordered_map<std::string, std::vector<Row>> starRows;

    std::string line;
    while (std::getline(file, line)) {
        // trim
        size_t ps = line.find_first_not_of(" \t\r\n");
        if (ps == std::string::npos) continue;
        size_t pe = line.find_last_not_of(" \t\r\n");
        line = line.substr(ps, pe - ps + 1);
        if (line.empty() || line[0] == '#' || line.compare(0, 2, "//") == 0) continue;

        // CSV split
        std::vector<std::string> parts;
        std::stringstream ss(line);
        std::string part;
        while (std::getline(ss, part, ',')) {
            size_t p = part.find_first_not_of(" \t");
            size_t q = part.find_last_not_of(" \t");
            if (p != std::string::npos) part = part.substr(p, q - p + 1);
            parts.push_back(part);
        }
        if (parts.empty()) continue;

        std::string rid = parts[0];
        std::transform(rid.begin(), rid.end(), rid.begin(), ::toupper);

        // RWY record
        if (rid.compare(0, 4, "RWY:") == 0) {
            std::string rwyName = rid.substr(4);
            if (!rwyName.empty() && std::find(runways.begin(), runways.end(), rwyName) == runways.end()) {
                runways.push_back(rwyName);
            }
            // Extract airport coordinates after semicolon
            size_t semi = line.find(';');
            if (semi != std::string::npos) {
                std::string cpart = line.substr(semi + 1);
                while (!cpart.empty() && cpart.back() == ';') cpart.pop_back();
                std::stringstream cs(cpart);
                std::string cf1, cf2;
                std::getline(cs, cf1, ',');
                std::getline(cs, cf2, ',');
                auto t = [](std::string& s) {
                    size_t p = s.find_first_not_of(" \t");
                    size_t q = s.find_last_not_of(" \t");
                    if (p != std::string::npos) s = s.substr(p, q - p + 1);
                };
                t(cf1); t(cf2);
                if (!cf1.empty() && !cf2.empty()) {
                    double lat = parseArincLat(cf1);
                    double lon = parseArincLon(cf2);
                    if (std::abs(lat) > 0.01 || std::abs(lon) > 0.01) {
                        airportLat = lat;
                        airportLon = lon;
                    }
                }
            }
            continue;
        }

        // SID
        if (rid.compare(0, 4, "SID:") == 0 && parts.size() >= 4) {
            std::string name = parts[2];
            std::string rwy = parts[3];
            if (!name.empty()) {
                sidRows[name].push_back({parts});
                if (rwy.compare(0, 2, "RW") != 0) rwy = "default";
                if (std::regex_match(name, std::regex("^[A-Z0-9./]+$"))) {
                    sids[rwy].push_back(name);
                }
            }
            continue;
        }

        // STAR
        if (rid.compare(0, 5, "STAR:") == 0 && parts.size() >= 4) {
            std::string name = parts[2];
            std::string rwy = parts[3];
            if (!name.empty()) {
                starRows[name].push_back({parts});
                if (rwy.compare(0, 2, "RW") != 0) rwy = "default";
                if (std::regex_match(name, std::regex("^[A-Z0-9./]+$"))) {
                    stars[rwy].push_back(name);
                }
            }
            continue;
        }

        // APPCH
        if (rid.compare(0, 6, "APPCH:") == 0 && parts.size() >= 3) {
            std::string name = parts[2];
            std::string subtype = (parts.size() > 1) ? parts[1] : "";
            std::string rwy = "default";
            std::smatch m;
            if (std::regex_match(name, m, std::regex("^[A-Z](\\d+[LCR]?)"))) {
                rwy = "RW" + m[1].str();
            }
            if (!name.empty() && std::regex_match(name, std::regex("^[A-Z0-9./-]+$"))) {
                approaches[rwy].push_back(name);
            }
            if (subtype == "A" && parts.size() >= 4) {
                std::string tf = parts[3];
                if (!tf.empty() && std::regex_match(tf, std::regex("^[A-Z0-9]+$"))) {
                    appTransitions[name].push_back(tf);
                }
            }
            continue;
        }
    }

    // SID transitions: last common fix
    for (const auto& [name, rows] : sidRows) {
        std::string last;
        for (const auto& row : rows) {
            std::string rwyF = (row.parts.size() > 3) ? row.parts[3] : "";
            std::string wp = (row.parts.size() > 4) ? row.parts[4] : "";
            if (rwyF.empty() && !wp.empty() && std::regex_match(wp, std::regex("^[A-Z0-9]+$"))) {
                last = wp;
            }
        }
        if (!last.empty()) sidTransitions[name] = last;
    }

    // STAR transitions: first fix of first row
    for (const auto& [name, rows] : starRows) {
        if (!rows.empty()) {
            std::string wp = (rows[0].parts.size() > 4) ? rows[0].parts[4] : "";
            if (!wp.empty() && std::regex_match(wp, std::regex("^[A-Z0-9]+$"))) {
                starTransitions[name] = wp;
            }
        }
    }

    // Fallback runways
    if (runways.empty()) {
        std::set<std::string> all;
        for (const auto& [r, _] : sids) if (r != "default") all.insert(r);
        for (const auto& [r, _] : stars) if (r != "default") all.insert(r);
        runways.assign(all.begin(), all.end());
        if (runways.empty()) runways.push_back("default");
    }

    // Deduplicate & default
    auto dedupe = [](std::unordered_map<std::string, std::vector<std::string>>& m) {
        for (auto& [k, v] : m) {
            std::vector<std::string> d;
            std::set<std::string> s;
            for (const auto& x : v) if (s.insert(x).second) d.push_back(x);
            v = d.empty() ? std::vector<std::string>{"DEFAULT"} : d;
        }
    };
    dedupe(sids);
    dedupe(stars);
    dedupe(approaches);

    for (auto& [k, v] : appTransitions) {
        std::vector<std::string> d;
        std::set<std::string> s;
        for (const auto& x : v) if (s.insert(x).second) d.push_back(x);
        v = d;
    }

    return true;
}

} // namespace flightmap
