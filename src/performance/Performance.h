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
#include "Takeoff.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace flightmap::takeoff {
using std::string;
inline constexpr char estimateWarning[] =
    "PERFORMANCE ESTIMATES MAY BE INACCURATE.\nFOR FLIGHT SIMULATION ONLY.";
constexpr double pi=3.141592653589793, kt=1852./3600, gravity=9.80665;
constexpr double missing=std::numeric_limits<double>::quiet_NaN();
struct Table {
    double n=missing;
    string text;
    std::vector<Table> rows;
    std::map<string,Table> fields;
    const Table& operator[](const string& key) const { return fields.at(key); }
    const Table& operator[](size_t i) const { return rows.at(i); }
    const Table* find(const string& key) const {
        auto it=fields.find(key);
        return it==fields.end()?nullptr:&it->second;
    }
};
struct Flap { string name; double lift, drag; };
struct Aircraft {
    string type,name,engine,series;
    double thrust=0,reference=0,area=0,span=0,minKg=0,maxKg=0;
    double landingIas=0,landingDistance=0;
    bool preferred=false;
    std::vector<Flap> flaps;
    const Table* ff=nullptr;
    string id() const {return type+"/"+engine;}
    bool airbus() const {return type[0]=='A';}
    bool opt() const {return id()=="B738/CFM56-7B26";}
    bool neo() const {return id()=="A20N/LEAP-1A26/26E1";}
    bool ceo() const {return id()=="A320/CFM56-5B4";}
};
struct Runway {
    string end;
    double feet,heading,elev,opposite,lat,lon,lat2,lon2,airportElev;
    string iata;
    bool measured=false;
};
struct Database {
    using Models = std::map<string,Aircraft>;
    Table data;
    Models aircraft,landing;
    std::map<string,std::vector<Runway>> airports;
    explicit Database(const string& webRoot);
    Database(const Database&)=delete;
    static std::shared_ptr<const Database> acquire(const string& webRoot,bool forLanding);
};
struct Input {
    double mass,length,heading,elev,slope,windDir,wind,oat,qnh;
    string flap,rating,bleeds,ice;
    bool wet,flex,improved;
};
struct Env {
    double head,cross,height,pressure,density;
};
Env atmosphere(const Input&);
struct Setting {
    string rating;
    int temp=-999,boost=0;
    double factor=1;
    bool reduced() const {return temp!=-999;}
};
struct Speeds {
    double v1=0,vr=0,v2=0;
    bool boundary=false;
    bool valid() const {return v1>0 && v1<=vr && vr<=v2 && std::isfinite(v2);}
};
struct Result {
    Speeds speeds;
    string flap;
    double field=std::numeric_limits<double>::infinity(),stop=0,gradient=0;
    bool covered=false;
    double decide=0,go=0;
    bool valid() const {return std::isfinite(field) && speeds.valid();}
};
struct Output {
    Result result;
    Setting setting;
    Env env;
    double runwayLimit=0;
    string bleeds,ice;
    std::vector<string> messages;
};
struct Engine {
    const Database& db;
    const Aircraft& plane;
    Output calculate(Input x) const;
    Speeds speeds(const Input&,const Env&,const Flap&,const Setting&) const;
    Result predict(const Input&,const Env&,const Flap&,const Setting&,double thrust,bool generic=false) const;
    double scale(const Input&,const Env&) const;
};
struct Envelope {
    double start=0,top=-999,loss=.007,mtow=0;
    bool climb=false,boundary=false;
};
Envelope neoLimits(const Database&,const Input&,const Env&,const Flap&,double wind);
double grid(const Table&,std::initializer_list<double> axes);
}
