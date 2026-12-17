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
#include <tuple>

namespace flightmap {

/**
 * @brief Dijkstra 
 *
 *  app.py find_route()  heapq 
 * -  priority queue  Dijkstra 
 * -  = 
 * - visited set 
 * - 
 */
class RouteFinder {
public:
    using Graph = std::unordered_map<std::string, std::vector<std::tuple<std::string, std::string, double>>>;
    using PathEdges = std::vector<std::tuple<std::string, std::string, std::string>>;  // (from, to, airway)

    /**
     * @brief Dijkstra  app.py find_route
     * @param graph 
     * @param startFix 
     * @param endFix 
     * @param pathEdges [out] 
     * @return true 
     */
    static bool findRoute(const Graph& graph, const std::string& startFix,
                          const std::string& endFix, PathEdges& pathEdges);

    /**
     * @brief 
     * @param graph 
     * @param startFix 
     * @param endFix 
     * @param pathEdges [out] 
     * @return true 
     */
    static bool findRouteBidirectional(const Graph& graph, const std::string& startFix,
                                       const std::string& endFix, PathEdges& pathEdges);
};

} // namespace flightmap
