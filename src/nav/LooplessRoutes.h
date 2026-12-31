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

#include <algorithm>
#include <functional>
#include <queue>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace flightmap {

// Yen's loopless paths on a directed graph. Terminal procedures are separate
// arcs to/from two virtual vertices, even if they use the same airway fix.
class LooplessRoutes {
public:
    using Path = std::vector<int>;
    struct Arc { int from, to; double nm; int tag; };
    static constexpr int source = 0, sink = 1;

    explicit LooplessRoutes(size_t nodes) : nodes_(nodes + 2) {}

    void add(int from, int to, double nm, int tag) {
        const int i = static_cast<int>(arcs_.size());
        arcs_.push_back({from, to, nm, tag});
        nodes_[from].out.push_back(i);
        nodes_[to].in.push_back(i);
    }
    const Arc& arc(int i) const { return arcs_[i]; }

    // visit returns false once enough different tracks have been collected.
    template<class Visitor>
    void enumerate(double limit, int count, Visitor visit) {
        // One reverse Dijkstra supplies a consistent lower bound for all
        // spur searches, including when a prefix or an edge is excluded.
        using Entry = std::pair<double, int>;
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        nodes_[sink].remaining = 0;
        queue.emplace(0, sink);
        while (!queue.empty()) {
            auto [d, v] = queue.top();
            queue.pop();
            if (d > nodes_[v].remaining) continue;
            for (int i : nodes_[v].in) {
                const auto& a = arcs_[i];
                double cost = d + a.nm;
                if (cost > limit || cost >= nodes_[a.from].remaining) continue;
                nodes_[a.from].remaining = cost;
                queue.emplace(cost, a.from);
            }
        }
        if (nodes_[source].remaining > limit) return;

        std::vector<Path> accepted;
        std::set<std::pair<double, Path>> pending;
        std::vector<bool> banned(arcs_.size());
        int generation = 0;
        auto spur = [&](int start, double prefixCost, const Path& prefix) {
            ++generation;
            using Item = std::tuple<double, double, int>;
            std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
            nodes_[start].seen = generation;
            nodes_[start].cost = prefixCost;
            open.emplace(prefixCost + nodes_[start].remaining, prefixCost, start);
            while (!open.empty()) {
                const auto [estimate, d, v] = open.top();
                open.pop();
                if (estimate > limit) break;
                if (d > nodes_[v].cost) continue;
                if (v == sink) {
                    Path path = prefix;
                    for (int u = sink; u != start; u = arcs_[nodes_[u].prev].from)
                        path.push_back(nodes_[u].prev);
                    std::reverse(path.begin() + prefix.size(), path.end());
                    pending.emplace(d, std::move(path));
                    return;
                }
                for (int i : nodes_[v].out) {
                    const auto& a = arcs_[i];
                    auto& next = nodes_[a.to];
                    const double cost = d + a.nm;
                    if (banned[i] || next.blocked || cost + next.remaining > limit ||
                        (next.seen == generation && cost >= next.cost)) continue;
                    next.seen = generation;
                    next.cost = cost;
                    next.prev = i;
                    open.emplace(cost + next.remaining, cost, a.to);
                }
            }
        };
        spur(source, 0, {});
        while (!pending.empty() && static_cast<int>(accepted.size()) < count) {
            accepted.push_back(pending.begin()->second);
            pending.erase(pending.begin());
            const auto& path = accepted.back();
            if (!visit(path, static_cast<int>(accepted.size())) || static_cast<int>(accepted.size()) == count) break;
            // Before this path's first new edge, the excluded edges have
            // not changed. Those spurs are already represented in pending.
            size_t shared = 0;
            for (size_t n = 0; n + 1 < accepted.size(); ++n) {
                const auto& prior = accepted[n];
                size_t k = 0;
                while (k < path.size() && k < prior.size() && path[k] == prior[k]) ++k;
                shared = std::max(shared, k);
            }
            Path prefix;
            double cost = 0;
            for (int i : path) {
                const auto& a = arcs_[i];
                if (prefix.size() >= shared && nodes_[a.from].out.size() > 1) {
                    std::vector<int> removed;
                    for (const auto& prior : accepted) {
                        if (prior.size() <= prefix.size() ||
                            !std::equal(prefix.begin(), prefix.end(), prior.begin())) continue;
                        int edge = prior[prefix.size()];
                        banned[edge] = true;
                        removed.push_back(edge);
                    }
                    spur(a.from, cost, prefix);
                    for (int edge : removed) banned[edge] = false;
                }
                nodes_[a.from].blocked = true;
                prefix.push_back(i);
                cost += a.nm;
            }
            for (int i : path) nodes_[arcs_[i].from].blocked = false;
        }
    }

private:
    struct Node {
        std::vector<int> in, out;
        double remaining = 1e30, cost = 0;
        int seen = 0, prev = -1;
        bool blocked = false;
    };
    std::vector<Node> nodes_;
    std::vector<Arc> arcs_;
};

} // namespace flightmap
