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
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace flightmap {

// Only the HTTP server's serial request loop handles briefing files.
// Each snapshot owns all the objects referenced by its download URLs.
class BriefingStore {
public:
    BriefingStore(std::string dir, std::string legacy, int port);
    bool stage(const std::string& body, const std::function<bool(const std::string&)>& commit = {});
    std::string preview(const std::string& pdf, const std::string& part) const;
    void clearCurrent() { cleared_ = true; }
    bool exportPlan(const std::string& body, const std::string& xmlSize);
    std::string latestXml();
    std::string download(const std::string& name);
    std::string image(const std::string& name);
    bool saveImage(const std::string& name, const std::string& data);

private:
    struct Plan {
        std::string xml, xpn, pdf;
        std::map<std::string, std::string> images;
        std::vector<std::string> objects;
        bool requested = false;
    };
    bool prepare(Plan& plan) const;
    void publish(Plan plan);
    bool saveXml(const Plan& plan) const;
    void prune() const;
    std::string dir_, legacy_;
    int port_;
    bool cleared_ = false;
    std::deque<Plan> plans_;
};

} // namespace flightmap
