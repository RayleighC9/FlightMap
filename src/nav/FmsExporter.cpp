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

#include "nav/FmsExporter.h"

#include <fstream>
#include <cstdio>
#include <iostream>

namespace flightmap {

std::string FmsExporter::generate(const FmsExportParams& params) {
    std::vector<const Waypoint*> exportWps;
    for (const auto& wp : params.waypoints) {
        if (wp.section == "SID" || wp.section == "STAR" || wp.section == "APP") continue;
        exportWps.push_back(&wp);
    }

    std::string content;
    content += "I\n";
    content += "1100 Version\n";
    content += "CYCLE " + (params.cycle.empty() ? "2606" : params.cycle) + "\n";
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

    char buf[256];
    for (const auto* wpp : exportWps) {
        const Waypoint& wp = *wpp;
        std::string typ = wp.type.empty() ? "11" : wp.type;
        std::string name = wp.name.empty() ? "FIX" : wp.name;
        std::string airway = wp.airway.empty() ? "DRCT" : wp.airway;
        std::snprintf(buf, sizeof(buf), "%s %s %s 0.000000 %.6f %.6f\n",
                      typ.c_str(), name.c_str(), airway.c_str(), wp.lat, wp.lon);
        content += buf;
    }

    return content;
}

bool FmsExporter::writeToFile(const FmsExportParams& params, const std::string& outputDir,
                               std::string& errorOut) {
    std::string content = generate(params);
    if (content.empty()) {
        errorOut = "No waypoints to export";
        return false;
    }

    std::string filename = outputDir + "/" + params.dep + params.arr + "01.fms";
    std::ofstream file(filename, std::ios::binary);
    if (!file.is_open()) {
        errorOut = "Cannot write to " + filename;
        return false;
    }

    file.write(content.data(), content.size());
    file.close();

    std::cerr << "[FlightMap] FMS written to " << filename << std::endl;
    return true;
}

} // namespace flightmap
