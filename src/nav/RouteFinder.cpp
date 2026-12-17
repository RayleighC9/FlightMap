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

#include "nav/RouteFinder.h"

#include <queue>
#include <set>
#include <algorithm>

namespace flightmap {

bool RouteFinder::findRoute(const Graph& graph, const std::string& startFix,
                             const std::string& endFix, PathEdges& pathEdges) {
    auto startIt = graph.find(startFix);
    auto endIt = graph.find(endFix);
    if (startIt == graph.end() || endIt == graph.end()) return false;

    // Dijkstra: priority_queue (distance, current)
    using Entry = std::pair<double, std::string>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> pq;
    std::set<std::string> visited;


    std::unordered_map<std::string, std::pair<std::string, std::string>> prev;

    pq.push({0.0, startFix});
    prev[startFix] = {"", ""};

    while (!pq.empty()) {
        auto [dist, current] = pq.top();
        pq.pop();

        if (!visited.insert(current).second) continue;
        if (current == endFix) break;

        auto git = graph.find(current);
        if (git == graph.end()) continue;

        for (const auto& [neighbor, awy, segDist] : git->second) {
            if (visited.count(neighbor)) continue;
            double newDist = dist + segDist;

            if (prev.find(neighbor) == prev.end() || newDist < dist) {
                prev[neighbor] = {current, awy};
                pq.push({newDist, neighbor});
            }
        }
    }


    if (prev.find(endFix) == prev.end()) return false;

    std::vector<std::pair<std::string, std::string>> revEdges;
    std::string cur = endFix;
    while (cur != startFix) {
        auto pit = prev.find(cur);
        if (pit == prev.end() || pit->second.first.empty()) break;
        revEdges.push_back({pit->second.first, cur});
        cur = pit->second.first;
    }
    std::reverse(revEdges.begin(), revEdges.end());

    for (const auto& [from, to] : revEdges) {
        auto pit = prev.find(to);
        if (pit != prev.end()) {
            pathEdges.push_back({from, to, pit->second.second});
        }
    }

    return !pathEdges.empty();
}

bool RouteFinder::findRouteBidirectional(const Graph& graph, const std::string& startFix,
                                          const std::string& endFix, PathEdges& pathEdges) {

    if (findRoute(graph, startFix, endFix, pathEdges)) return true;


    PathEdges revPath;
    if (findRoute(graph, endFix, startFix, revPath)) {

        for (auto it = revPath.rbegin(); it != revPath.rend(); ++it) {
            pathEdges.push_back({std::get<1>(*it), std::get<0>(*it), std::get<2>(*it)});
        }
        return true;
    }

    return false;
}

} // namespace flightmap
