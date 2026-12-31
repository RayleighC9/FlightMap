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

#include <cstdint>
#include <memory>
#include <string>

namespace flightmap {

// Proxies and caches OpenFreeMap vector map resources (style, TileJSON, tiles,
// glyphs, sprites) into <webRoot>/cache. Downloaded tiles in
// <webRoot>/assets/tiles are served without occupying cache space.
class MapCache {
public:
    MapCache();
    ~MapCache();

    void init(const std::string& webRoot, int port);

    // Handles /mapcache/*, /api/mapcache/* and /api/map_view*. Returns false if
    // the path is not owned by MapCache.
    bool route(const std::string& method, const std::string& path,
               int& statusCode, std::string& contentType, std::string& body,
               const std::string& mapHost);

    // User-Agent required by OpenFreeMap terms: local Windows user + X-Plane12.
    std::string userAgent() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace flightmap
