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

namespace flightmap {

// Emit the OFP contents as compact fetcher JSON. XML containers are retained,
// repeated siblings become arrays and empty leaf elements become {}.
bool rayleighBriefXmlToJson(const std::string& xml, std::string& jsonOut);

// Derive a local X-Plane 1100 plan and advertise its loopback URL in the OFP.
bool validXpnName(const std::string& name);
bool buildLocalXpn(std::string& xml, int port, std::string& filename, std::string& content,
                   bool generateFile = true);

} // namespace flightmap
