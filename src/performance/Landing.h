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
#include "Performance.h"

namespace flightmap::takeoff {
struct LandingOptions {
    string brakes="AUTO";
    bool reverse=true;
    int additive=5;
};
struct LandingResult {
    string flap,brakes;
    double vref,vapp,actual,factored,limit;
};
LandingResult land(const Aircraft&,const Input&,const LandingOptions&);
string landingReport(const Aircraft&,const Runway&,const Input&,const LandingOptions&,
                     const Fields&,bool approximate,Fields& summary);
struct LandingTables {
    std::vector<Fields> dry,wet;
    std::vector<Fields> comparisons;
    std::vector<Fields> corrections;
};
void landingRunway(const Aircraft&,const Input&,Fields& runway,LandingTables&,bool planned);
}
