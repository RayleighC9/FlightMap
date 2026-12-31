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
#include "bridge/BriefingStore.h"
#include "bridge/BriefingPdf.h"
#include "bridge/FlightMapBriefXmlToJson.h"
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string_view>
#include <utility>

namespace flightmap {
namespace {
namespace fs = std::filesystem;
constexpr size_t keepPlans = 10;
constexpr size_t maxImage = 3 * 1024 * 1024;
constexpr size_t maxObjects = 8192;

std::string readBytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

bool writeBytes(const std::string& file, const std::string& data) {
    std::error_code ec;
    fs::create_directories(fs::path(file).parent_path(), ec);
    if (ec) return false;
    const auto temp = file + ".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out.write(data.data(), data.size());
    out.close();
    if (out.good()) {
        fs::rename(temp, file, ec);
        if (!ec) return true;
    }
    fs::remove(temp, ec);
    return false;
}

bool cityPair(std::string_view s) {
    return s.size() == 8 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == s.npos;
}

bool managedXml(const std::string& name) {
    return name == "ofp.xml" || name == "FlightMap_RayleighBrief.xml" ||
        (name.size() > 8 && cityPair(name.substr(0,8)) && name.substr(8) == "_RayleighBrief.xml");
}

// File groups share the same route and request_id, even on repeated city pairs.
std::string releaseKey(const std::string& name) {
    return name.substr(0,8) + "_" + name.substr(13, name.size()-17);
}

std::string imageKey(const std::string& name) {
    if (name.size() < 9 || name.size() > 48 || !cityPair(name.substr(0,8)) || name[8] != '_') return {};
    auto pos = name.find('_',9);
    if (pos == name.npos) pos = 8; // pre-versioned image
    else if (pos < 10 || pos > 28 || name.find_first_not_of("0123456789",9) != pos) return {};
    const auto suffix = name.substr(pos);
    const bool winds = suffix.size()==15 && suffix.compare(0,6,"_WINDS")==0 &&
        suffix.find_first_not_of("0123456789",6)==11 && suffix.substr(11)==".png";
    if (!winds && suffix!="_WEATHER.png" && suffix!="_ROUTE.png" && suffix!="_PROFILE.png") return {};
    return name.substr(0,pos);
}

template<class F>
void regularFiles(const std::string& dir, F visit) {
    std::error_code ec;
    if (fs::is_symlink(fs::symlink_status(dir,ec))) return;
    fs::directory_iterator it(dir,ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code error;
        if (!fs::is_regular_file(it->symlink_status(error))) continue;
        const auto time = it->last_write_time(error);
        if (!error) visit(it->path(), time);
    }
}

std::string latestFile(const std::string& dir, bool legacy) {
    std::string best;
    fs::file_time_type when{};
    regularFiles(dir,[&](const fs::path& file, auto time) {
        if (legacy ? file.extension() != ".xml" : !managedXml(file.filename().u8string())) return;
        if (best.empty() || time > when) {
            when = time;
            best = file.string();
        }
    });
    return best;
}

void pruneXml(const std::string& dir, const std::string& keep) {
    if (keep.empty()) return;
    const auto retained = fs::path(keep).filename();
    regularFiles(dir,[&](const fs::path& path, auto) {
        if (path.filename() != retained && managedXml(path.filename().u8string())) {
            std::error_code ec;
            fs::remove(path,ec);
        }
    });
}

std::string pdfFile(const std::string& dir, const std::string& name) {
    auto file = briefingPdf::path(dir,name);
    if (briefingPdf::matches(file,name)) return file;
    file = dir + "/pdf/" + name.substr(0,8) + "_RayleighBrief.pdf";
    return briefingPdf::matches(file,name) ? file : "";
}

// Same object order as briefingDocument.js: catalog first, document info last.
// The file header, byte offsets, xref and trailer are built only on a PDF GET.
std::string renderPdf(const std::string& name, const std::vector<std::string>& objects) {
    if (objects.empty()) return {};
    std::string bytes = briefingPdf::prefix(name);
    std::ostringstream xref;
    xref << "xref\n0 " << objects.size()+1 << "\n0000000000 65535 f \n" << std::setfill('0');
    for (size_t i=0; i<objects.size(); ++i) {
        xref << std::setw(10) << bytes.size() << " 00000 n \n";
        bytes += std::to_string(i+1) + " 0 obj\n";
        bytes += objects[i];
        bytes += "\nendobj\n";
    }
    xref << "trailer\n<< /Size " << objects.size()+1 << " /Root 1 0 R /Info " << objects.size()
         << " 0 R >>\nstartxref\n" << bytes.size() << "\n%%EOF\n";
    return bytes + xref.str();
}
} // namespace

BriefingStore::BriefingStore(std::string dir, std::string legacy, int port)
    : dir_(std::move(dir)), legacy_(std::move(legacy)), port_(port) {
    // Migrate existing oversized histories without creating a new plan or folder.
    pruneXml(dir_,latestFile(dir_,false));
    prune();
}

bool BriefingStore::prepare(Plan& plan) const {
    std::string unused;
    if (!buildLocalXpn(plan.xml, port_, plan.xpn, unused, false)) return false;
    plan.pdf = plan.xpn.substr(0,8) + "_PDF_" + plan.xpn.substr(13,plan.xpn.size()-17) + ".pdf";
    const auto images = plan.xml.find("<images>");
    const std::string local = "<directory>http://127.0.0.1:";
    const auto start = plan.xml.find(local, images);
    const auto end = plan.xml.find("/api/rayleighbrief/images/</directory>",start);
    if (start != std::string::npos && end < plan.xml.find("</images>",images) && end-start <= local.size()+5)
        plan.xml.replace(start,end-start,local+std::to_string(port_));
    briefingPdf::attach(plan.xml,port_,plan.pdf,!plan.objects.empty() || !pdfFile(dir_,plan.pdf).empty());
    plan.xml.erase(plan.xml.find_last_not_of(" \t\r\n")+1);
    plan.xml.push_back('\n');
    return true;
}

void BriefingStore::publish(Plan plan) {
    cleared_ = false;
    // Never accumulate unrequested weather refreshes. Keep issued URLs usable.
    if (!plans_.empty() && !plans_.front().requested) plans_.pop_front();
    plans_.push_front(std::move(plan));
    if (plans_.size() > keepPlans) plans_.pop_back();
}

bool BriefingStore::stage(const std::string& body, const std::function<bool(const std::string&)>& commit) {
    // A single framed upload publishes XML, chart bytes and page objects atomically.
    Plan plan;
    size_t objectBytes = 0;
    bool oversized = false;
    std::string_view rest(body);
    while (!rest.empty()) {
        const size_t line = rest.find('\n'), space = rest.find(' ');
        if (line > 64 || !space || space >= line) return false;
        size_t size = 0;
        const auto parsed = std::from_chars(rest.data()+space+1,rest.data()+line,size);
        if (parsed.ec != std::errc{} || parsed.ptr != rest.data()+line || !size) return false;
        const std::string key(rest.substr(0,space));
        rest.remove_prefix(line+1);
        if (size > rest.size()) return false;
        const auto data = rest.substr(0,size);
        rest.remove_prefix(size);
        if (key == "xml") {
            if (!plan.xml.empty() || size > briefingPdf::maxXml) return false;
            plan.xml.assign(data);
        } else if (key == "obj") {
            // Reserve room for object wrappers and xref entries. A large print
            // layout should never prevent an EFB or MCDU from getting the plan.
            objectBytes += size + 48;
            if (objectBytes + 256 > briefingPdf::maxPdf || plan.objects.size() >= maxObjects) {
                oversized = true;
                plan.objects.clear();
            }
            if (!oversized) plan.objects.emplace_back(data);
        } else {
            if (plan.images.size() >= 6 || size > maxImage || imageKey(key).empty() ||
                data.substr(0,8) != "\x89PNG\r\n\x1a\n" || !plan.images.emplace(key,data).second) return false;
        }
    }
    if (plan.xml.empty() || !prepare(plan)) return false;
    for (const auto& image : plan.images)
        if (imageKey(image.first) != releaseKey(plan.xpn)) return false;
    if (commit && !commit(plan.pdf)) return false;
    publish(std::move(plan));
    return true;
}

// Reading a shared plan must not count as an aircraft download or export.
std::string BriefingStore::preview(const std::string& pdf, const std::string& part) const {
    if (cleared_ || plans_.empty() || plans_.front().pdf != pdf) return {};
    const auto& plan = plans_.front();
    if (part == "xml") return plan.xml;
    if (part == "pdf") return renderPdf(pdf,plan.objects);
    auto found = plan.images.find(part);
    return found == plan.images.end() ? std::string{} : found->second;
}

bool BriefingStore::saveXml(const Plan& plan) const {
    const auto file = dir_ + "/ofp.xml";
    if (readBytes(file) != plan.xml && !writeBytes(file,plan.xml)) return false;
    // Remove only our previous per-route XMLs, after the replacement is safe.
    pruneXml(dir_,file);
    return true;
}

// Explicit export endpoint retained for older clients. No implicit XPN write.
bool BriefingStore::exportPlan(const std::string& body, const std::string& xmlSize) {
    Plan plan;
    std::string_view pdf;
    if (!briefingPdf::split(body,xmlSize,plan.xml,pdf) || !prepare(plan)) return false;
    if (!pdf.empty()) {
        if (!briefingPdf::save(dir_,plan.pdf,pdf)) return false;
        briefingPdf::attach(plan.xml,port_,plan.pdf,true);
        prune();
    }
    if (!saveXml(plan)) return false;
    plan.requested = true;
    publish(std::move(plan));
    return true;
}

std::string BriefingStore::latestXml() {
    if (cleared_) return {};
    if (plans_.empty()) {
        auto file = latestFile(dir_,false);
        if (file.empty()) file = latestFile(legacy_,true);
        if (file.empty()) return {};
        Plan plan;
        plan.xml = readBytes(file);
        if (plan.xml.compare(0,3,"\xef\xbb\xbf")==0) plan.xml.erase(0,3);
        if (!prepare(plan)) return plan.xml;
        publish(std::move(plan));
    }
    auto& latest = plans_.front();
    latest.requested = true;
    // Keep aircraft imports usable on a read-only install.
    saveXml(latest);
    return latest.xml;
}

std::string BriefingStore::download(const std::string& name) {
    const bool pdf = briefingPdf::validName(name);
    if (!pdf && !validXpnName(name)) return {};
    const auto file = pdf ? pdfFile(dir_,name) : dir_ + "/fms/" + name;
    if (!file.empty()) {
        auto data = readBytes(file);
        if (!data.empty()) return data;
    }
    for (auto& plan : plans_) {
        if (pdf ? plan.pdf != name : plan.xpn != name) continue;
        plan.requested = true;
        if (pdf) {
            auto bytes = renderPdf(name,plan.objects);
            if (!bytes.empty() && briefingPdf::save(dir_,name,bytes)) prune();
            return bytes;
        }
        auto xml = plan.xml;
        std::string xpn, data;
        if (!buildLocalXpn(xml,port_,xpn,data) || xpn != name) return {};
        if (writeBytes(file,data)) prune();
        return data;
    }
    // A restarted plugin can still serve a previously issued XPN URL directly.
    if (!pdf) {
        auto xml = readBytes(dir_ + "/ofp.xml");
        std::string xpn, data;
        if (!xml.empty() && buildLocalXpn(xml,port_,xpn,data) && xpn == name) {
            if (writeBytes(file,data)) prune();
            return data;
        }
        return readBytes(legacy_ + "/fms/" + name);
    }
    return {};
}

std::string BriefingStore::image(const std::string& name) {
    if (imageKey(name).empty()) return {};
    const auto file = dir_ + "/images/" + name;
    auto stored = readBytes(file);
    if (!stored.empty()) return stored;
    for (auto& plan : plans_) {
        const auto found = plan.images.find(name);
        if (found == plan.images.end()) continue;
        plan.requested = true;
        if (writeBytes(file,found->second)) prune();
        return found->second;
    }
    return {};
}

bool BriefingStore::saveImage(const std::string& name, const std::string& data) {
    if (imageKey(name).empty() || data.size() > maxImage || data.compare(0,8,"\x89PNG\r\n\x1a\n") != 0)
        return false;
    if (!writeBytes(dir_ + "/images/" + name,data)) return false;
    prune();
    return true;
}

void BriefingStore::prune() const {
    // Group by release across all three directories. Never traverse exports,
    // X-Plane FMS plans, legacy directories or unrelated file names.
    struct Group {
        fs::file_time_type time{};
        std::vector<fs::path> files;
    };
    std::map<std::string,Group> groups;
    auto add = [&](const std::string& key, const fs::path& file, auto time) {
        if (key.empty()) return;
        auto& group = groups[key];
        if (group.files.empty() || time > group.time) group.time = time;
        group.files.push_back(file);
    };
    regularFiles(dir_+"/fms",[&](const fs::path& file, auto time) {
        const auto name = file.filename().u8string();
        if (validXpnName(name)) add(releaseKey(name),file,time);
    });
    regularFiles(dir_+"/pdf",[&](const fs::path& file, auto time) {
        auto name = file.filename().u8string();
        if (name.size()>8 && cityPair(name.substr(0,8)) && name.substr(8)=="_RayleighBrief.pdf") {
            // Old PDFs have their exact request_id in the second header line.
            std::ifstream in(file,std::ios::binary);
            char first[12]{}, marker[64]{};
            if (!in.getline(first,sizeof(first)) || !in.getline(marker,sizeof(marker))) return;
            const auto prefix = "%RayleighBrief " + name.substr(0,8) + " ";
            if (std::string(first)!="%PDF-1.4" || std::string(marker).find(prefix)!=0) return;
            name = name.substr(0,8) + "_PDF_" + std::string(marker).substr(prefix.size()) + ".pdf";
        }
        if (briefingPdf::validName(name)) add(releaseKey(name),file,time);
    });
    regularFiles(dir_+"/images",[&](const fs::path& file, auto time) {
        auto key = imageKey(file.filename().u8string());
        if (key.size()==8) {
            // Legacy route-only PNGs belonged to the last release for that pair.
            const auto prefix = key + "_";
            for (auto it=groups.lower_bound(prefix); it!=groups.end() && it->first.find(prefix)==0; ++it)
                if (key.size()==8 || it->second.time > groups.at(key).time) key = it->first;
        }
        add(key,file,time);
    });
    if (groups.size() <= keepPlans) return;
    std::vector<const Group*> ordered;
    for (const auto& group : groups) ordered.push_back(&group.second);
    std::stable_sort(ordered.begin(),ordered.end(),[](const Group* a,const Group* b) {
        return a->time > b->time;
    });
    for (size_t i=keepPlans; i<ordered.size(); ++i) {
        for (const auto& file : ordered[i]->files) {
            std::error_code ec;
            fs::remove(file,ec);
        }
    }
}

} // namespace flightmap
