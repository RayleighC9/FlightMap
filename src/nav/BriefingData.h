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
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>
#include <string>

namespace flightmap {
// Read the user's installed data in place. Center polygons are a simulator
// approximation to FIRs. Do not infer FIRs from the airport ICAO prefix.
class BriefingData {
public:
    struct Point { double lat, lon; };
    struct Beacon { Point p; int type; std::string region; int frequency; };
    struct Zone {
        std::string code, name;
        double south=90, north=-90, west=360, east=-360;
        std::vector<Point> ring;
        void add(Point p) {
            if (!ring.empty()) p.lon = ring.back().lon + std::remainder(p.lon-ring.back().lon,360.);
            ring.push_back(p);
            south=std::min(south,p.lat); north=std::max(north,p.lat);
            west=std::min(west,p.lon); east=std::max(east,p.lon);
        }
        bool contains(Point p) const {
            if (p.lat<south || p.lat>north) return false;
            if (p.lon<west) p.lon+=360;
            else if (p.lon>east) p.lon-=360;
            if (p.lon<west || p.lon>east) return false;
            bool inside=false;
            for (size_t i=0,j=ring.size()-1;i<ring.size();j=i++) {
                const auto &a=ring[i], &b=ring[j];
                if ((a.lat>p.lat)!=(b.lat>p.lat) &&
                    p.lon<(b.lon-a.lon)*(p.lat-a.lat)/(b.lat-a.lat)+a.lon) inside=!inside;
            }
            return inside;
        }
    };
    struct Entry { const Zone* zone; Point p; double fraction; };
    struct Leg { const Zone* zone=nullptr; int mora=0; std::vector<Entry> entries; };
    std::vector<Zone> zones;
    std::unordered_multimap<std::string,Beacon> fixes;
    int moraFt[180][360]{};

    void load(const std::string& base) {
        zones.clear();
        fixes.clear();
        for (auto& row:moraFt) std::fill_n(row,360,0);
        auto open=[&](const std::string& file,bool scenery=false) {
            std::ifstream f(base+"/"+file);
            if (!f) f.open(base+"/../Resources/default "+(scenery?"scenery/":"data/")+file);
            return f;
        };
        std::string line;
        auto m=open("earth_mora.dat");
        while (std::getline(m,line)) {
            std::istringstream row(line);
            int y,x;
            if (!(row>>y>>x) || y < -90 || y>=90 || x < -180 || x>=180) continue;
            std::string v;
            while (x<180 && row>>v) {
                if (v.size()==3 && v.find_first_not_of("0123456789")==std::string::npos)
                    moraFt[y+90][x+180]=std::stoi(v)*100;
                ++x;
            }
        }
        auto atc=open("1200 atc data/Earth nav data/atc.dat",true);
        std::string code,name,role;
        Zone z;
        while (std::getline(atc,line)) {
            std::istringstream row(line);
            std::string key;
            row>>key;
            if (key=="CONTROLLER") { code.clear(); name.clear(); role.clear(); }
            if (key=="FACILITY_ID") row>>code;
            if (key=="NAME") std::getline(row>>std::ws,name);
            if (key=="ROLE") row>>role;
            if (role!="ctr" || code.size()!=4) continue;
            if (key=="AIRSPACE_POLYGON_BEGIN") { z=Zone{}; z.code=code; z.name=name; }
            if (key=="POINT") { Point p; if (row>>p.lat>>p.lon) z.add(p); }
            if (key=="AIRSPACE_POLYGON_END" && z.ring.size()>2) zones.push_back(std::move(z));
        }
    }
    const Beacon* lookup(const std::string& id,Point p,int type) const {
        auto range=fixes.equal_range(id);
        const Beacon* result=nullptr;
        double best=.02*.02;
        for (auto it=range.first;it!=range.second;++it) {
            const auto& b=it->second;
            if (type && b.type!=type) continue;
            double d=std::pow(p.lat-b.p.lat,2)+std::pow(p.lon-b.p.lon,2);
            if (d<best) { result=&b; best=d; }
        }
        return result;
    }
    const Zone* zoneAt(Point p) const {
        for (const auto& z:zones) if (z.contains(p)) return &z;
        return nullptr;
    }
    int grid(Point p) const {
        int lat=int(std::floor(p.lat))+90,lon=int(std::floor(p.lon))+180;
        if (lon==360) lon=0;
        return lat>=0 && lat<180 && lon>=0 && lon<360 ? moraFt[lat][lon] : 0;
    }
    Leg leg(Point a, Point b) const {
        Leg result;
        const double rad=3.141592653589793/180;
        const double dlon=std::remainder(b.lon-a.lon,360.);
        const double lat1=a.lat*rad,lat2=b.lat*rad;
        const double angle=std::acos(std::clamp(std::sin(lat1)*std::sin(lat2)+
            std::cos(lat1)*std::cos(lat2)*std::cos(dlon*rad),-1.,1.));
        auto point=[&](double t) -> Point {
            if (t==0 || angle<1e-9) return a;
            if (t==1) return b;
            double u=std::sin((1-t)*angle),v=std::sin(t*angle);
            double x=u*std::cos(lat1)+v*std::cos(lat2)*std::cos(dlon*rad);
            double y=v*std::cos(lat2)*std::sin(dlon*rad);
            return {std::atan2(u*std::sin(lat1)+v*std::sin(lat2),std::hypot(x,y))/rad,
                    std::remainder(a.lon+std::atan2(y,x)/rad,360.)};
        };
        // Sample the great circle at <= 1 NM, then refine center changes.
        int steps=std::max(1,int(std::ceil(angle/rad*60)));
        auto previous=zoneAt(a);
        bool complete=true;
        for (int i=0;i<=steps;i++) {
            const double t=double(i)/steps;
            Point p=point(t);
            int ft=grid(p);
            if (!ft) complete=false;
            result.mora=std::max(result.mora,ft);
            auto z=zoneAt(p);
            if (i && z && (!previous || z->code!=previous->code)) {
                double lo=double(i-1)/steps,hi=t;
                for (int j=0;j<12;++j) {
                    double mid=(lo+hi)/2;
                    if (z->contains(point(mid))) hi=mid; else lo=mid;
                }
                result.entries.push_back({z,point(hi),hi});
            }
            previous=z;
        }
        if (!complete) result.mora=0;
        result.zone=previous;
        return result;
    }
};
} // namespace flightmap
