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
#include "Landing.h"
#include <iomanip>
#include <regex>
#include <sstream>
#include <locale>

namespace flightmap::takeoff {
namespace {
string quote(const string& s){
    string text="\"";
    for(unsigned char c:s){
        if(c=='\n')text+="\\n";
        else if(c>=32){if(c=='"' || c=='\\')text+='\\'; text+=char(c);}
    }
    return text+'"';
}
string get(const Fields& f,const string& key){
    auto it=f.find(key);
    return it==f.end()?"":it->second;
}
double parse(const string& s,const string& name){
    size_t used=0;
    double n=missing;
    try{n=std::stod(s,&used);}catch(const std::exception&){}
    if(!std::isfinite(n) || used!=s.size())throw std::runtime_error("Invalid "+name);
    return n;
}
string fmt(double n,int places=0){
    if(!std::isfinite(n))return "--";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os<<std::fixed<<std::setprecision(places)<<(places?n:std::round(n)+0.);
    return os.str();
}
string pad(int n,int width){
    string s=std::to_string(n);
    return string(std::max(0,width-int(s.size())),'0')+s;
}
string number(double v){return std::isfinite(v)?fmt(v,7):"null";}
struct Wind { double direction, speed; };
Wind readWind(const string& wind) {
    static const std::regex pattern(R"(^\s*(\d{1,3})\s*/\s*(\d{1,3})\s*$)");
    std::smatch m;
    if(!std::regex_match(wind,m,pattern))throw std::runtime_error("Enter wind as 120/08");
    Wind result{std::stod(m[1].str()),std::stod(m[2].str())};
    if(result.direction>360 || result.speed>120)throw std::runtime_error("Wind out of range");
    return result;
}
double variation(const Fields& f) {
    const double v=parse(get(f,"variation"),"magnetic variation");
    if(std::abs(v)>180)throw std::runtime_error("Invalid magnetic variation");
    return v;
}
string typeName(const Aircraft& a){
    if(a.type=="A20N")return "A320-200N";
    if(a.type=="A320")return "A320-200";
    if(a.type=="B738")return "B737-800";
    return a.type;
}
string profiles(const Database& db,bool landing){
    string json="[";
    for(const auto& [id,a]:landing?db.landing:db.aircraft){
        if(json.size()>1)json+=",";
        json+="{\"id\":"+quote(id)+",\"icao\":"+quote(a.type)+",\"name\":"+quote(a.name)+
            ",\"engine\":"+quote(a.engine)+",\"preferred\":"+((landing?a.preferred:a.ff||a.opt()||a.neo()||a.ceo()||a.engine=="PW1524G")?"true":"false")+
            ",\"ratings\":"+(a.airbus()?"[\"TOGA\"]":a.opt()?"[\"TO\",\"TO1\",\"TO2\"]":"[\"TO\"]")+
            ",\"flaps\":[";
        for(const auto& f:a.flaps)json+=quote(f.name)+",";
        json.pop_back();json+="]}";
    }
    return json+"]";
}
string airport(const Database& db,const string& id){
    auto it=db.airports.find(id);
    if(it==db.airports.end())return "[]";
    string json="[";
    for(const auto& r:it->second){
        if(json.size()>1)json+=",";
        json+="{\"id\":"+quote(r.end)+",\"m\":"+number(r.feet*.3048)+",\"ft\":"+number(r.feet)+
            ",\"lat\":"+number(r.lat)+",\"lon\":"+number(r.lon)+"}";
    }
    return json+"]";
}
const std::map<string,double> scales={{"m",1},{"ft",.3048},{"kg",1},{"lb",.45359237},{"hPa",1},{"inHg",33.86388667}};
string convert(const Fields& f){
    const auto from=get(f,"from"),to=get(f,"to");
    if((from=="true" && to=="mag") || (from=="mag" && to=="true")){
        const auto w=readWind(get(f,"value"));
        const double d=w.direction+(to=="mag"?-1:1)*variation(f);
        const int angle=w.speed==0?0:int(std::round(d+360))%360;
        return "{\"value\":"+quote(pad(angle,3)+"/"+pad(int(w.speed),2))+"}";
    }
    const double n=parse(get(f,"value"),"unit value");
    const double result=n*scales.at(from)/scales.at(to);
    if(!std::isfinite(result))throw std::runtime_error("Invalid unit value");
    return "{\"value\":"+number(result)+"}";
}
struct Observation {
    string wind,temp,qnh;
    bool precipitation=false;
};
Observation observation(const Fields& f){
    string obs=get(f,"metar"),wind,temp,qnh;
    std::smatch m;
    const auto id=get(f,"airport");
    const auto end=obs.find_first_of("=");
    if(end!=string::npos)obs.resize(end);
    for(auto key:{" RMK"," TEMPO"," BECMG"," NOSIG"}){
        auto pos=obs.find(key);if(pos!=string::npos)obs.resize(pos);
    }
    static const std::regex station(R"(\b([A-Z0-9]{4})\s+\d{6}Z\b)");
    if(std::regex_search(obs,m,station) && m[1].str()!=id)return {};
    static const std::regex w(R"(\b(\d{3}|VRB)(\d{2,3})(?:G\d{2,3})?(KT|MPS|KMH)\b)");
    static const std::regex t(R"((?:^|\s)(M?\d{2})/(?:M?\d{2}|//)?(?:\s|$))");
    static const std::regex p(R"(\b([QA])(\d{4})\b)");
    if(std::regex_search(obs,m,w)){
        int v=int(std::round(std::stod(m[2].str())*(m[3]=="MPS"?1/kt:m[3]=="KMH"?1/1.852:1)));
        if(m[1]!="VRB" || v==0)wind=(m[1]=="VRB"?"000":m[1].str())+"/"+pad(v,2);
    }
    if(std::regex_search(obs,m,t)){
        temp=m[1].str();if(temp[0]=='M')temp[0]='-';
        temp=fmt(std::stod(temp));
    }
    if(std::regex_search(obs,m,p)){
        const double hpa=std::stod(m[2].str())*(m[1]=="A"?.3386388667:1.);
        qnh=fmt(hpa/scales.at(get(f,"pressure")),get(f,"pressure")=="inHg"?2:0);
    }
    if(get(f,"valid")=="true"){
        if(wind.empty() && obs.find("VRB")==string::npos && !get(f,"wind_dir").empty() && !get(f,"wind_speed_kt").empty()){
            const double dir=parse(get(f,"wind_dir"),"direction"),v=parse(get(f,"wind_speed_kt"),"wind speed");
            if(dir>=0 && dir<=360 && v>=0 && v<=120)
                wind=pad(int(std::round(dir)),3)+"/"+pad(int(std::round(v)),2);
        }
        if(temp.empty() && !get(f,"temp_c").empty())temp=fmt(parse(get(f,"temp_c"),"OAT"));
    }
    static const std::regex rain(R"((?:^|\s)[+-]?(?:SH|TS|FZ)?(?:RA|DZ)(?:RA|DZ|SN)?(?:\s|$))");
    return {wind,temp,qnh,std::regex_search(obs,rain)};
}
string weather(const Fields& f){
    const auto wx=observation(f);
    return "{\"wind\":"+quote(wx.wind)+",\"temp\":"+quote(wx.temp)+",\"qnh\":"+quote(wx.qnh)+
        ",\"surface\":"+quote(wx.precipitation?"WET":"DRY")+"}";
}
string thrustName(const Aircraft& plane,const Setting& s){
    return !s.reduced()?s.rating:plane.airbus()?"FLEX":"D-TO"+s.rating.substr(2);
}
std::pair<string,string> otherSpeed(const Aircraft& plane,double mass){
    if(plane.type=="B738")return {"VREF40",fmt(141*std::sqrt(mass/65000))};
    if(plane.type=="A320"||plane.type=="A20N")return {"GREEN DOT",fmt(85+mass/500)};
    return {};
}
string report(const Fields& f,const Aircraft& plane,const Runway& runway,const Input& x,const Output& out,bool approx){
    const auto& y=out.result;
    const auto& s=out.setting;
    const bool lb=get(f,"mass")=="lb",ft=get(f,"distance")=="ft",inches=get(f,"pressure")=="inHg";
    auto mass=[&](double n){return n>0?fmt(n/(lb?453.59237:1000.),1):"--";};
    auto length=[&](double n){return fmt(n/(ft?.3048:1.));};
    auto ice=[](const string& i)->string{return i=="ON"?"ENG":i=="ENG_WING"?"ENG+W":i;};
    auto flap=[](const string& i)->string{return i=="OPT"?"AUTO":i=="1+F"?"1":i;};
    const string thrust=thrustName(plane,s);
    const auto reg=get(f,"registration");
    const string iata=runway.iata=="-"?get(f,"iata"):runway.iata;
    std::ostringstream os;
    auto row=[&](string a,string b,string c,string d){
        os<<"  "<<std::left<<std::setw(11)<<a<<std::right<<std::setw(8)<<b;
        if(!c.empty())os<<"   "<<std::left<<std::setw(11)<<c<<std::right<<std::setw(8)<<d;
        os<<'\n';
    };
    os<<"TAKEOFF PERFORMANCE\n"<<(reg.empty()?"":reg+" ")<<typeName(plane)<<" "<<plane.engine<<"\n\nRUNWAY AND WEATHER:\n";
    row("APT",get(f,"airport")+(iata.empty()?"":"/"+iata),"WIND",pad(int(std::round(x.windDir)),3)+"/"+pad(int(x.wind),2));
    row("RWY",runway.end+"/"+(x.slope>=0?"+":"")+fmt(x.slope,x.slope==0?0:1),"HW/XW",fmt(out.env.head)+"/"+fmt(out.env.cross));
    row("TORA",length(x.length),"OAT",fmt(x.oat));
    row("HDG",pad(int(std::round(x.heading)),3),"QNH",fmt(x.qnh/(inches?33.86388667:1),inches?2:0));
    row("ELEV",fmt(x.elev),"RWY COND",x.wet?"WET":"DRY");
    os<<"\nINPUTS:\n";
    row("WEIGHT",mass(x.mass),"FLAPS",flap(x.flap));
    row("THRUST",x.rating,"BLEEDS",x.bleeds);
    row("FLEX/ATM",x.flex?"AUTO":"OFF","A/ICE",ice(x.ice));
    os<<"\nOUTPUTS:\n";
    row("FLAPS",flap(y.flap),"V1",fmt(y.speeds.v1));
    row("THRUST",thrust,"VR",fmt(y.speeds.vr));
    row("SEL TEMP",s.reduced()?std::to_string(s.temp):"--","V2",fmt(y.speeds.v2));
    os<<'\n';
    row("RWY LIM",mass(out.runwayLimit),"BLEEDS",out.bleeds);
    row("LIM CODE",out.runwayLimit==plane.maxKg?"MTOW":out.runwayLimit>0?"FIELD":"NO FIT","A/ICE",ice(out.ice));
    os<<'\n';
    const auto [label,value]=otherSpeed(plane,x.mass);
    row("STOP MARGIN",length(x.length-y.stop),label,value);
    os<<"\nMESSAGES:\n"<<estimateWarning<<'\n';
    for(const auto& line:out.messages)os<<line<<'\n';
    if(approx)os<<"APPROXIMATE RUNWAY DATA\n";
    os<<"SIM ONLY / 1000 "<<(lb?"LB":"KG")<<" / "<<(ft?"FT":"M")<<" / "<<(inches?"INHG":"HPA")<<" / ELEV FT";
    return os.str();
}
Input readInput(const Aircraft& plane,const Runway& r,const Fields& f,bool& approx){
    auto choice=[&](const string& key,std::initializer_list<string> options){
        string v=get(f,key);
        if(std::find(options.begin(),options.end(),v)==options.end())throw std::runtime_error("Invalid "+key);
        return v;
    };
    auto checked=[](double v,double lo,double hi,const string& key){
        if(!std::isfinite(v)||v<lo||v>hi)throw std::runtime_error("Out of range: "+key);
        return v;
    };
    Input x{};
    x.heading=std::isfinite(r.heading)?r.heading:std::stoi(r.end)*10.;
    x.elev=std::isfinite(r.airportElev)?r.airportElev:std::isfinite(r.elev)?r.elev:0;
    approx=!std::isfinite(r.heading) || (!std::isfinite(r.airportElev) && !std::isfinite(r.elev));
    x.slope=0;
    if(std::isfinite(r.elev+r.opposite) && r.feet>0){
        const double slope=100*(r.opposite-r.elev)/r.feet;
        if(std::abs(slope)<=3)x.slope=slope;
        else approx=true;
    }
    const double distance=scales.at(choice("distance",{"m","ft"}));
    const string key=plane.landingIas>0?"lda":"tora",label=plane.landingIas>0?"LDA":"TORA";
    const bool manual=!get(f,key).empty();
    approx=approx || (!manual && r.measured);
    x.length=checked(manual?parse(get(f,key),label)*distance:r.feet*.3048,1,10000,label);
    if(x.length>r.feet*.3048+1)throw std::runtime_error(label+" exceeds runway length");
    x.mass=checked(parse(get(f,"weight"),"weight")*scales.at(choice("mass",{"kg","lb"})),
        plane.minKg,plane.maxKg,"weight "+fmt(plane.minKg)+" - "+fmt(plane.maxKg)+" kg");
    x.qnh=checked(parse(get(f,"qnh"),"QNH")*scales.at(choice("pressure",{"hPa","inHg"})),850,1100,"QNH");
    x.oat=checked(parse(get(f,"temp"),"OAT"),-70,65,"OAT");
    const auto wind=readWind(get(f,"wind"));
    x.wind=wind.speed;
    x.windDir=get(f,"windRef")=="mag" && x.wind>0
        ? std::fmod(wind.direction+variation(f)+360,360) : wind.direction;
    x.wet=choice("surface",{"WET","DRY"})=="WET";
    x.flap=get(f,"flaps");
    if(x.flap!="OPT" && std::none_of(plane.flaps.begin(),plane.flaps.end(),[&](const Flap& flap){return flap.name==x.flap;}))
        throw std::runtime_error("Invalid flap");
    if(plane.landingIas>0)return x;
    x.rating=plane.opt()?choice("thrust",{"AUTO","TO","TO1","TO2"}):
        choice("thrust",{"AUTO",plane.airbus()?"TOGA":"TO"});
    x.bleeds=choice("bleeds",{"ON","AUTO","OFF"});
    x.ice=choice("antiIce",{"ON","AUTO","OFF","ENG_WING"});
    x.flex=choice("flex",{"AUTO","OFF"})=="AUTO";
    x.improved=choice("improved",{"AUTO","OFF"})=="AUTO";
    return x;
}
string jsonFields(const Fields& fields);
Fields takeoffValues(const Aircraft& plane,const Output& out);
string calculate(const Database& db,const Fields& f,bool landing){
    const auto& models=landing?db.landing:db.aircraft;
    auto profile=models.find(get(f,"profile"));
    if(profile==models.end())throw std::runtime_error("Select an aircraft");
    const auto& plane=profile->second;
    const auto& ends=db.airports.at(get(f,"airport"));
    const auto it=std::find_if(ends.begin(),ends.end(),[&](const Runway& r){return r.end==get(f,"runway");});
    if(it==ends.end())throw std::runtime_error("Unknown runway");
    const auto& r=*it;
    bool approx;
    const auto x=readInput(plane,r,f,approx);
    Fields summary;
    string text;
    if(landing){
        const double add=parse(get(f,"additive"),"VREF additive");
        if(add<0 || add>20 || add!=std::floor(add))throw std::runtime_error("Invalid VREF additive");
        const auto rev=get(f,"reverse");
        if(rev!="YES" && rev!="NO")throw std::runtime_error("Invalid reverse credit");
        const LandingOptions opts{get(f,"brakes"),rev=="YES",int(add)};
        text=landingReport(plane,r,x,opts,f,approx,summary);
    }else{
        const auto result=Engine{db,plane}.calculate(x);
        text=report(f,plane,r,x,result,approx);
        summary=takeoffValues(plane,result);
        if(result.result.field>x.length)summary["warning"]="INSUFFICIENT RUNWAY";
        else if(result.result.gradient<2.4)summary["warning"]="OEI CLIMB BELOW MODEL MINIMUM";
    }
    return "{\"report\":"+quote(text)+",\"summary\":"+jsonFields(summary)+"}";
}

// Use the same settings and native solver as the interactive takeoff form.
// Keep XML-facing fields separate from the four calm-wind comparison rows.
string jsonFields(const Fields& fields){
    string json="{";
    for(const auto& [key,value]:fields){
        if(json.size()>1)json+=",";
        json+=quote(key)+":"+quote(value);
    }
    return json+"}";
}
Fields takeoffValues(const Aircraft& plane,const Output& out){
    const auto& result=out.result;
    const auto& speeds=result.speeds;
    const auto& setting=out.setting;
    const string temperature=setting.reduced()?std::to_string(setting.temp):"";
    const bool fits=out.runwayLimit>0 && result.gradient>=2.4;
    return {
        {"flap_setting",result.flap=="1+F"?"1":result.flap},
        {"thrust_setting",thrustName(plane,setting)},{"bleed_setting",out.bleeds},
        {"anti_ice_setting",out.ice},{"flex_temperature",temperature},{"max_temperature",temperature},
        {"max_weight",out.runwayLimit>0?fmt(out.runwayLimit):""},
        {"limit_code",!fits?"NO FIT":out.runwayLimit==plane.maxKg?"MTOW":"FIELD"},
        {"speeds_v1",fmt(speeds.v1)},{"speeds_vr",fmt(speeds.vr)},{"speeds_v2",fmt(speeds.v2)}
    };
}
void takeoffRunway(const Database& db,const Aircraft& plane,const Input& x,Fields& data,string& note,string& scenarios){
    const Engine solver{db,plane};
    const auto out=solver.calculate(x);
    const auto& y=out.result;
    const auto values=takeoffValues(plane,out);
    data.insert(values.begin(),values.end());
    data["headwind_component"]=fmt(out.env.head);
    data["crosswind_component"]=fmt(out.env.cross);
    data["speeds_v2_id"]="2";
    const auto other=otherSpeed(plane,x.mass);
    data["speeds_other_id"]=other.first;
    data["speeds_other"]=other.second;
    data["distance_decide"]=fmt(y.decide/.3048);
    data["distance_reject"]=fmt(y.stop/.3048);
    data["distance_margin"]=fmt((x.length-y.stop)/.3048);
    data["distance_continue"]=fmt(y.go/.3048);
    if(y.field>x.length || y.gradient<2.4){
        data["limit_code"]="NO FIT";
        note=y.field>x.length?"INSUFFICIENT RUNWAY":"OEI CLIMB BELOW MODEL MINIMUM";
    }
    if(!y.covered)note+=" GENERIC SPEED ESTIMATE";
    for(bool wet:{true,false})for(int delta:{0,2000}){
        if(scenarios.size()>1)scenarios+=",";
        Input trial=x;
        trial.wind=trial.windDir=0;
        trial.wet=wet;
        trial.mass+=delta;
        if(trial.mass>plane.maxKg){scenarios+="null";continue;}
        try {
            const auto cmp=solver.calculate(trial);
            auto comparison=takeoffValues(plane,cmp);
            if(cmp.result.field>trial.length)comparison["limit_code"]="NO FIT";
            scenarios+=jsonFields(comparison);
        }catch(const std::runtime_error&){scenarios+="null";}
    }
}

string analysis(const Database& db,const Fields& f,bool landing){
    const auto airportId=get(f,"airport"),planned=get(f,"runway"),type=get(f,"type"),engine=get(f,"engine");
    const Aircraft* plane=nullptr;
    for(const auto& [id,a]:landing?db.landing:db.aircraft){
        if(a.type!=type)continue;
        if(a.engine==engine){plane=&a;break;}
        if(!engine.empty() && a.engine.rfind(engine+"/",0)==0)plane=&a;
        if(landing && a.preferred && !plane)plane=&a;
    }
    const auto wx=observation(f);
    const auto wind=wx.wind.empty()?Wind{0,0}:readWind(wx.wind);
    const double mag=get(f,"variation").empty()?missing:variation(f);
    auto magnetic=[&](double direction){
        return std::isfinite(mag) && std::isfinite(direction)
            ?std::to_string(int(std::round(direction-mag+360))%360):string();
    };
    const string speed=wx.wind.empty()?"":fmt(wind.speed);
    Fields conditions{
        {"airport_icao",airportId},{"planned_runway",planned},{"planned_weight",get(f,"weight")},
        {"wind_direction",wx.wind.empty()?"":fmt(wind.direction)},{"wind_speed",speed},
        {"temperature",wx.temp},{"altimeter",wx.qnh.empty()?"":fmt(parse(wx.qnh,"QNH")/33.86388667,2)},
        {"surface_condition",wx.precipitation?"wet":"dry"}
    };
    if(landing && plane)conditions["flap_setting"]=plane->flaps.front().name;
    LandingTables tables;
    Fields automatic{
        {"weight",get(f,"weight")},{"mass","kg"},{"distance","ft"},{"pressure","hPa"},
        {"wind",wx.wind},{"temp",wx.temp},{"qnh",wx.qnh},{"surface",wx.precipitation?"WET":"DRY"},
        {"flaps","OPT"},{"thrust","AUTO"},{"bleeds","AUTO"},{"antiIce","AUTO"},{"flex","AUTO"},{"improved","AUTO"}
    };
    string reason;
    const auto ends=db.airports.find(airportId);
    if(!plane)reason="NO MATCHING AIRCRAFT / ENGINE";
    else if(ends==db.airports.end())reason="NO RUNWAY DATA";
    else if(get(f,"weight").empty())reason=landing?"NO PLANNED LANDING WEIGHT":"NO PLANNED TAKEOFF WEIGHT";
    else if(wx.wind.empty() || wx.temp.empty() || wx.qnh.empty())reason="INCOMPLETE DEPARTURE WEATHER";
    const auto mlw=get(f,"mlw"),trip=get(f,"trip"),mtow=get(f,"mtow");
    string maxPlan;
    if(!mtow.empty() && !mlw.empty() && !trip.empty())
        maxPlan=fmt(std::min(parse(mtow,"MTOW"),parse(mlw,"MLW")+parse(trip,"trip fuel")));
    string json="{\"supported\":"+string(plane?"true":"false")+",\"conditions\":"+jsonFields(conditions)+",\"qnh\":"+quote(wx.qnh)+
        ",\"magWind\":"+quote(wx.wind.empty()?"":magnetic(wind.direction))+
        ",\"maxPlan\":"+quote(maxPlan)+",\"reason\":"+quote(reason)+",\"runways\":[";
    bool first=true;
    if(ends!=db.airports.end())for(const auto& r:ends->second){
        const string length=std::isfinite(r.feet)?fmt(r.feet):"";
        Fields data{
            {"identifier",r.end},{"length",length},{"length_tora",length},{"length_toda",""},
            {"length_asda",""},{"length_lda",length},{"elevation",std::isfinite(r.elev)?fmt(r.elev):""},
            {"true_course",std::isfinite(r.heading)?fmt(r.heading):""},{"magnetic_course",magnetic(r.heading)},
            {"ils_frequency",""},{"limit_obstacle",""},{"thrust_value",""},{"thrust_value_id",""}
        };
        string note,scenarios="[";
        if(reason.empty()){
            try {
                bool approx;
                const Input x=readInput(*plane,r,automatic,approx);
                if(data["elevation"].empty())data["elevation"]=fmt(x.elev);
                if(std::isfinite(r.elev+r.opposite) && std::abs(r.opposite-r.elev)<=.03*r.feet)
                    data["gradient"]=fmt(x.slope,2);
                if(landing){
                    landingRunway(*plane,x,data,tables,r.end==planned);
                }else{
                    takeoffRunway(db,*plane,x,data,note,scenarios);
                }
                if(approx)note+=" APPROXIMATE RUNWAY";
            }catch(const std::runtime_error& e){note=e.what();}
        }
        if(!first)json+=",";
        first=false;
        json+="{\"data\":"+jsonFields(data)+",\"note\":"+quote(note)+",\"scenarios\":"+scenarios+"]}";
    }
    json+="]";
    if(landing){
        auto list=[](const std::vector<Fields>& values){
            string out="[";
            for(const auto& v:values){if(out.size()>1)out+=",";out+=jsonFields(v);}
            return out+"]";
        };
        json+=",\"dry\":"+list(tables.dry)+",\"wet\":"+list(tables.wet)+",\"comparisons\":"+list(tables.comparisons)+
            ",\"corrections\":"+list(tables.corrections);
    }
    return json+"}";
}
}
string request(const string& root,const string& path,const Fields& fields){
    try{
        const bool landing=path.rfind("landing/",0)==0;
        const string action=landing?path.substr(8):path;
        if(action=="weather")return weather(fields);
        if(action=="convert")return convert(fields);
        const auto db=Database::acquire(root,landing && action!="airport");
        if(action=="profiles")return profiles(*db,landing);
        if(action=="airport")return airport(*db,get(fields,"airport"));
        if(action=="calculate")return calculate(*db,fields,landing);
        if(action=="analysis")return analysis(*db,fields,landing);
        throw std::runtime_error("Unknown takeoff action");
    }catch(const std::out_of_range&){
        return R"({"error":"Airport, runway or performance data unavailable"})";
    }catch(const std::exception& err){
        return "{\"error\":"+quote(err.what())+"}";
    }
}
}
