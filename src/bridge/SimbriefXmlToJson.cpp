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

#include "bridge/SimbriefXmlToJson.h"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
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

bool parseInt64(const std::string& s, long long& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    errno = 0;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (end == s.c_str() || *end != '\0' || errno == ERANGE) return false;
    out = v;
    return true;
}

std::string formatDuration(long long totalSec, bool signedOut) {
    std::string sign;
    if (totalSec < 0) {
        sign = "-";
        if (totalSec != LLONG_MIN) totalSec = -totalSec;
    } else if (signedOut && totalSec > 0) {
        sign = "+";
    }
    long long h = totalSec / 3600;
    int m = static_cast<int>((totalSec % 3600) / 60);
    int s = static_cast<int>(totalSec % 60);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%s%02lld:%02d:%02d", sign.c_str(), h, m, s);
    return buf;
}

std::string formatDurationText(const std::string& text, bool signedOut) {
    long long v = 0;
    if (parseInt64(text, v)) return formatDuration(v, signedOut);
    return text;
}

std::string formatIsoUtc(long long sec) {
    long long days = sec / 86400;
    long long rem = sec % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    long long z = days + 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned long long doe = static_cast<unsigned long long>(z - era * 146097);
    unsigned long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long year = static_cast<long long>(yoe) + era * 400;
    unsigned long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned long long mp = (5 * doy + 2) / 153;
    unsigned int day = static_cast<unsigned int>(doy - (153 * mp + 2) / 5 + 1);
    unsigned int month = static_cast<unsigned int>(mp < 10 ? mp + 3 : mp - 9);
    year += (month <= 2);
    int hh = static_cast<int>(rem / 3600);
    int mm = static_cast<int>((rem % 3600) / 60);
    int ss = static_cast<int>(rem % 60);
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02uT%02d:%02d:%02dZ",
                  year, month, day, hh, mm, ss);
    return buf;
}

std::string formatIsoText(const std::string& text) {
    long long v = 0;
    if (parseInt64(text, v)) return formatIsoUtc(v);
    return text;
}

std::string formatTimezone(const std::string& text) {
    if (text.empty() || text.find(':') != std::string::npos) return text;
    long long hours = 0;
    if (!parseInt64(text, hours)) return text;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%c%02lld:00:00", hours < 0 ? '-' : '+',
                  hours < 0 ? -hours : hours);
    return buf;
}

bool isTrueText(const std::string& text) {
    if (text == "1") return true;
    std::string low;
    low.reserve(text.size());
    for (char c : text) low += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return low == "true" || low == "yes";
}

bool nodeHasValue(const XmlNode& node) {
    if (node.children.empty()) return !trimWs(node.text).empty();
    for (const auto& c : node.children) {
        if (nodeHasValue(c)) return true;
    }
    return false;
}

bool allEmptyNodes(const std::vector<const XmlNode*>& items) {
    for (const XmlNode* it : items) {
        if (it->children.empty() && trimWs(it->text).empty()) continue;
        if (nodeHasValue(*it)) return false;
    }
    return true;
}

bool endsWith(const std::string& s, const char* suffix) {
    size_t len = std::strlen(suffix);
    return s.size() >= len && s.compare(s.size() - len, len, suffix) == 0;
}

std::string scalarJson(const XmlNode& node, const std::string& path) {
    std::string text = trimWs(node.text);

    if (path == "general.route_track_removed") {
        return isTrueText(text) ? "true" : "false";
    }
    if (endsWith(path, "fuel_extra.bucket[].required")) {
        return isTrueText(text) ? "true" : "false";
    }
    if (endsWith(path, "notam[].date_expire_is_estimated") ||
        endsWith(path, "notam[].notam_is_obstacle")) {
        return isTrueText(text) ? "true" : "false";
    }
    if (endsWith(path, "notam[].date_expire") && text.empty()) {
        return "false";
    }

    if (path == "params.time_generated") {
        return jsonQuote(formatIsoText(text));
    }
    if (path.rfind("times.", 0) == 0) {
        std::string field = path.substr(6);
        static const char* const kDurTimes[] = {
            "est_time_enroute", "sched_time_enroute", "sched_block", "est_block",
            "taxi_out", "taxi_in", "reserve_time", "endurance", "contfuel_time",
            "etopsfuel_time", "extrafuel_time"
        };
        static const char* const kIsoTimes[] = {
            "sched_out", "sched_off", "sched_on", "sched_in",
            "est_out", "est_off", "est_on", "est_in"
        };
        for (const char* f : kDurTimes) {
            if (field == f) return jsonQuote(formatDurationText(text, false));
        }
        for (const char* f : kIsoTimes) {
            if (field == f) return jsonQuote(formatIsoText(text));
        }
        if (field == "orig_timezone" || field == "dest_timezone") {
            return jsonQuote(formatTimezone(text));
        }
    }
    if ((path.rfind("navlog[].", 0) == 0 || path.rfind("alternate_navlog[][].", 0) == 0) &&
        (endsWith(path, ".time_leg") || endsWith(path, ".time_total"))) {
        return jsonQuote(formatDurationText(text, false));
    }
    if (path == "alternate[].ete") {
        return jsonQuote(formatDurationText(text, false));
    }
    if (path.rfind("impacts.", 0) == 0) {
        if (endsWith(path, ".time_enroute")) {
            return jsonQuote(formatDurationText(text, false));
        }
        if (endsWith(path, ".time_difference")) {
            return jsonQuote(formatDurationText(text, true));
        }
        if (endsWith(path, ".burn_difference")) {
            long long v = 0;
            if (parseInt64(text, v)) {
                std::string s = std::to_string(v);
                if (v > 0) s = "+" + s;
                return jsonQuote(s);
            }
        }
    }
    if (path.rfind("sigmets[].", 0) == 0) {
        std::string field = path.substr(10);
        if (field == "issued" || field == "start" || field == "end") {
            return jsonQuote(formatIsoText(text));
        }
    }
    if (path.rfind("database_updates.", 0) == 0 && !text.empty()) {
        return jsonQuote(formatIsoText(text));
    }
    return jsonQuote(text);
}

std::string emitObject(const XmlNode& node, const std::string& path);

std::string emitScalarOrObject(const XmlNode& node, const std::string& path) {
    if (!node.children.empty()) return emitObject(node, path);
    return scalarJson(node, path);
}

std::string joinStrings(const std::vector<std::string>& vals) {
    std::string out;
    for (size_t i = 0; i < vals.size(); ++i) {
        if (i) out += ',';
        out += vals[i];
    }
    return out;
}

std::vector<std::string> splitRemarkLines(const std::string& text) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = (nl == std::string::npos) ? text.substr(pos)
                                                     : text.substr(pos, nl - pos);
        line = trimWs(line);
        if (!line.empty()) out.push_back(line);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

std::string emitObject(const XmlNode& node, const std::string& path) {
    struct Group {
        std::string name;
        std::vector<const XmlNode*> items;
    };
    std::vector<Group> groups;
    for (const auto& child : node.children) {
        bool placed = false;
        for (auto& g : groups) {
            if (g.name == child.name) {
                g.items.push_back(&child);
                placed = true;
                break;
            }
        }
        if (!placed) groups.push_back(Group{child.name, {&child}});
    }

    std::string out = "{";
    bool firstField = true;
    for (const auto& g : groups) {
        const std::string& tag = g.name;
        const std::vector<const XmlNode*>& items = g.items;
        const std::string full = path.empty() ? tag : (path + "." + tag);
        std::string val;
        bool handled = true;

        if ((path == "origin" || path == "destination" || path == "alternate[]") &&
            (tag == "atis" || tag == "notam")) {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                if (it->children.empty() && trimWs(it->text).empty()) continue;
                if (!nodeHasValue(*it)) continue;
                vals.push_back(emitObject(*it, full + "[]"));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "general" && (tag == "dx_rmk" || tag == "sys_rmk")) {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                auto lines = splitRemarkLines(trimWs(it->text));
                for (const auto& ln : lines) vals.push_back(jsonQuote(ln));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (tag == "wind_data" &&
                   (path == "navlog[]" || path == "alternate_navlog[][]")) {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                for (const auto& lv : it->children) {
                    vals.push_back(emitObject(lv, full + "[]"));
                }
            }
            val = "[" + joinStrings(vals) + "]";
        } else if ((tag == "sid_star_altitude" || tag == "fir_crossing") &&
                   (path == "navlog[]" || path == "alternate_navlog[][]")) {
            if (items.size() == 1 && items[0]->children.empty()) {
                std::string t = trimWs(items[0]->text);
                val = t.empty() ? "[]" : jsonQuote(t);
            } else {
                std::vector<std::string> vals;
                for (const XmlNode* it : items) {
                    for (const auto& c : it->children) {
                        vals.push_back(emitScalarOrObject(c, full + "[]"));
                    }
                }
                val = "[" + joinStrings(vals) + "]";
            }
        } else if (path == "atc" && (tag == "fir_altn" || tag == "fir_etops" || tag == "fir_enroute")) {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                std::string t = trimWs(it->text);
                if (!t.empty()) vals.push_back(jsonQuote(t));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "weather" &&
                   (tag == "altn_metar" || tag == "altn_taf" ||
                    tag == "etops_metar" || tag == "etops_taf")) {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                std::string t = trimWs(it->text);
                if (!t.empty()) vals.push_back(jsonQuote(t));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "crew" && tag == "fa") {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) vals.push_back(scalarJson(*it, full + "[]"));
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "fuel_extra" && tag == "bucket") {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) vals.push_back(emitObject(*it, full + "[]"));
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "files" && tag == "file") {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                vals.push_back(it->children.empty() ? scalarJson(*it, full + "[]")
                                                    : emitObject(*it, full + "[]"));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "images" && tag == "map") {
            std::vector<std::string> vals;
            for (const XmlNode* it : items) {
                vals.push_back(it->children.empty() ? scalarJson(*it, full + "[]")
                                                    : emitObject(*it, full + "[]"));
            }
            val = "[" + joinStrings(vals) + "]";
        } else if (path == "tlr.takeoff" || path == "tlr.landing") {
            if (tag == "runway") {
                if (allEmptyNodes(items)) {
                    val = "[]";
                } else {
                    std::vector<std::string> vals;
                    for (const XmlNode* it : items) {
                        if (it->children.empty()) {
                            if (!trimWs(it->text).empty()) vals.push_back(scalarJson(*it, full + "[]"));
                        } else {
                            vals.push_back(emitObject(*it, full + "[]"));
                        }
                    }
                    val = "[" + joinStrings(vals) + "]";
                }
            } else if (tag == "conditions" || tag == "distance_dry" || tag == "distance_wet") {
                if (allEmptyNodes(items)) {
                    val = "{}";
                } else if (items.size() == 1) {
                    val = items[0]->children.empty() ? scalarJson(*items[0], full)
                                                     : emitObject(*items[0], full);
                } else {
                    std::vector<std::string> vals;
                    for (const XmlNode* it : items) {
                        vals.push_back(it->children.empty() ? scalarJson(*it, full + "[]")
                                                            : emitObject(*it, full + "[]"));
                    }
                    val = "[" + joinStrings(vals) + "]";
                }
            } else {
                handled = false;
            }
        } else if (path.rfind("tlr.", 0) == 0 &&
                   (tag == "limit_obstacle" || tag == "thrust_value" || tag == "thrust_value_id")) {
            if (allEmptyNodes(items)) {
                val = "[]";
            } else {
                std::vector<std::string> vals;
                for (const XmlNode* it : items) {
                    if (it->children.empty()) {
                        if (!trimWs(it->text).empty()) vals.push_back(scalarJson(*it, full + "[]"));
                    } else {
                        vals.push_back(emitObject(*it, full + "[]"));
                    }
                }
                val = "[" + joinStrings(vals) + "]";
            }
        } else if (path == "impacts" && allEmptyNodes(items)) {
            val = "[]";
        } else {
            handled = false;
        }

        if (!handled) {
            if (items.size() == 1) {
                const XmlNode* it = items[0];
                val = it->children.empty() ? scalarJson(*it, full)
                                           : emitObject(*it, full);
            } else {
                std::vector<std::string> vals;
                for (const XmlNode* it : items) {
                    vals.push_back(it->children.empty() ? scalarJson(*it, full + "[]")
                                                        : emitObject(*it, full + "[]"));
                }
                val = "[" + joinStrings(vals) + "]";
            }
        }

        if (!firstField) out += ',';
        firstField = false;
        out += jsonQuote(tag) + ":" + val;
    }
    out += "}";
    return out;
}

std::string emitTopLevel(const XmlNode& node) {
    const std::string& tag = node.name;
    if (tag == "alternate") {
        if (node.children.empty()) return "[]";
        return "[" + emitObject(node, "alternate[]") + "]";
    }
    if (tag == "alternate_navlog") {
        std::vector<std::string> fixes;
        for (const auto& c : node.children) {
            if (c.name == "fix") fixes.push_back(emitObject(c, "alternate_navlog[][]"));
        }
        if (fixes.empty()) return "[]";
        return "[[" + joinStrings(fixes) + "]]";
    }
    if (tag == "navlog") {
        std::vector<std::string> fixes;
        for (const auto& c : node.children) {
            if (c.name == "fix") fixes.push_back(emitObject(c, "navlog[]"));
        }
        return "[" + joinStrings(fixes) + "]";
    }
    if (tag == "notams") {
        std::vector<std::string> vals;
        for (const auto& c : node.children) {
            if (c.name == "notamdrec") vals.push_back(emitObject(c, "notams[]"));
        }
        return "[" + joinStrings(vals) + "]";
    }
    if (tag == "takeoff_altn" || tag == "enroute_altn" || tag == "enroute_station" ||
        tag == "etops" || tag == "tracks" || tag == "sigmets") {
        std::vector<std::string> vals;
        for (const auto& c : node.children) {
            vals.push_back(c.children.empty() ? scalarJson(c, tag + "[]")
                                              : emitObject(c, tag + "[]"));
        }
        return "[" + joinStrings(vals) + "]";
    }
    if (node.children.empty()) return scalarJson(node, tag);
    return emitObject(node, tag);
}

} // namespace

bool simbriefXmlToJson(const std::string& xml, std::string& jsonOut) {
    if (xml.empty()) return false;
    XmlNode root;
    XmlParser parser(xml);
    if (!parser.parse(root)) return false;
    if (root.name != "OFP") return false;

    std::string out = "{";
    bool first = true;
    for (const auto& child : root.children) {
        if (!first) out += ',';
        first = false;
        out += jsonQuote(child.name) + ":" + emitTopLevel(child);
    }
    out += "}";
    jsonOut = std::move(out);
    return true;
}

} // namespace flightmap
