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
#include "Performance.h"
#include "DataKey.h"
#include <fstream>
#include <filesystem>
#include <sstream>
#include <cstring>
#include <mutex>
#ifdef BUILD_XPLM_PLUGIN
#include "core/Log.h"
#endif
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace flightmap::takeoff {
namespace {
namespace fs=std::filesystem;
fs::path performanceRoot(const string& webRoot){
    auto path=fs::u8path(webRoot).lexically_normal();
    if(!path.has_filename())path=path.parent_path();
    return path.parent_path()/"performance";
}
string decrypt(const fs::path& root,const string& name) {
#ifdef _WIN32
    const string aad="FMT1:"+name;
    std::ifstream f(root/(name+".dat"),std::ios::binary|std::ios::ate);
    const auto size=f.tellg();
    if(!f || size<=std::streamoff(aad.size()+28) || size>32*1024*1024)
        throw std::runtime_error("Missing or invalid takeoff database: "+name);
    string raw(size_t(size),'\0');
    f.seekg(0);
    if(!f.read(raw.data(),raw.size()) || raw.compare(0,aad.size(),aad))
        throw std::runtime_error("Invalid database header");
    struct Handles {
        BCRYPT_ALG_HANDLE aes=nullptr;
        BCRYPT_KEY_HANDLE key=nullptr;
        ~Handles(){if(key) BCryptDestroyKey(key); if(aes) BCryptCloseAlgorithmProvider(aes,0);}
    } h;
    auto check=[](NTSTATUS status){
        if(status<0) throw std::runtime_error("Takeoff data authentication failed");
    };
    check(BCryptOpenAlgorithmProvider(&h.aes,BCRYPT_AES_ALGORITHM,nullptr,0));
    check(BCryptSetProperty(h.aes,BCRYPT_CHAINING_MODE,(PUCHAR)BCRYPT_CHAIN_MODE_GCM,sizeof(BCRYPT_CHAIN_MODE_GCM),0));
    check(BCryptGenerateSymmetricKey(h.aes,&h.key,nullptr,0,(PUCHAR)takeoffKey,sizeof(takeoffKey),0));
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbAuthData=(PUCHAR)raw.data(); info.cbAuthData=ULONG(aad.size());
    info.pbNonce=info.pbAuthData+info.cbAuthData; info.cbNonce=12;
    info.pbTag=info.pbNonce+12; info.cbTag=16;
    string plain(raw.size()-aad.size()-28,'\0');
    ULONG used=0;
    check(BCryptDecrypt(h.key,info.pbTag+16,ULONG(plain.size()),&info,nullptr,0,
                         (PUCHAR)plain.data(),ULONG(plain.size()),&used,0));
    if(used!=plain.size()) throw std::runtime_error("Invalid takeoff data size");
    return plain;
#else
    throw std::runtime_error("Takeoff data requires Windows CNG");
#endif
}
struct Reader {
    const string& bytes;
    size_t pos=0;
    template<class T> T read(){
        if(bytes.size()-pos<sizeof(T)) throw std::runtime_error("Incomplete takeoff table");
        T value;
        std::memcpy(&value,bytes.data()+pos,sizeof(T));
        pos+=sizeof(T);
        return value;
    }
    string str(){
        const auto n=read<uint32_t>();
        if(n>bytes.size()-pos) throw std::runtime_error("Incomplete takeoff string");
        const size_t start=pos; pos+=n;
        return bytes.substr(start,n);
    }
    Table table(unsigned depth=0){
        Table t;
        const auto type=read<unsigned char>();
        if(depth>20 || type>4) throw std::runtime_error("Invalid takeoff table");
        if(type==1) t.n=read<double>();
        if(type==2) t.text=str();
        if(type>=3){
            auto count=read<uint32_t>();
            if(count>100000 || count>bytes.size()-pos) throw std::runtime_error("Incomplete takeoff rows");
            if(type==3) t.rows.reserve(count);
            while(count--){
                if(type==3) t.rows.push_back(table(depth+1));
                else {auto key=str(); t.fields.emplace(key,table(depth+1));}
            }
        }
        return t;
    }
};
std::vector<Flap> configs(const string& id){
    if(id=="BCS1" || id=="BCS3")return {{"1",1.89,.01},{"2",2.02,.016},{"3",2.15,.024}};
    if(id.rfind("A33",0)==0) return {{"1+F",1.88,.014},{"2",2.02,.023},{"3",2.16,.037}};
    if(id[0]=='A') return {{"1+F",1.98,.014},{"2",2.12,.023},{"3",2.26,.037}};
    if(id.rfind("B77",0)==0) return {{"5",1.76,.013},{"15",1.93,.025},{"20",2.06,.035}};
    if(id=="B733"||id=="B734"||id=="B735") return {{"1",1.86,.009},{"5",2.02,.015},{"15",2.20,.031}};
    return {{"1",1.84,.009},{"5",1.97,.015},{"10",2.06,.022},{"15",2.16,.029},{"25",2.28,.046}};
}
Database::Models landingModels(const Table& data){
    Database::Models models;
    // Older takeoff-only packages can still supply takeoff and runway data.
    if(!data.fields.count("landing"))return models;
    for(const Table& item:data["landing"].rows){
        Aircraft a;
        a.type=item["type"].text; a.name=item["name"].text;
        a.minKg=item["empty"].n; a.maxKg=item["mlw"].n;
        a.landingIas=item["ias"].n; a.landingDistance=item["distance"].n;
        if(a.type.empty() || !(a.minKg>0 && a.maxKg>a.minKg && a.landingIas>0 && a.landingDistance>0))
            continue;
        // First configuration is the normal full landing configuration.
        if(a.type=="BCS1" || a.type=="BCS3")a.flaps={{"5",0,0},{"4",0,0}};
        else if(a.airbus())a.flaps={{"FULL",0,0},{"3",0,0}};
        else if(a.type.rfind("B73",0)==0 || a.type.rfind("B3",0)==0)a.flaps={{"40",0,0},{"30",0,0},{"15",0,0}};
        else a.flaps={{"30",0,0},{"25",0,0},{"20",0,0}};
        a.preferred=true;
        for(const auto& engine:item["engines"].rows){
            if(engine.text.empty())continue;
            a.engine=engine.text;
            models.emplace(a.id(),a);
            a.preferred=false;
        }
    }
    return models;
}
}
std::shared_ptr<const Database> Database::acquire(const string& webRoot,bool forLanding){
    // Keep a request's tables alive even when another HTTP worker reloads the package.
    static std::mutex mutex;
    static fs::path loadedRoot;
    static fs::file_time_type aircraftTime,runwayTime;
    static std::shared_ptr<const Database> current;
    const auto root=performanceRoot(webRoot);
    std::lock_guard<std::mutex> guard(mutex);
    auto timestamp=[&](const char* file){
        std::error_code error;
        auto time=fs::last_write_time(root/file,error);
        if(error)throw std::runtime_error(string("Cannot read res/performance/")+file);
        return time;
    };
    const auto at=timestamp("aircraft.dat");
    const auto rt=timestamp("runways.dat");
    if(!current || root!=loadedRoot || at!=aircraftTime || rt!=runwayTime ||
       (forLanding && current->landing.empty())){
        auto next=std::make_shared<Database>(webRoot);
#ifdef BUILD_XPLM_PLUGIN
        FM_LOG("Performance DB %s: %zu takeoff, %zu landing profiles",
               root.u8string().c_str(),next->aircraft.size(),next->landing.size());
#endif
        if(forLanding && next->landing.empty())
            throw std::runtime_error("No landing profiles in res/performance/aircraft.dat");
        current=std::move(next);
        loadedRoot=root;
        aircraftTime=at;
        runwayTime=rt;
    }
    return current;
}
Database::Database(const string& webRoot) {
    const auto root=performanceRoot(webRoot);
    data=Reader{decrypt(root,"aircraft")}.table();
    landing=landingModels(data);
    const auto* ff=data.find("ff777");
    for(const auto& frame:data["frames"].rows){
        const string code=frame["icao"].text;
        auto add=[&](const string& engine,double rating){
            Aircraft a;
            a.type=code; a.name=frame["name"].text; a.engine=engine;
            a.thrust=a.reference=rating;
            a.minKg=frame["minKg"].n;a.maxKg=frame["maxKg"].n;
            a.area=frame["area"].n;a.span=frame["span"].n;
            a.flaps=configs(code);
            if(code=="A320" || code=="A20N"){
                const bool ceo=code=="A320";
                const bool first=engine.rfind(ceo?"CFM":"LEAP",0)==0;
                a.series=ceo?(first?"CFM56":"V2500"):(first?"LEAP":"PW");
                a.reference=frame["engines"][ceo?(first?"CFM56-5B4":"V2527-A5"):
                    (first?"LEAP-1A26/26E1":"PW1127G-JM")].n;
            }
            const string variant=code=="B772"?"B772ER":code=="B77W"?"B773ER":code=="B77F"?"B777F":"";
            if(ff && !variant.empty()) a.ff=ff->find("FF/"+variant+"/"+(engine=="Trent 892"?"RR892":engine));
            aircraft.emplace(a.id(),a);
        };
        for(const auto& [name,t]:frame["engines"].fields) add(name,t.n);
        if(code=="B77W"||code=="B77F") add("GE90-115BL",frame["engines"]["GE90-115B"].n);
        if(code=="B77F") add("GE90-110B1L",frame["engines"]["GE90-110B1"].n);
    }
    std::istringstream stream(decrypt(root,"runways"));
    string id;
    Runway r;
    auto next=[&](){string token; stream>>token; return token=="-"?missing:std::stod(token);};
    while(stream>>id>>r.end){
        r.feet=next();r.heading=next();r.elev=next();r.opposite=next();
        r.lat=next();r.lon=next();r.lat2=next();r.lon2=next();
        r.airportElev=next();stream>>r.iata;
        r.measured=!std::isfinite(r.feet);
        if(!std::isfinite(r.heading) && std::isfinite(r.lat+r.lon+r.lat2+r.lon2)){
            const double k=pi/180,d=(r.lon2-r.lon)*k;
            r.heading=std::fmod(360+std::atan2(std::sin(d)*std::cos(r.lat2*k),
                std::cos(r.lat*k)*std::sin(r.lat2*k)-std::sin(r.lat*k)*std::cos(r.lat2*k)*std::cos(d))/k,360);
            if(r.measured){
                double mid=(r.lat+r.lat2)*k/2;
                double w=std::sqrt(1-.00669437999*std::pow(std::sin(mid),2));
                r.feet=std::hypot((r.lat2-r.lat)*k*6335439.327/(w*w*w),
                                  d*6378137*std::cos(mid)/w)/.3048;
            }
        }
        airports[id].push_back(r);
    }
}
}
