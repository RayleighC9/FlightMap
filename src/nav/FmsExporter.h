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
#include <vector>

#include "nav/NavDataService.h"

namespace flightmap {

/**
 * @brief FMS 
 *
 *  app.py /api/export_fms 
 * - I, 1100 Version, CYCLE, ADEP, ADES, 
 * - type name airway 0.000000 lat lon
 * - lat/lon 6
 */
class FmsExporter {
public:
    /**
     * @brief  FMS 
     * @param params FMS 
     * @return FMS 
     */
    static std::string generate(const FmsExportParams& params);

    /**
     * @brief  FMS 
     * @param params FMS 
     * @param outputDir X-Plane Output/FMS plans
     * @param errorOut 
     * @return true 
     */
    static bool writeToFile(const FmsExportParams& params, const std::string& outputDir,
                            std::string& errorOut);
};

} // namespace flightmap
