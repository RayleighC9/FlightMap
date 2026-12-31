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
#include "Landing.h"
#include <iomanip>
#include <sstream>

namespace flightmap::takeoff {
namespace {
constexpr double foot=.3048;
constexpr double factor=1.25; // FlightMap simulator assumption, not an aircraft-specific dispatch factor.
string fmt(double n,int places=0) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s<<std::fixed<<std::setprecision(places)<<(places?n:std::round(n)+0.);
    return s.str();
}
string padded(int n,int count) {
    auto s=std::to_string(n);
    return string(std::max(0,count-int(s.size())),'0')+s;
}
struct Brake { const char* name; double deceleration; };
constexpr Brake modes[]={{"AUTO LOW",1.52},{"AUTO MED",2.1},{"AUTO HIGH",2.9},{"MAX MAN",5.0}};

// Reference speeds and distances are simulator calibration points, not AFM tables.
// The A220-300 has a local five-weight manual-braking reference in simbrief.md.
LandingResult estimate(const Aircraft& a,const Input& x,const LandingOptions& opts,const Brake& b) {
    const auto env=atmosphere(x);
    const bool a220=a.type=="BCS3";
    const double anchor=a220?50000:a.maxKg;
    const double ref=a220?122:a.landingIas-5;
    const double refM=a220?2881*foot:a.landingDistance*.67;
    const auto& flaps=a.flaps;
    const string flap=x.flap=="OPT"?flaps.front().name:x.flap;
    double add=0;
    if(flap!=flaps.front().name) add=flap==flaps[1].name?5:12;
    const double vref=ref*std::sqrt(x.mass/anchor)+add,vapp=vref+opts.additive;
    const double trueKt=std::sqrt(1.225/env.density);
    const double wind=env.head>0?.5*env.head:1.5*env.head;
    const double speed=std::max(0.,(vapp-5)*trueKt-wind)*kt;
    const auto airborne=[](double mps){return 294+1.2*mps;};
    const double v0=ref*kt;
    const double dry=std::clamp(v0*v0/(2*std::max(1.,refM-airborne(v0))),2.55,4.05);
    const double grip=dry*(x.wet?.765:1.);
    const double command=b.deceleration*(x.wet?.95:1.);
    const double decel=std::min(grip,command)*(opts.reverse?1.:(x.wet?.85:.92))+gravity*x.slope/100;
    const double actual=airborne(speed)+speed*speed/(2*decel);
    return {flap,b.name,vref,vapp,actual,std::ceil(actual*factor/foot/10)*10*foot,0};
}
double limit(const Aircraft& a,Input x,const LandingOptions& opts,const Brake& mode) {
    auto fits=[&](double kg){
        x.mass=kg;
        return estimate(a,x,opts,mode).factored<=x.length;
    };
    if(fits(a.maxKg))return a.maxKg;
    if(!fits(a.minKg))return 0;
    double lo=a.minKg,hi=a.maxKg;
    while(hi-lo>1){
        double m=(lo+hi)/2;
        if(fits(m))lo=m;else hi=m;
    }
    return std::floor(lo);
}
}
LandingResult land(const Aircraft& a,const Input& x,const LandingOptions& opts) {
    for(const auto& mode:modes){
        if(opts.brakes!="AUTO" && opts.brakes!=mode.name)continue;
        auto y=estimate(a,x,opts,mode);
        if(opts.brakes=="AUTO" && y.factored>x.length && y.brakes!="MAX MAN")continue;
        y.limit=limit(a,x,opts,mode);
        return y;
    }
    throw std::runtime_error("Invalid brake setting");
}
string landingReport(const Aircraft& a,const Runway& r,const Input& x,const LandingOptions& opts,
                     const Fields& f,bool approximate,Fields& summary) {
    const auto y=land(a,x,opts);
    const auto env=atmosphere(x);
    const bool lb=f.at("mass")=="lb",feet=f.at("distance")=="ft",inches=f.at("pressure")=="inHg";
    auto mass=[&](double n){return n>0?fmt(n/(lb?453.59237:1000.),1):"--";};
    auto length=[&](double m){return fmt(m/(feet?foot:1.));};
    const string unit=feet?" FT":" M";
    summary={{"flap_setting",y.flap},{"brakes",y.brakes},
             {"speeds_vref",fmt(y.vref)},{"speeds_vapp",fmt(y.vapp)},
             {"actual",length(y.actual)},{"factored",length(y.factored)},
             {"margin",length(x.length-y.factored)},{"unit",feet?"ft":"m"}};
    if(y.factored>x.length)summary["warning"]="INSUFFICIENT LANDING DISTANCE";
    std::ostringstream os;
    auto row=[&](string key,string value,string second,string other){
        os<<"  "<<std::left<<std::setw(10)<<key<<std::right<<std::setw(9)<<value
          <<"   "<<std::left<<std::setw(10)<<second<<std::right<<std::setw(9)<<other<<'\n';
    };
    auto distance=[&](string key,double m){
        os<<"  "<<std::left<<std::setw(28)<<key<<std::right<<std::setw(7)<<length(m)<<unit<<'\n';
    };
    os<<"LANDING PERFORMANCE\n";
    auto reg=f.find("registration");
    if(reg!=f.end() && !reg->second.empty())os<<reg->second<<" ";
    string name=a.name;
    if(name.rfind("Airbus ",0)==0)name.erase(0,7);
    if(name.rfind("Boeing ",0)==0)name.replace(0,7,"B");
    os<<name<<" "<<a.engine<<"\n\nRUNWAY AND WEATHER:\n";
    row("APT",f.at("airport")+(r.iata=="-"?"":"/"+r.iata),"WIND",padded(int(std::round(x.windDir)),3)+"/"+padded(int(x.wind),2));
    row("RWY",r.end+"/"+(x.slope>=0?"+":"")+fmt(x.slope,x.slope==0?0:1),"HW/XW",fmt(env.head)+"/"+fmt(env.cross));
    row("LENGTH",length(r.feet*foot),"OAT",fmt(x.oat));
    row("LDA",length(x.length),"QNH",fmt(x.qnh/(inches?33.86388667:1),inches?2:0));
    row("ELEV",fmt(x.elev),"RWY COND",x.wet?"WET":"DRY");
    os<<"\nINPUTS:\n";
    row("WEIGHT",mass(x.mass),"FLAPS",y.flap);
    row("VREF ADD",std::to_string(opts.additive),"BRAKES",opts.brakes);
    row("METHOD","INFLIGHT","REVERSE",opts.reverse?"YES":"NO");
    os<<"\nOUTPUTS:\n";
    distance("ACTUAL LANDING DISTANCE",y.actual);
    distance("FACTORED LANDING DISTANCE",y.factored);
    distance("FACTORED DISTANCE MARGIN",x.length-y.factored);
    os<<"\n";
    row("RWY LIM",mass(y.limit),"FLAPS",y.flap);
    row("VAPP",fmt(y.vapp),"BRAKES",y.brakes);
    os<<"\nMESSAGES:\n"<<estimateWarning<<'\n';
    if(summary.count("warning"))os<<summary.at("warning")<<'\n';
    if(approximate)os<<"APPROXIMATE RUNWAY DATA\n";
    if(!f.count("lda") || f.at("lda").empty())os<<"LDA ASSUMED EQUAL TO TORA\n";
    os<<"SIM ONLY / FACTOR 1.25 / 1000 "<<(lb?"LB":"KG")<<" / ELEV FT";
    return os.str();
}

// OFP comparison tables use maximum manual braking and reverse credit.
// Distances are always feet and weights are kilograms in the XML.
void landingRunway(const Aircraft& a,const Input& x,Fields& runway,LandingTables& tables,bool planned) {
    const LandingOptions opts{"MAX MAN",true,5};
    const auto& brakes=modes[3];
    const auto env=atmosphere(x);
    runway["headwind_component"]=fmt(env.head);
    runway["crosswind_component"]=fmt(env.cross);
    runway["length_lda"]=fmt(x.length/foot);
    const auto limits=[&](Input trial,bool wet){
        trial.wet=wet;
        const auto kg=limit(a,trial,opts,brakes);
        return kg>0?fmt(kg):string();
    };
    runway["max_weight_dry"]=limits(x,false);
    runway["max_weight_wet"]=limits(x,true);
    const auto selected=land(a,x,opts);
    runway["flap_setting"]=selected.flap;
    runway["speeds_vref"]=fmt(selected.vref);
    runway["limit_code"]=selected.limit==a.maxKg?"MLW":selected.limit?"FLD":"N/F";
    Fields comparison{{"identifier",runway.at("identifier")},{"length",runway["length_lda"]}};
    for(int delta:{-5,0,5}){
        auto t=x;
        t.oat+=delta;
        t.wind=0;
        comparison["dry"+std::to_string(delta)]=limits(t,false);
        comparison["wet"+std::to_string(delta)]=limits(t,true);
    }
    for(int head:{10,-10}){
        auto t=x;
        t.windDir=x.heading+(head<0?180:0);
        t.wind=10;
        comparison[head>0?"head":"tail"]=limits(t,x.wet);
    }
    tables.comparisons.push_back(comparison);
    if(!planned)return;
    const double step=a.maxKg>100000?5000:1000;
    const double center=std::min(a.maxKg,std::ceil(x.mass/step)*step);
    for(int i=-2;i<=2;i++){
        Input trial=x;
        trial.mass=center+step*i;
        if(trial.mass<a.minKg || trial.mass>a.maxKg)continue;
        for(bool wet:{false,true}){
            trial.wet=wet;
            const auto y=estimate(a,trial,opts,brakes);
            auto& rows=wet?tables.wet:tables.dry;
            rows.push_back({{"weight",fmt(trial.mass)},{"flap_setting",y.flap},{"brake_setting",y.brakes},
                {"reverser_credit","YES"},{"speeds_vref",fmt(y.vref)},{"actual_distance",fmt(y.actual/foot)},
                {"factored_distance",fmt(y.factored/foot)}});
        }
    }
    for(int head:{10,-10}){
        Fields delta;
        for(bool wet:{false,true}){
            Input trial=x;
            trial.wet=wet;trial.wind=0;
            const auto calm=estimate(a,trial,opts,brakes);
            trial.windDir=x.heading+(head<0?180:0);trial.wind=10;
            const auto y=estimate(a,trial,opts,brakes);
            delta[wet?"wet":"dry"]=fmt((y.actual-calm.actual)/foot/10);
            delta[wet?"wetFactored":"dryFactored"]=fmt((y.factored-calm.factored)/foot/10);
        }
        tables.corrections.push_back(delta);
    }
}
}
