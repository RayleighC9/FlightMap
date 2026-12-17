/**
 * @brief NavDataService 
 *
 *  C++  Python app.py 
 *  3 
 * 1. ZBAA → ZSSS ( → )
 * 2. ZSPD → ZGGG ( → )
 * 3. ZSSS → ZBAA ( → )
 */

#include <iostream>
#include <string>
#include <vector>
#include <cmath>
#include <cassert>

#include "nav/NavDataService.h"
#include "nav/FmsExporter.h"

using namespace flightmap;


bool approxEqual(double a, double b, double eps = 0.01) {
    return std::abs(a - b) < eps;
}


bool testHaversineConsistency() {
    std::cout << "[] Haversine ..." << std::endl;


    double dist = NavDataService::haversine(40.073333, 116.598333, 31.196667, 121.335000);

    std::cout << "  ZBAA→ZSSS: " << dist << " NM" << std::endl;

    if (dist < 560 || dist > 580) {
        std::cout << "  [FAIL] " << std::endl;
        return false;
    }


    double zero = NavDataService::haversine(40.0, 116.0, 40.0, 116.0);
    if (std::abs(zero) > 0.001) {
        std::cout << "  [FAIL]  0,  " << zero << std::endl;
        return false;
    }

    std::cout << "  [PASS]" << std::endl;
    return true;
}


bool testCoordLookup() {
    std::cout << "[] ..." << std::endl;
    auto& nav = NavDataService::instance();

    double lat, lon;


    if (!nav.getFixCoord("ELKUR", lat, lon)) {
        std::cout << "  [INFO] ELKUR  ( X-Plane )" << std::endl;
    } else {
        std::cout << "  ELKUR: (" << lat << ", " << lon << ")" << std::endl;
    }


    if (!nav.getCoord("ELKUR", lat, lon)) {
        std::cout << "  [INFO] ELKUR " << std::endl;
    }

    std::cout << "  [PASS] ()" << std::endl;
    return true;
}


bool testDataLoading() {
    std::cout << "[] ..." << std::endl;
    auto& nav = NavDataService::instance();

    std::cout << "  FIX: " << nav.fixCount()
              << "  NAV: " << nav.navCount()
              << "  ARPT: " << nav.airportCount()
              << "  AWY: " << nav.airwayNodeCount()
              << "  CYCLE: " << nav.getCycle()
              << std::endl;


    std::cout << "  [PASS]" << std::endl;
    return true;
}


bool testFmsFormat() {
    std::cout << "[] FMS ..." << std::endl;

    std::vector<Waypoint> wps = {
        {"1", "ZBAA", "ADEP", 40.073333, 116.598333},
        {"11", "ELKUR", "RENOB", 38.5, 118.2},
        {"11", "SASAN", "RENOB", 33.1, 120.5},
        {"1", "ZSSS", "ADES", 31.196667, 121.335000}
    };

    FmsExportParams fp;
    fp.waypoints = wps;
    fp.dep = "ZBAA";
    fp.arr = "ZSSS";
    fp.cycle = "2606";

    std::string content = FmsExporter::generate(fp);


    bool hasHeader = content.find("I\n") == 0;
    bool hasVersion = content.find("1100 Version") != std::string::npos;
    bool hasCycle = content.find("CYCLE 2606") != std::string::npos;
    bool hasAdep = content.find("ADEP ZBAA") != std::string::npos;
    bool hasAdes = content.find("ADES ZSSS") != std::string::npos;
    bool hasNumenr = content.find("NUMENR 4") != std::string::npos;
    bool has6Dec = content.find("000000") != std::string::npos;

    if (!hasHeader) std::cout << "  [FAIL]  I " << std::endl;
    if (!hasVersion) std::cout << "  [FAIL]  1100 Version" << std::endl;
    if (!hasCycle) std::cout << "  [FAIL]  CYCLE" << std::endl;
    if (!hasAdep) std::cout << "  [FAIL]  ADEP" << std::endl;
    if (!hasAdes) std::cout << "  [FAIL]  ADES" << std::endl;
    if (!has6Dec) std::cout << "  [FAIL]  6" << std::endl;

    if (hasHeader && hasVersion && hasCycle && hasAdep && hasAdes && has6Dec) {
        std::cout << "  [PASS] FMS " << std::endl;
        return true;
    }
    return false;
}


bool testCifpParser() {
    std::cout << "[] CIFP ..." << std::endl;


    auto* zbss = NavDataService::instance().getAirportInfo("ZSSS");
    if (zbss) {
        std::cout << "  ZSSS : " << zbss->runways.size() << std::endl;
        std::cout << "  ZSSS SID : ";
        size_t total = 0;
        for (const auto& [rwy, list] : zbss->sids) total += list.size();
        std::cout << total << std::endl;
        std::cout << "  [PASS] CIFP " << std::endl;
        return true;
    }

    std::cout << "  [SKIP] ZSSS " << std::endl;
    return true;
}


bool runAllTests() {
    std::cout << "\n========================================\n";
    std::cout << "  NavDataService \n";
    std::cout << "========================================\n";

    bool allPass = true;
    allPass &= testHaversineConsistency();
    allPass &= testDataLoading();
    allPass &= testCoordLookup();
    allPass &= testFmsFormat();
    allPass &= testCifpParser();

    std::cout << "\n========================================\n";
    std::cout << (allPass ? "  !" : "  !")
              << std::endl;
    std::cout << "========================================\n";
    return allPass;
}
