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
#include <unordered_map>

namespace flightmap {

/**
 * @brief CIFP CSV 
 *
 *  app.py parse_cifp() 
 * - CSV RWY/SID/STAR/APPCH
 * - ARINC 424 
 * - SID/STAR 
 * - 
 */
struct CifpParser {

    /**
     * @brief  CIFP 
     * @param filepath CIFP  ( .../CIFP/ZBAA.dat)
     * @param data  [out] 
     * @return true 
     *
     *  app.py parse_cifp(icao) 
     * 1.  (#, //)
     * 2. RWY:  -> runways  + 
     * 3. SID:  -> sids map + 
     * 4. STAR:  -> stars map + 
     * 5. APPCH:  -> approaches map + 
     * 6. SID = , STAR = 
     * 7. 
     */
    static bool parse(const std::string& filepath,
                      std::vector<std::string>& runways,
                      std::unordered_map<std::string, std::vector<std::string>>& sids,
                      std::unordered_map<std::string, std::vector<std::string>>& stars,
                      std::unordered_map<std::string, std::vector<std::string>>& approaches,
                      std::unordered_map<std::string, std::string>& sidTransitions,
                      std::unordered_map<std::string, std::string>& starTransitions,
                      std::unordered_map<std::string, std::vector<std::string>>& appTransitions,
                      double& airportLat, double& airportLon);

    /**
     * @brief ARINC 424 
     *
     * : Nddmmss.s  Edddmmss.s
     * 3209 = 32.09
     * : dd + mm/60 + ss/360000
     *
     *  app.py 
     */
    static double parseArincLat(const std::string& field);
    static double parseArincLon(const std::string& field);
};

} // namespace flightmap
