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
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace flightmap::briefingPdf {

constexpr size_t maxXml = 4 * 1024 * 1024;
constexpr size_t maxPdf = 8 * 1024 * 1024;

// Old clients send XML only. New clients append the PDF after xml_size bytes.
inline bool split(const std::string& body, const std::string& sizeParam,
                  std::string& xml, std::string_view& pdf) {
    size_t bytes = body.size();
    if (!sizeParam.empty()) {
        if (sizeParam.size() > 7 || sizeParam.find_first_not_of("0123456789") != std::string::npos) return false;
        bytes = std::stoul(sizeParam);
        if (bytes >= body.size() || body.size() - bytes > maxPdf) return false;
    }
    if (!bytes || bytes > maxXml) return false;
    xml.assign(body, 0, bytes);
    pdf = std::string_view(body).substr(bytes);
    return xml.find("<OFP>") != std::string::npos && xml.find("</OFP>") != std::string::npos;
}

inline bool validName(const std::string& name) {
    return name.size() >= 18 && name.size() <= 36 && name.compare(8,5,"_PDF_")==0 &&
        name.compare(name.size()-4,4,".pdf")==0 &&
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")==8 &&
        name.find_first_not_of("0123456789",13)==name.size()-4;
}

inline std::string prefix(const std::string& name) {
    return "%PDF-1.4\n%RayleighBrief " + name.substr(0,8) + " " + name.substr(13,name.size()-17) + "\n";
}

// Manual exports retain the user-facing name. Downloads are per release.
inline std::string path(const std::string& dir, const std::string& name, bool manual=false) {
    return manual ? dir + "/exports/" + name.substr(0,8) + "_RayleighBrief.pdf" : dir + "/pdf/" + name;
}

inline bool matches(const std::string& file, const std::string& name) {
    const auto marker = prefix(name);
    std::ifstream in(file, std::ios::binary);
    std::string header(marker.size(), '\0');
    return in.read(header.data(), header.size()) && header == marker;
}

inline bool save(const std::string& dir, const std::string& name, std::string_view bytes, bool manual=false) {
    if (!validName(name) || bytes.size() > maxPdf || bytes.find(prefix(name)) != 0 ||
        bytes.size() < 6 || bytes.substr(bytes.size()-6) != "%%EOF\n") return false;
    std::error_code ec;
    const auto file = path(dir,name,manual);
    std::filesystem::create_directories(std::filesystem::path(file).parent_path(),ec);
    if (ec) return false;
    const auto temp = file + ".tmp";
    std::ofstream out(temp,std::ios::binary | std::ios::trunc);
    out.write(bytes.data(),bytes.size());
    out.close();
    if (!out.good()) return false;
    std::filesystem::rename(temp,file,ec);
    if (ec) {
        std::filesystem::remove(temp,ec);
        return false;
    }
    return true;
}

// Advertising a downloadable document never writes it to disk.
inline void attach(std::string& xml, int port, const std::string& name, bool available) {
    if (!validName(name)) return;
    const auto begin = xml.find("<files>");
    const auto end = xml.find("</files>",begin);
    const auto directory = xml.find("<directory>",begin);
    const auto pdf = xml.find("<pdf>",directory);
    const auto close = xml.find("</pdf>",pdf);
    if (end==std::string::npos || close>=end) return;
    if (!available && xml.substr(pdf,close-pdf).find(name)==std::string::npos) return;
    const std::string base = "http://127.0.0.1:"+std::to_string(port)+"/api/rayleighbrief/fms/";
    const std::string entry = available ? "<pdf><name>PDF Document</name><link>"+name+"</link></pdf>"
                                        : "<pdf><name></name><link></link></pdf>";
    xml.replace(directory,close+6-directory,"<directory>"+(available?base:"")+"</directory>\n    "+entry);
    const auto fms = xml.find("<fms_downloads>");
    const auto start = xml.find("<pdf>",fms);
    const auto stop = xml.find("</pdf>",start);
    if (stop!=std::string::npos && stop<xml.find("</fms_downloads>",fms))
        xml.replace(start,stop+6-start,entry);
}

} // namespace flightmap::briefingPdf
