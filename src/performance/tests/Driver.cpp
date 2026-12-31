#include "../Takeoff.h"
#include "bridge/FlightMapBriefXmlToJson.h"
#include <iostream>
#include <iterator>
// Smoke-test the plugin's native request entry without loading X-Plane.
// Arguments are web root, action and individual key=value pairs.
int main(int argc, char** argv) {
    if(argc<3)return 2;
    if(std::string(argv[2])=="xml"){
        const std::string xml(std::istreambuf_iterator<char>{std::cin},{});
        std::string json;
        if(!flightmap::rayleighBriefXmlToJson(xml,json))return 3;
        std::cout<<json;
        return 0;
    }
    flightmap::takeoff::Fields f;
    for(int i=3;i<argc;i++){
        std::string item=argv[i];
        auto sep=item.find('=');
        if(sep==std::string::npos)return 2;
        f[item.substr(0,sep)]=item.substr(sep+1);
    }
    std::cout<<flightmap::takeoff::request(argv[1],argv[2],f)<<'\n';
}
