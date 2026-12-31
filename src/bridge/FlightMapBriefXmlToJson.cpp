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

#include "bridge/FlightMapBriefXmlToJson.h"

#include "nav/FmsExporter.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace flightmap {
namespace {

struct XmlNode {
    std::string name;
    std::string text;
    std::vector<XmlNode> children;
};

void appendUtf8(std::string& out, unsigned int cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0x10FFFF) {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string decodeEntities(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        if (in[i] != '&') {
            out += in[i++];
            continue;
        }
        size_t semi = in.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 16) {
            out += in[i++];
            continue;
        }
        std::string ent = in.substr(i + 1, semi - i - 1);
        bool handled = true;
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            unsigned int cp = 0;
            bool ok = false;
            if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X')) {
                ok = true;
                for (size_t k = 2; k < ent.size(); ++k) {
                    char c = ent[k];
                    int v = -1;
                    if (c >= '0' && c <= '9') v = c - '0';
                    else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
                    if (v < 0) { ok = false; break; }
                    cp = cp * 16 + static_cast<unsigned int>(v);
                    if (cp > 0x10FFFF) { ok = false; break; }
                }
            } else if (ent.size() > 1) {
                ok = true;
                for (size_t k = 1; k < ent.size(); ++k) {
                    char c = ent[k];
                    if (c < '0' || c > '9') { ok = false; break; }
                    cp = cp * 10 + static_cast<unsigned int>(c - '0');
                    if (cp > 0x10FFFF) { ok = false; break; }
                }
            }
            if (ok && cp > 0) appendUtf8(out, cp);
            else handled = false;
        } else {
            handled = false;
        }
        if (!handled) out += in.substr(i, semi - i + 1);
        i = semi + 1;
    }
    return out;
}

class XmlParser {
public:
    explicit XmlParser(const std::string& s) : s_(s) {}

    bool parse(XmlNode& root) {
        size_t pos = 0;
        skipProlog(pos);
        if (pos >= s_.size()) return false;
        return parseElement(pos, root);
    }

private:
    const std::string& s_;

    static bool isWs(char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    }

    void skipProlog(size_t& pos) {
        while (pos < s_.size()) {
            while (pos < s_.size() && isWs(s_[pos])) ++pos;
            if (s_.compare(pos, 2, "<?") == 0) {
                size_t end = s_.find("?>", pos);
                pos = (end == std::string::npos) ? s_.size() : end + 2;
            } else if (s_.compare(pos, 4, "<!--") == 0) {
                size_t end = s_.find("-->", pos);
                pos = (end == std::string::npos) ? s_.size() : end + 3;
            } else if (s_.compare(pos, 2, "<!") == 0) {
                size_t end = s_.find('>', pos);
                pos = (end == std::string::npos) ? s_.size() : end + 1;
            } else {
                break;
            }
        }
    }

    bool parseElement(size_t& pos, XmlNode& out) {
        if (pos >= s_.size() || s_[pos] != '<') return false;
        ++pos;
        size_t start = pos;
        while (pos < s_.size() && !isWs(s_[pos]) && s_[pos] != '>' && s_[pos] != '/') ++pos;
        if (pos == start) return false;
        out.name = s_.substr(start, pos - start);

        char quote = 0;
        while (pos < s_.size()) {
            char c = s_[pos];
            if (quote) {
                if (c == quote) quote = 0;
                ++pos;
                continue;
            }
            if (c == '"' || c == '\'') {
                quote = c;
                ++pos;
                continue;
            }
            if (c == '/' && pos + 1 < s_.size() && s_[pos + 1] == '>') {
                pos += 2;
                return true;
            }
            if (c == '>') {
                ++pos;
                break;
            }
            ++pos;
        }

        while (pos < s_.size()) {
            if (s_[pos] != '<') {
                size_t next = s_.find('<', pos);
                if (next == std::string::npos) next = s_.size();
                out.text += decodeEntities(s_.substr(pos, next - pos));
                pos = next;
                continue;
            }
            if (pos + 1 < s_.size() && s_[pos + 1] == '/') {
                size_t end = s_.find('>', pos);
                pos = (end == std::string::npos) ? s_.size() : end + 1;
                return true;
            }
            if (s_.compare(pos, 4, "<!--") == 0) {
                size_t end = s_.find("-->", pos);
                pos = (end == std::string::npos) ? s_.size() : end + 3;
                continue;
            }
            if (s_.compare(pos, 9, "<![CDATA[") == 0) {
                size_t end = s_.find("]]>", pos);
                if (end == std::string::npos) {
                    out.text += s_.substr(pos + 9);
                    pos = s_.size();
                } else {
                    out.text += s_.substr(pos + 9, end - (pos + 9));
                    pos = end + 3;
                }
                continue;
            }
            XmlNode child;
            if (!parseElement(pos, child)) return false;
            out.children.push_back(std::move(child));
        }
        return true;
    }
};

std::string trimWs(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

std::string jsonQuote(const std::string& s) {
    return "\"" + jsonEscape(s) + "\"";
}

bool isTrueText(const std::string& text) {
    if (text == "1") return true;
    std::string low;
    low.reserve(text.size());
    for (char c : text) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return low == "true" || low == "yes";
}

// Local weather providers may write UTC dates into the XML. Only the
// database update and SIGMET clocks use Unix seconds in the JSON response.
// Airport METAR/TAF issue times stay in ISO form.
std::string weatherEpoch(const std::string& text) {
    if (text.size() < 20 || text[10] != 'T' || text.back() != 'Z') return text;
    if (text.size() > 20 && (text.size() < 22 || text[19] != '.' ||
        text.find_first_not_of("0123456789", 20) != text.size() - 1)) return text;
    std::tm utc{};
    std::istringstream input(text.substr(0, 19));
    input >> std::get_time(&utc, "%Y-%m-%dT%H:%M:%S");
    if (input.fail()) return text;
#ifdef _WIN32
    const auto seconds = _mkgmtime64(&utc);
#else
    const auto seconds = timegm(&utc);
#endif
    return seconds == -1 ? text : std::to_string(seconds);
}

std::string paddedDigits(const std::string& text, size_t width) {
    if (text.size() >= width || text.find_first_not_of("0123456789") != std::string::npos)
        return text;
    return std::string(width - text.size(), '0') + text;
}

std::string scalarJson(const XmlNode& node, std::string_view parent) {
    auto text = trimWs(node.text);
    if (text.empty()) return "{}";

    const auto& key = node.name;
    if (parent == "database_updates" ||
        (parent == "sigmet" && (key == "issued" || key == "start" || key == "end"))) {
        text = weatherEpoch(text);
    } else if (parent == "fix" || parent == "alternate" || parent == "general") {
        // Keep the fixed widths of courses and winds. Wind profile levels
        // have their own unpadded representation.
        if (key == "track_true" || key == "track_mag" || key == "heading_true" ||
            key == "heading_mag" || key == "wind_dir" || key == "avg_wind_dir" ||
            key == "avg_wind_spd") {
            text = paddedDigits(text, 3);
        } else if (key == "wind_spd") {
            text = paddedDigits(text, 2);
        } else if (parent == "alternate" && (key == "avg_wind_comp" || key == "avg_tdv")) {
            const bool negative = text.front() == '-';
            const auto digits = text.substr(negative || text.front() == '+' ? 1 : 0);
            if (!digits.empty() && digits.find_first_not_of("0123456789") == std::string::npos)
                text = (negative ? "M" : "P") + paddedDigits(digits, key == "avg_tdv" ? 2 : 3);
        }
    }
    // In particular, durations, timestamps, flags, counts and IDs are strings.
    return jsonQuote(text);
}

// Preserve every XML container (including navlog.fix and wind_data.level).
// A single child keeps its native shape. Repeated siblings share one key and
// form an ordered array, even when they are non-adjacent or at the OFP root.
void appendJson(const XmlNode& node, std::string_view parent, std::string& out) {
    if (node.children.empty()) {
        out += scalarJson(node, parent);
        return;
    }

    using Group = std::vector<const XmlNode*>;
    std::vector<Group> groups;
    for (const auto& child : node.children) {
        auto group = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
            return g.front()->name == child.name;
        });
        if (group == groups.end()) groups.push_back({&child});
        else group->push_back(&child);
    }

    out += '{';
    bool first = true;
    for (const auto& items : groups) {
        if (!first) out += ',';
        first = false;
        out += jsonQuote(items.front()->name);
        out += ':';
        if (items.size() > 1) out += '[';
        for (size_t i = 0; i < items.size(); ++i) {
            if (i) out += ',';
            appendJson(*items[i], node.name, out);
        }
        if (items.size() > 1) out += ']';
    }
    out += '}';
}

} // namespace


// Build the XPN from this OFP's own main navlog, never from the current UI
// route or the alternate. Existing plans can be served after an upgrade.
static const XmlNode& field(const XmlNode& node, const char* name) {
    static const XmlNode empty;
    for (const auto& child : node.children)
        if (child.name == name) return child;
    return empty;
}

static std::string valueOf(const XmlNode& node, const char* name) {
    return trimWs(field(node, name).text);
}

static bool coordinates(const XmlNode& node, Waypoint& wp) {
    auto number = [](const std::string& text, double limit, double& out) {
        char* end = nullptr;
        out = std::strtod(text.c_str(), &end);
        return !text.empty() && *end == '\0' && out >= -limit && out <= limit;
    };
    return number(valueOf(node, "pos_lat"), 90, wp.lat) &&
           number(valueOf(node, "pos_long"), 180, wp.lon);
}

static bool validToken(const std::string& s) {
    return !s.empty() && s.size() <= 24 &&
           s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos;
}

bool validXpnName(const std::string& name) {
    if (name.size() < 18 || name.size() > 36 || name.compare(8, 5, "_XPN_") != 0 ||
        name.compare(name.size() - 4, 4, ".fms") != 0) return false;
    return validToken(name.substr(0, 8)) &&
           name.find_first_not_of("0123456789", 13) == name.size() - 4;
}

bool buildLocalXpn(std::string& xml, int port, std::string& filename, std::string& content,
                   bool generateFile) {
    XmlNode root;
    XmlParser parser(xml);
    if (!parser.parse(root) || root.name != "OFP") return false;
    const auto& origin = field(root, "origin");
    const auto& destination = field(root, "destination");
    const auto& params = field(root, "params");
    const auto& navlog = field(root, "navlog");
    FmsExportParams plan;
    plan.dep = valueOf(origin, "icao_code");
    plan.arr = valueOf(destination, "icao_code");
    if (plan.dep.size() != 4 || plan.arr.size() != 4 ||
        !validToken(plan.dep) || !validToken(plan.arr) || navlog.children.empty()) return false;
    plan.cycle = valueOf(params, "airac");
    if (plan.cycle.size() != 4 || plan.cycle.find_first_not_of("0123456789") != std::string::npos)
        plan.cycle = "0000";
    auto id = valueOf(params, "request_id");
    if (id.empty()) id = valueOf(params, "time_generated");
    filename = plan.dep + plan.arr + "_XPN_" + id + ".fms";
    if (!validXpnName(filename)) return false;

    Waypoint dep{"1", plan.dep, "ADEP"}, arr{"1", plan.arr, "ADES"};
    if (!coordinates(origin, dep) || !coordinates(destination, arr)) return false;
    plan.waypoints.push_back(dep);
    for (const auto& fix : navlog.children) {
        if (fix.name != "fix" || isTrueText(valueOf(fix, "is_sid_star"))) continue;
        const auto ident = valueOf(fix, "ident");
        const auto type = valueOf(fix, "type");
        if (ident == plan.dep || ident == plan.arr || ident == "TOC" || ident == "TOD" ||
            ident == "T O C" || ident == "T O D" || type == "apt") continue;
        if (!validToken(ident)) return false;
        auto airway = valueOf(fix, "via_airway");
        airway = airway.substr(0, airway.find('-'));
        if (plan.waypoints.size() == 1 || airway == "DCT" || !validToken(airway)) airway = "DRCT";
        Waypoint wp{type == "vor" ? "3" : type == "ndb" ? "2" : type == "ltlg" ? "28" : "11",
                    ident, airway};
        if (!coordinates(fix, wp)) return false;
        plan.waypoints.push_back(wp);
    }
    plan.waypoints.push_back(arr);
    if (generateFile) content = FmsExporter::generate(plan);

    const auto directory = "http://127.0.0.1:" + std::to_string(port) + "/api/rayleighbrief/fms/";
    const auto block = "<fms_downloads>\n    <directory>" + directory + "</directory>\n"
        "    <xpn><name>X-Plane 11/12 (No SID/STAR)</name><link>" + filename +
        "</link></xpn>\n    <pdf><name></name><link></link></pdf>\n  </fms_downloads>";
    const std::string closing = "</fms_downloads>";
    const auto start = xml.find("<fms_downloads>");
    if (start == std::string::npos) {
        const auto end = xml.rfind("</OFP>");
        if (end == std::string::npos) return false;
        xml.insert(end, "  " + block + "\n");
    } else {
        const auto end = xml.find(closing, start);
        if (end == std::string::npos) return false;
        xml.replace(start, end + closing.size() - start, block);
    }
    return true;
}

// The XML template reserves a blank files.file. In JSON, advertise the actual
// local XPN in both download sections without changing the saved XML or PDF.
static void fillLocalFileEntry(XmlNode& root) {
    const auto& downloads = field(root, "fms_downloads");
    const auto& xpn = field(downloads, "xpn");
    const auto base = valueOf(downloads, "directory");
    if (base.rfind("http://127.0.0.1:", 0) != 0 || !validXpnName(valueOf(xpn, "link"))) return;
    for (auto& files : root.children) {
        if (files.name != "files") continue;
        const auto directory = valueOf(files, "directory");
        if (!directory.empty() && directory != base) return;
        XmlNode* dir = nullptr;
        XmlNode* entry = nullptr;
        for (auto& child : files.children) {
            if (child.name == "directory") dir = &child;
            if (child.name == "file") {
                if (entry || !valueOf(child, "link").empty() || !valueOf(child, "name").empty()) return;
                entry = &child;
            }
        }
        if (dir && entry) {
            dir->text = base;
            entry->children = xpn.children;
        }
        return;
    }
}

bool rayleighBriefXmlToJson(const std::string& xml, std::string& jsonOut) {
    if (xml.empty()) return false;
    XmlNode root;
    XmlParser parser(xml);
    if (!parser.parse(root)) return false;
    if (root.name != "OFP") return false;

    fillLocalFileEntry(root);
    std::string out;
    out.reserve(xml.size());
    appendJson(root, {}, out);
    jsonOut = std::move(out);
    return true;
}

} // namespace flightmap
