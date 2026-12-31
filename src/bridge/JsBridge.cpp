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

#include "bridge/JsBridge.h"
#include "core/Log.h"
#include "nav/NavDataService.h"
#include "nav/FmsExporter.h"

#include <sstream>
#include <iostream>
#include <algorithm>
#include <cstring>

namespace flightmap {


namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c;
        }
    }
    return out;
}

std::string jsonString(const std::string& s) {
    return "\"" + jsonEscape(s) + "\"";
}

std::string jsonDouble(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.8f", v);

    std::string s(buf);
    auto dot = s.find('.');
    if (dot != std::string::npos) {
        auto last = s.find_last_not_of('0');
        if (last > dot) s = s.substr(0, last + 1);
        else s = s.substr(0, dot + 2); // keep at least .0
    }
    return s;
}

std::string jsonBool(bool v) { return v ? "true" : "false"; }


class JsonBuilder {
public:
    JsonBuilder& add(const std::string& key, const std::string& val) {
        if (!first_) parts_ += ",";
        first_ = false;
        parts_ += jsonString(key) + ":" + val;
        return *this;
    }
    JsonBuilder& addStr(const std::string& key, const std::string& val) {
        return add(key, jsonString(val));
    }
    JsonBuilder& addNum(const std::string& key, double val) {
        return add(key, jsonDouble(val));
    }
    JsonBuilder& addBool(const std::string& key, bool val) {
        return add(key, jsonBool(val));
    }
    std::string build() { return "{" + parts_ + "}"; }
private:
    std::string parts_;
    bool first_ = true;
};


class JsonArrayBuilder {
public:
    JsonArrayBuilder& add(const std::string& val) {
        if (!first_) parts_ += ",";
        first_ = false;
        parts_ += val;
        return *this;
    }
    std::string build() { return "[" + parts_ + "]"; }
private:
    std::string parts_;
    bool first_ = true;
};



class SimpleJsonParser {
public:
    explicit SimpleJsonParser(const std::string& input) : pos_(0), data_(input) {}

    std::string getString(const std::string& key) {
        findKey(key);
        if (!found_) return "";
        skipWhitespace();
        if (pos_ < data_.size() && data_[pos_] == '"') {
            pos_++;
            std::string val;
            while (pos_ < data_.size() && data_[pos_] != '"') {
                if (data_[pos_] == '\\') { pos_++; if (pos_ < data_.size()) val += data_[pos_++]; }
                else val += data_[pos_++];
            }
            if (pos_ < data_.size()) pos_++;
            return val;
        }
        return "";
    }

    double getDouble(const std::string& key) {
        std::string s = getString(key);
        if (s.empty()) {

            findKey(key);
            if (!found_) return 0.0;
            skipWhitespace();
            std::string num;
            while (pos_ < data_.size() && (std::isdigit(data_[pos_]) || data_[pos_] == '.' || data_[pos_] == '-' || data_[pos_] == '+'))
                num += data_[pos_++];
            if (!num.empty()) return std::stod(num);
            return 0.0;
        }
        return std::stod(s);
    }


    std::string getRaw(const std::string& key) {
        findKey(key);
        if (!found_) return "";
        skipWhitespace();
        if (pos_ >= data_.size()) return "";
        char start = data_[pos_];
        if (start == '"') {

            pos_++;
            std::string val = "\"";
            while (pos_ < data_.size() && data_[pos_] != '"') {
                if (data_[pos_] == '\\') { val += data_[pos_++]; if (pos_ < data_.size()) val += data_[pos_++]; }
                else val += data_[pos_++];
            }
            val += '"';
            if (pos_ < data_.size()) pos_++;
            return val;
        } else if (start == '[' || start == '{') {

            char close = (start == '[') ? ']' : '}';
            pos_++;
            int depth = 1;
            std::string val(1, start);
            while (pos_ < data_.size() && depth > 0) {
                if (data_[pos_] == start) depth++;
                if (data_[pos_] == close) depth--;
                val += data_[pos_++];
            }
            return val;
        } else {

            std::string val;
            while (pos_ < data_.size() && data_[pos_] != ',' && data_[pos_] != '}' && data_[pos_] != ']') {
                val += data_[pos_++];
            }
            // trim
            size_t e = val.find_last_not_of(" \t\r\n");
            if (e != std::string::npos) val = val.substr(0, e + 1);
            return val;
        }
    }

private:
    size_t pos_;
    std::string data_;
    bool found_ = false;

    void skipWhitespace() {
        while (pos_ < data_.size() && (data_[pos_] == ' ' || data_[pos_] == '\t' || data_[pos_] == '\n' || data_[pos_] == '\r'))
            pos_++;
    }

    void findKey(const std::string& key) {
        pos_ = 0;
        found_ = false;
        std::string search = "\"" + key + "\"";
        size_t kp = data_.find(search, pos_);
        if (kp == std::string::npos) return;
        pos_ = kp + search.size();

        skipWhitespace();
        if (pos_ < data_.size() && data_[pos_] == ':') {
            pos_++;
            found_ = true;
        }
    }
};

} // anonymous namespace



JsBridge::JsBridge() {
    registerHandlers();
}

JsBridge::~JsBridge() = default;

void JsBridge::registerHandlers() {
    handlers_["getAirport"] = [](const std::string& params) {
        return handleGetAirport(NavDataService::instance(), params);
    };
    handlers_["findRoute"] = [](const std::string& params) {
        return handleFindRoute(NavDataService::instance(), params);
    };
    handlers_["exportFms"] = [](const std::string& params) {
        return handleExportFms(NavDataService::instance(), params);
    };
    handlers_["getCycle"] = [](const std::string& params) {
        return handleGetCycle(NavDataService::instance(), params);
    };
}

void JsBridge::registerHandler(const std::string& action, RequestHandler handler) {
    handlers_[action] = handler;
}




std::string waypointToJsonStr(const Waypoint& wp) {
    JsonBuilder j;
    j.addStr("type", wp.type)
     .addStr("name", wp.name)
     .addStr("airway", wp.airway)
     .addNum("lat", wp.lat)
     .addNum("lon", wp.lon)
     .addStr("section", wp.section)
     .addNum("minFt", wp.limits.minFt).addNum("maxFt", wp.limits.maxFt)
     .addNum("minKt", wp.limits.minKt).addNum("maxKt", wp.limits.maxKt);
    return j.build();
}


std::string cifpToJsonStr(const CifpAirportData& data) {
    JsonBuilder obj;

    // runways
    JsonArrayBuilder rwys;
    for (const auto& r : data.runways) rwys.add(jsonString(r));
    obj.add("runways", rwys.build());

    // sids
    JsonBuilder sidsObj;
    for (const auto& [rwy, list] : data.sids) {
        JsonArrayBuilder arr;
        for (const auto& s : list) arr.add(jsonString(s));
        sidsObj.add(rwy, arr.build());
    }
    obj.add("sids", sidsObj.build());

    // stars
    JsonBuilder starsObj;
    for (const auto& [rwy, list] : data.stars) {
        JsonArrayBuilder arr;
        for (const auto& s : list) arr.add(jsonString(s));
        starsObj.add(rwy, arr.build());
    }
    obj.add("stars", starsObj.build());

    // approaches
    JsonBuilder appsObj;
    for (const auto& [rwy, list] : data.approaches) {
        JsonArrayBuilder arr;
        for (const auto& a : list) arr.add(jsonString(a));
        appsObj.add(rwy, arr.build());
    }
    obj.add("approaches", appsObj.build());

    // transitions
    JsonBuilder sidT;
    for (const auto& [name, fix] : data.sidTransitions)
        sidT.add(name, jsonString(fix));
    obj.add("sid_transitions", sidT.build());

    JsonBuilder starT;
    for (const auto& [name, fix] : data.starTransitions)
        starT.add(name, jsonString(fix));
    obj.add("star_transitions", starT.build());

    JsonBuilder appT;
    for (const auto& [name, list] : data.appTransitions) {
        JsonArrayBuilder arr;
        for (const auto& f : list) arr.add(jsonString(f));
        appT.add(name, arr.build());
    }
    obj.add("app_transitions", appT.build());

    obj.addNum("transitionFt", data.transitionFt).addNum("transitionLevelFt", data.transitionLevelFt);
    obj.addNum("lat", data.lat);
    obj.addNum("lon", data.lon);

    return obj.build();
}



std::string JsBridge::handleRequest(const std::string& requestJson) {
    SimpleJsonParser parser(requestJson);
    std::string action = parser.getString("action");

    auto it = handlers_.find(action);
    if (it == handlers_.end()) {
        JsonBuilder err;
        err.addBool("success", false)
           .addStr("error", "Unknown action: " + action);
        return err.build();
    }


    std::string params = parser.getRaw("params");
    if (params.empty()) params = "{}";

    return it->second(params);
}

void JsBridge::pushAircraftPosition(double lat, double lon, double heading,
                                     double speed, double altitude) {
    if (!jsExecutor_) return;

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "window.onAircraftPosition(%.6f,%.6f,%.2f,%.2f,%.2f);",
                  lat, lon, heading, speed, altitude);

    jsExecutor_(std::string(buf));
}



std::string JsBridge::handleGetAirport(NavDataService& nav, const std::string& params) {
    SimpleJsonParser p(params);
    std::string icao = p.getString("icao");
    if (icao.empty()) {

        icao = params;

        if (!icao.empty() && icao.front() == '"') icao = icao.substr(1);
        if (!icao.empty() && icao.back() == '"') icao.pop_back();
    }
    std::transform(icao.begin(), icao.end(), icao.begin(), ::toupper);

    FM_LOG("handleGetAirport: icao=%s cached=%d", icao.c_str(),
           nav.getAirportInfo(icao) ? 1 : 0);
    auto* data = nav.getAirportInfo(icao);
    if (!data) {
        // Load on demand from CIFP files
        std::string cifpDir = nav.customDataPath() + "/CIFP";
        bool loaded = nav.loadSingleAirport(icao, cifpDir);
        data = nav.getAirportInfo(icao);
        FM_LOG("handleGetAirport: loaded=%d data=%p", (int)(loaded), (void*)data);
        if (data) {
            size_t sidCount = 0;
            for (const auto& [k,v] : data->sids) sidCount += v.size();
            FM_LOG("handleGetAirport: rwys=%zu sids=%zu stars=%zu apps=%zu",
                   data->runways.size(), sidCount,
                   data->stars.size(), data->approaches.size());
        }
    }
    if (!data) {
        JsonBuilder err;
        err.addBool("success", false).addStr("error", "Airport not found");
        return err.build();
    }

    JsonBuilder result;
    result.addBool("success", true)
          .add("data", cifpToJsonStr(*data));
    return result.build();
}

std::string JsBridge::handleFindRoute(NavDataService& nav, const std::string& params) {
    SimpleJsonParser p(params);

    RouteParams rp;
    rp.dep = p.getString("dep");
    rp.arr = p.getString("arr");
    rp.sid = p.getString("sid");
    if (rp.sid.empty()) rp.sid = "DEFAULT";
    rp.star = p.getString("star");
    if (rp.star.empty()) rp.star = "DEFAULT";
    rp.rwyDep = p.getString("rwy_dep");
    if (rp.rwyDep.empty()) rp.rwyDep = "default";
    rp.rwyArr = p.getString("rwy_arr");
    if (rp.rwyArr.empty()) rp.rwyArr = "default";
    rp.app = p.getString("app");
    rp.appTrans = p.getString("app_trans");
    rp.routeType = p.getString("route_type");
    rp.via = p.getString("via");
    rp.join = p.getString("join");
    const auto airportCode = [](const std::string& code) {
        return code.size() == 4 && code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos;
    };
    if (!airportCode(rp.dep) || !airportCode(rp.arr))
        return R"({"success":false,"error":"Invalid airport code"})";

    std::string error;
    NavDataService::SelectedProcedures selected;
    std::vector<NavDataService::RouteOption> alternatives;
    const bool compare = p.getString("alternatives") == "1";
    auto waypoints = nav.buildFullRoute(rp, error, &selected, compare ? &alternatives : nullptr);

    if (waypoints.empty()) {
        JsonBuilder err;
        err.addBool("success", false)
           .addStr("error", error.empty() ? "Route generation failed" : error);
        return err.build();
    }

    auto encode = [](const std::vector<Waypoint>& points) {
        JsonArrayBuilder wps;
        for (const auto& wp : points) wps.add(waypointToJsonStr(wp));
        return wps.build();
    };
    JsonBuilder result;
    result.addBool("success", true)
          .addStr("sid", selected.sid)
          .addStr("star", selected.star)
          .add("waypoints", encode(waypoints));
    if (compare) {
        JsonArrayBuilder options;
        for (const auto& route : alternatives) {
            JsonBuilder item;
            item.addStr("sid", route.procedures.sid).addStr("star", route.procedures.star)
                .add("waypoints", encode(route.waypoints));
            options.add(item.build());
        }
        result.add("alternatives", options.build());
    }
    return result.build();
}

std::string JsBridge::handleExportFms(NavDataService& nav, const std::string& params) {
    SimpleJsonParser p(params);

    FmsExportParams fp;
    fp.dep = p.getString("dep");
    if (fp.dep.empty()) fp.dep = "ZZZZ";
    fp.arr = p.getString("arr");
    if (fp.arr.empty()) fp.arr = "ZZZZ";
    fp.cycle = p.getString("cycle");
    if (fp.cycle.empty()) fp.cycle = nav.getCycle();
    fp.depRwy = p.getString("dep_rwy");
    fp.arrRwy = p.getString("arr_rwy");
    fp.sid = p.getString("sid");
    fp.star = p.getString("star");



    std::string waypointsRaw = p.getRaw("waypoints");
    if (!waypointsRaw.empty() && waypointsRaw.front() == '[') {

        size_t pos = 1;
        int depth = 0;
        std::string elem;
        while (pos < waypointsRaw.size()) {
            char c = waypointsRaw[pos];
            if (c == '{') {
                if (depth > 0) elem += c;
                depth++;
            } else if (c == '}') {
                depth--;
                if (depth == 0) {

                    SimpleJsonParser wp(elem);
                    Waypoint w;
                    w.type = wp.getString("type");
                    if (w.type.empty()) w.type = "11";
                    w.name = wp.getString("name");
                    if (w.name.empty()) w.name = "FIX";
                    w.airway = wp.getString("airway");
                    if (w.airway.empty()) w.airway = "DRCT";
                    w.lat = wp.getDouble("lat");
                    w.lon = wp.getDouble("lon");
                    w.section = wp.getString("section");
                    fp.waypoints.push_back(w);
                    elem.clear();
                } else {
                    elem += c;
                }
            } else if (depth > 0) {
                elem += c;
            }
            pos++;
        }
    }

    if (fp.waypoints.empty()) {
        JsonBuilder err;
        err.addBool("success", false).addStr("error", "No waypoints");
        return err.build();
    }


    std::string fmsDir = nav.fmsOutputPath();
    std::string error;
    bool success = nav.exportFmsToFile(fp, fmsDir, error);

    if (!success) {
        JsonBuilder err;
        err.addBool("success", false)
           .addStr("error", error.empty() ? "Export failed" : error);
        return err.build();
    }

    std::string filePath = fmsDir + "/" + fp.dep + fp.arr + "01.fms";
    JsonBuilder result;
    result.addBool("success", true)
          .addStr("path", filePath);
    return result.build();
}

std::string JsBridge::handleGetCycle(NavDataService& nav, const std::string& params) {
    JsonBuilder result;
    result.addBool("success", true)
          .addStr("cycle", nav.getCycle());
    return result.build();
}

} // namespace flightmap
