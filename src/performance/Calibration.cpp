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
#include <functional>

namespace flightmap::takeoff {
using std::min;
using std::max;
using std::clamp;
namespace {
double mix(double a,double b,double t){return t<=0?a:t>=1?b:a+(b-a)*t;}
// Irregular numeric axes. Never interpolate through an empty table cell.
template<class F> double interpolate(const Table& table,double x,F read,bool extend=false) {
    const Table *lo=nullptr,*hi=nullptr,*last=nullptr,*prev=nullptr;
    double l=-INFINITY,h=INFINITY,top=-INFINITY,prior=-INFINITY;
    for(const auto& [key,row]:table.fields){
        const double v=std::stod(key);
        if(std::abs(v-x)<1e-6) return read(row);
        if(v<x && v>l){l=v;lo=&row;}
        if(v>x && v<h){h=v;hi=&row;}
        if(v>top){prior=top;prev=last;top=v;last=&row;}
        else if(v>prior){prior=v;prev=&row;}
    }
    if(lo && hi) return mix(read(*lo),read(*hi),(x-l)/(h-l));
    if(extend && hi && h>0) return read(*hi)*std::pow(x/h,2);
    if(extend && last && prev) return read(*last)+(x-top)*(read(*last)-read(*prev))/(top-prior);
    return missing;
}
double lookup(const Table& t,const double* a,const double* end){
    if(a==end)return t.n;
    return interpolate(t,*a,[&](const Table& r){return lookup(r,a+1,end);});
}
template<class F> double sample(const Table& t,double index,F read){
    const double k=clamp(index,0.,double(t.rows.size()-1));
    size_t i=size_t(k);
    if(k==i) return read(t[i]);
    return mix(read(t[i]),read(t[i+1]),k-i);
}
int conf(const Flap& flap){return flap.name=="1+F"?1:flap.name=="2"?2:3;}
double flatTemperature(double elevation){
    constexpr double curve[]={44,42,40,36.4,33,29.2,25.4,21.5,17.73};
    double k=clamp(elevation/1000,0.,8.);
    int i=min(7,int(k));
    return mix(curve[i],curve[i+1],k-i);
}
}
double grid(const Table& t,std::initializer_list<double> axes){return lookup(t,axes.begin(),axes.end());}

Envelope neoLimits(const Database& db,const Input& x,const Env& e,const Flap& flap,double wind){
    const auto& table=db.data["neo"][conf(flap)-1];
    const double h=max(0.,e.height),length=x.length*(1-.05*max(0.,x.slope));
    const double temp[]={15-.0019812*x.elev,flatTemperature(x.elev),55-17*h/9200,74-.0019812*x.elev};
    const double bleed=(x.bleeds=="OFF"?0:1500)+(x.ice=="ENG_WING"?1600:0);
    const int penalty=(x.bleeds=="OFF"?0:2)+(x.ice=="ENG_WING"?6:x.ice=="ON"?2:0);
    double weights[4][4];
    std::array<double,4> oat{},atTemp{};
    Envelope out;
    out.loss=.0065; out.start=max(temp[1],x.oat);
    double top=temp[3],midMin=INFINITY,highMin=INFINITY;
    int limiting=0;
    for(int i=0;i<4;i++){
        for(int j=0;j<4;j++){
            weights[i][j]=sample(table,h/1000,[&](const Table& a){
                return sample(a,(wind+15)/5,[&](const Table& b){
                    return sample(b,(length-1500)/125,[&](const Table& c){return c[i][j].n;});
                });
            });
        }
        const auto& row=weights[i];
        const int k=x.oat<=temp[1]?0:1;
        oat[i]=mix(row[k],row[k+1],(x.oat-temp[k])/(temp[k+1]-temp[k]))-bleed;
        midMin=min(midMin,row[2]);
        if(row[3]<highMin){highMin=row[3];limiting=i;}
        if(x.mass>=row[1]-bleed-100) top=-999;
        else if(x.mass>row[2]) top=min(top,mix(temp[1],temp[2],(row[1]-x.mass)/(row[1]-row[2])));
        else if(x.mass>row[3]) top=min(top,mix(temp[2],temp[3],(row[2]-x.mass)/(row[2]-row[3])));
    }
    const int j=x.mass>midMin?1:2;
    const double last=temp[j]+std::floor(top-temp[j]+1e-6);
    for(int i=0;i<4;i++) atTemp[i]=mix(weights[i][j],weights[i][j+1],(last-temp[j])/(temp[j+1]-temp[j]));
    out.mtow=*std::min_element(oat.begin(),oat.end());
    if(out.mtow>=x.mass && x.oat<=temp[2]) out.top=std::floor(last-penalty);
    auto values=out.top>out.start?atTemp:oat;
    if(top<temp[3] || out.top<=out.start)
        limiting=int(std::min_element(values.begin(),values.end())-values.begin());
    std::sort(values.begin(),values.end());
    out.boundary=values[1]-values[0]<350;
    out.climb=limiting==1 || limiting==2;
    return out;
}

Speeds Engine::speeds(const Input& x,const Env& e,const Flap& flap,const Setting& s) const {
    if(x.wet) return {};
    if(plane.ff || plane.opt()){
        const auto& t=plane.ff?*plane.ff:db.data["opt"][s.rating=="TO1"?"24K":s.rating=="TO2"?"22K":"MAX"];
        if(!t["base"].find(flap.name))return {};
        const auto& alt=plane.ff?t["alt"][flap.name]:t["alt"];
        const double mass=x.mass/(plane.ff?t["unitKg"].n:1000.);
        const double temp=plane.opt() && s.reduced()?s.temp:x.oat;
        double v[3];
        for(int i=0;i<3;i++){
            v[i]=interpolate(t["base"][flap.name],mass,[&](const Table& row){return row[i].n;})
                +grid(alt[i],{temp,e.height/1000});
        }
        v[0]+=grid(t["slope"],{mass,x.slope})+grid(t["wind"],{mass,e.head});
        const double floor=grid(t["mcg"],{temp,e.height/1000});
        if(!std::isfinite(floor)) return {};
        return {max(v[0],floor),v[1],v[2]};
    }
    const bool neo=plane.neo();
    if(!neo && !plane.ceo())return {};
    const int c=conf(flap);
    const double shortest=neo?1500:c==1?2250:c==2?1750:1500;
    const double a=max(0.,e.height)/4000,y=(x.mass-65000)/10000;
    if(e.height< -1000 || a>(neo?2:.5)+1e-6 || x.mass<(neo?50000:60000) || x.length<shortest)return {};
    const double u=(min(x.length,neo?4250.:shortest+1000)-2500)/1000;
    const auto& fits=db.data["airbus"]["speeds"];
    string model="ceo";
    std::vector<double> terms;
    bool boundary=false;
    if(neo){
        double wind=s.reduced()?e.head:-15;
        auto limits=neoLimits(db,x,e,flap,wind);
        if(!s.reduced() && limits.mtow<x.mass){
            wind=e.head;
            limits=neoLimits(db,x,e,flap,wind);
        }
        boundary=limits.boundary;
        const double d=clamp(wind,-15.,10.)/10, head=max(0.,d);
        terms={1,u,y,a,d,u*u,y*y,u*y,u*a,y*a,u*d,y*d,d*a,
            head,head*y,head*u,d*y*u,d*u*u,d*y*y,a*d*y,a*d*u,d*d,d*d*y,d*d*u};
        for(double k:{.75,1.,1.25,1.5,.5,.25})terms.push_back(max(0.,u-k));
        for(double k:{-.5,-.9,1.,.25,.75})terms.push_back(max(0.,y-k));
        for(double k:{.7,.9,1.2})terms.push_back(max(0.,u-.65*y-k));
        terms.insert(terms.end(),{u*u*y,u*y*y,u*u*u,y*y*y,a*a,u*u*a,y*y*a,u*y*a,
            max(0.,y),max(0.,u),max(0.,y-.6),max(0.,u-y*.5+.45),max(0.,u-y*.5-.3)});
        const auto& split=fits["split"+std::to_string(c)][0];
        double score=0;
        for(size_t i=0;i<split.rows.size();i++) score+=split[i].n*(i==13?u*y*a:terms.at(i));
        model=limits.climb?(score>=0?"neoLong":"neoClimb"):"neoRun";
    }else{
        if(x.oat< -20)return {};
        const double d=(x.oat-15)/30, warm=max(0.,d-.9);
        terms={1,u,a,d,u*u,u*a,u*d,d*a,a*a,u*u*u,u*u*d,u*u*a,warm,u*warm,a*warm};
    }
    const auto& coef=fits[model+std::to_string(c)];
    double v[3]={};
    for(size_t i=0;i<terms.size();i++)for(int j=0;j<3;j++)
        v[j]+=terms[i]*coef[i][j].n;
    if(!neo)for(double& value:v)value*=std::sqrt(x.mass/70000);
    const double tolerance=neo?4:2;
    if(v[0]>v[1]+tolerance || v[1]>v[2]+tolerance)return {};
    return {min(v[0],min(v[1],v[2])),min(v[1],v[2]),v[2],boundary};
}

double Engine::scale(const Input& x,const Env& e) const {
    if(plane.series.empty())return 1;
    const auto& days=db.data["airbus"]["field"][plane.series];
    const double h=clamp(e.height,0.,8000.),isa=15-h*.0019812,delta=clamp(x.oat-isa,0.,15.);
    auto day=[&](int i){
        return sample(days[i],h/2000,[&](const Table& row){
            return interpolate(row,x.mass/1000,[](const Table& cell){return cell.n;},true);
        });
    };
    const double standard=day(0),field=mix(standard,max(standard,day(1)),delta/15);
    Input ref=x;
    ref.oat=isa+delta;ref.slope=0;ref.bleeds="ON";ref.ice="OFF";ref.wet=false;
    const double p=1013.25*std::pow(1-h*.3048/44330.77,5.25588);
    const Env env{0,0,h,p,p*100/(287.05*(ref.oat+273.15))};
    double shortest=INFINITY;
    for(const auto& flap:plane.flaps){
        const auto y=predict(ref,env,flap,Setting{"TOGA"},plane.reference,x.wet);
        shortest=min(shortest,y.field);
    }
    return std::isfinite(shortest) && field>0?field/shortest:1;
}
}
