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

namespace flightmap::takeoff {
using std::max;
using std::min;
using std::clamp;
namespace {
template<class F> double integrate(double from,double to,F accel){
    if(from>=to) return 0;
    const int steps=int(std::ceil((to-from)/1.5));
    const double dv=(to-from)/steps;
    double distance=0;
    for(int i=0;i<steps;i++){
        const double v=from+(i+.5)*dv,a=accel(v);
        if(!(a>0))return INFINITY;
        distance+=v*dv/a;
    }
    return distance;
}
double fixed(const string& rating){return rating=="TO1"?24./26:rating=="TO2"?22./26:1;}
}
Env atmosphere(const Input& x){
    const double p=x.qnh*std::pow(1-x.elev*.3048/44330.77,5.25588);
    const double angle=(x.windDir-x.heading)*pi/180;
    return {x.wind*std::cos(angle), x.wind*std::sin(angle),
        44330.77*(1-std::pow(p/1013.25,1/5.25588))/.3048,p,p*100/(287.05*(x.oat+273.15))};
}

Result Engine::predict(const Input& x,const Env& e,const Flap& flap,const Setting& s,double thrustN,bool generic) const {
    auto v=generic?Speeds{}:speeds(x,e,flap,s);
    const bool covered=v.valid(),a320=!plane.series.empty();
    if(s.boost && !covered)return {};
    if(covered){v.v1+=s.boost;v.vr+=s.boost;v.v2+=s.boost;}
    const double m=x.mass,W=m*gravity,S=plane.area,rho=e.density;
    const double slope=x.slope/100,wind=e.head*kt,k=S/(pi*.82*plane.span*plane.span);
    const double vs=std::sqrt(2*W/(rho*S*flap.lift)),toKt=std::sqrt(rho/1.225)/kt;
    const double vr=covered?v.vr/toKt:1.065*vs,v2=covered?v.v2/toKt:1.13*vs;
    const double lof=covered?vr+(v2-vr)*(.045/.065):1.11*vs;
    const double sound=std::sqrt(1.4*287.05*(273.15+x.oat));
    const double rating=thrustN*s.factor*min(1.03,std::pow(e.pressure/1013.25,a320?.3:1.))*
        min(1.,303.15/(273.15+x.oat))*(x.bleeds=="ON"?.98:1)*(x.ice=="ON"?.97:x.ice=="ENG_WING"?.94:1);
    auto thrust=[&](double air){return rating*(1-(a320?.35:.8)*air/sound);};
    auto accel=[&](int engines,double gs){
        const double air=max(0.,gs+wind),q=.5*rho*air*air*S;
        const double rotation=lof>vr?clamp((air-vr)/(lof-vr),0.,1.):0;
        const double cl=.48+5*flap.drag;
        const double lift=cl+rotation*((covered?2*W/(rho*S*lof*lof):flap.lift/(1.11*1.11))-cl);
        const double drag=q*(.035+flap.drag+.52*k*lift*lift);
        return (engines*thrust(air)-drag-(x.wet?.024:.018)*max(0.,W-q*lift))/m-gravity*slope;
    };
    auto both=[&](double gs){return accel(2,gs);};
    auto single=[&](double gs){return accel(1,gs);};
    auto brake=[&](double gs){
        const double q=.5*rho*std::pow(max(0.,gs+wind),2)*S;
        return ((x.wet?.26:.39)*max(0.,W-.18*q)+.095*q)/m+gravity*slope;
    };
    const double q=.5*rho*v2*v2*S,drag=q*(.029+flap.drag+k*std::pow(W/q,2));
    auto gradient=[&](int n){return (n*thrust(v2)-drag)/W;};
    if(gradient(1)<=0 || vr<=wind)return {};
    auto air=[&](int n){return (35*.3048+(v2*v2-lof*lof)/(2*gravity))*(1-wind/v2)/gradient(n);};
    double high=covered?v.v1/toKt-wind:vr-wind,low=0;
    if(high<=0)return {};
    if(!covered){
        for(int i=0;i<16;i++){
            double mid=(high+low)/2;
            if(integrate(mid,lof-wind,single)+air(1)>2*mid+integrate(0,mid,brake))low=mid;
            else high=mid;
        }
        v={min(vr,high+wind)*toKt,vr*toKt,v2*toKt};
    }
    double initial=integrate(0,high,both),all=integrate(0,lof-wind,both);
    double remaining=integrate(high,lof-wind,single),stop=initial+2*high+integrate(0,high,brake);
    if(plane.ff && covered){
        const auto* runs=plane.ff->find("run");
        const auto* run=runs?runs->find(flap.name):nullptr;
        const double gs1=high/kt,gs2=(lof-wind)/kt;
        if(run){
            const double full=(2*thrust((lof+max(0.,wind))/2)-W*slope)/1000;
            const double one=(thrust((high+wind+lof)/2)-W*slope)/1000;
            auto dist=[&](double gs,double power){return grid(*run,{m/1000,gs,power});};
            const double first=dist(gs1,full),end=dist(gs2,full);
            if(first>0 && end>=first){
                initial=first;all=end;
                const double rem=dist(gs2,one)-dist(gs1,one);
                remaining=rem>=end-first?rem:max(end-first,remaining);
            }
        }
        auto* brakes=plane.ff->find("brake");
        const double b=brakes?grid(*brakes,{gs1}):missing;
        stop=b>0 && high*high/b+2*gravity*slope>0 ?
            initial+3*high+high*high/(high*high/b+2*gravity*slope) : initial+2*high+integrate(0,high,brake);
    }
    const double go=initial+remaining+air(1);
    const double field=max({stop,go,1.15*(all+air(2))});
    return {v,flap.name,field,stop,gradient(1)*100,covered,initial,go};
}

Output Engine::calculate(Input x) const {
    Output out;
    const auto e=out.env=atmosphere(x);
    const bool automatic=x.rating=="AUTO",autoBleed=x.bleeds=="AUTO",autoIce=x.ice=="AUTO";
    if(autoIce)x.ice=x.oat<=10?"ON":"OFF";
    if(autoBleed)x.bleeds="ON";
    const string rated=automatic?(plane.airbus()?"TOGA":"TO"):x.rating;
    const Setting baseSetting{rated,-999,0,fixed(rated)};
    auto fits=[&](const Result& y){return y.valid() && y.field<=x.length && y.gradient>=2.4;};
    auto evaluate=[&](const Input& input,const Flap& flap,const Setting& s,double multiplier){
        auto r=predict(input,e,flap,s,plane.thrust);
        r.field*=multiplier;r.stop*=multiplier;
        r.decide*=multiplier;r.go*=multiplier;
        return r;
    };
    auto baseline=[&](const Input& input){
        Result best;
        double multiplier=scale(input,e);
        for(const auto& f:plane.flaps)if(x.flap=="OPT" || x.flap==f.name){
            auto y=evaluate(input,f,baseSetting,multiplier);
            if(y.valid() && (!best.valid() || (y.covered!=best.covered?y.covered:y.field<best.field)))best=y;
        }
        return best;
    };
    Result base=baseline(x);
    if(autoBleed && !fits(base)){
        x.bleeds="OFF";
        auto other=baseline(x);
        if(fits(other) || (other.field<base.field && other.gradient>=base.gradient))base=other;
        else x.bleeds="ON";
    }
    if(!base.valid())throw std::runtime_error("No single-engine solution for this configuration");
    out.result=base; out.setting=baseSetting;out.bleeds=x.bleeds;out.ice=x.ice;
    // Runway-limited mass at the chosen nominal rating before ATM/FLEX.
    auto massFits=[&](double m){auto req=x;req.mass=m;return baseline(req).field<=x.length;};
    double lo=base.field<=x.length?x.mass:plane.minKg,hi=base.field>x.length?x.mass:plane.maxKg;
    if(massFits(hi))out.runwayLimit=hi;
    else if(massFits(lo)){
        while(hi-lo>1){
            double mid=(hi+lo)/2;
            if(massFits(mid))lo=mid;else hi=mid;
        }
        out.runwayLimit=std::floor(lo);
    }
    const bool within=!x.wet && e.height>=-1000 && e.height<=8000 && e.head>=-10.001 && x.oat<=55;
    const bool improve=x.improved && base.gradient<2.4;
    if(within && (automatic || x.flex || improve)){
        const double multiplier=scale(x,e);
        std::vector<string> ratings{rated};
        if(automatic && plane.opt())ratings={"TO","TO1","TO2"};
        auto choices=plane.flaps;
        const string preferred=plane.airbus()?"1+F":"5";
        auto i=std::find_if(choices.begin(),choices.end(),[&](const Flap& f){return f.name==preferred;});
        if(i!=choices.end()) std::rotate(choices.begin(),i,i+1);
        bool selected=false;
        for(const auto& rating:ratings)for(const auto& f:choices){
            if(x.flap!="OPT" && x.flap!=f.name)continue;
            const double h=max(0.,e.height),isa=15-.0019812*h;
            Envelope range;
            if(x.flex){
                if(plane.neo()){
                    if(x.mass>=50000 && x.length*(1-.05*max(0.,x.slope))>=1500)
                        range=neoLimits(db,x,e,f,e.head);
                }else{
                    range.start=max(x.oat,isa+(plane.airbus()?20:15));
                    range.top=isa+(plane.airbus()?50:51);
                    if(plane.opt())range.top=min(range.top,60+(64.3-x.mass/1000/fixed(rating))/.60+(430-h)*.00198);
                }
            }
            auto trySetting=[&](Setting setting){
                auto y=evaluate(x,f,setting,multiplier);
                if((plane.neo() || plane.opt()) && !y.covered)return false;
                if(y.valid() && x.improved && y.covered && y.field<=x.length && y.gradient<2.4){
                    for(int boost=2;boost<=12;boost+=2){
                        setting.boost=boost;
                        auto increased=evaluate(x,f,setting,multiplier);
                        if(increased.field>x.length)break;
                        if(fits(increased)){y=increased;break;}
                    }
                }
                if(!fits(y))return false;
                if(!selected || setting.factor<out.setting.factor-(rating==out.setting.rating?1e-8:.005)){
                    out.result=y;out.setting=setting;selected=true;
                }
                return true;
            };
            bool found=false;
            for(int temp=int(std::floor(range.top));temp>=range.start+1;--temp){
                const double factor=fixed(rating)*max(.75,1-range.loss*(temp-range.start));
                if(selected && factor>=out.setting.factor-1e-8)break;
                if(trySetting({rating,temp,0,factor})){found=true;break;}
            }
            if(!found && (rating!=rated || improve))trySetting({rating,-999,0,fixed(rating)});
        }
    }
    auto& msg=out.messages;
    if(out.setting.boost)msg.push_back("SPEEDS INCREASED TO IMPROVE CLIMB LIM");
    if(out.result.speeds.boundary)msg.push_back("NEAR LIMIT CHANGE - SPEEDS UNCERTAIN");
    if(x.flex && !out.setting.reduced())msg.push_back(x.wet?"WET - NO ASSUMED TEMP":"NO FEASIBLE ASSUMED TEMP");
    if(out.result.field>x.length)msg.push_back("INSUFFICIENT RUNWAY");
    if(out.result.gradient<2.4)msg.push_back("OEI CLIMB BELOW MODEL MINIMUM");
    if(autoIce)msg.push_back("AUTO A/ICE BASED ON OAT ONLY");
    if(plane.opt())msg.push_back(out.result.covered?"OPT737 RATING MAPPING ASSUMED":"OPT737 UNAVAILABLE - GENERIC SPEEDS");
    if(!plane.opt() && !out.result.covered)msg.push_back("GENERIC SPEED ESTIMATE");
    if(out.setting.reduced())msg.push_back(plane.neo()?"FLEX FROM A32NX GRID + MODEL":"ASSUMED TEMP FROM SIM MODEL");
    return out;
}
}
