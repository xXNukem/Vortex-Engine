#pragma once
#include <cstddef>
#include <functional>
#include <limits>
#include <vector>

namespace vortex::navigation {
// Return all reachable nodes, visiting each node once. The host enumerates
// traversable neighbours in its chosen order.
template<class Enumerate>
std::vector<bool> reachable(std::size_t count,std::size_t start,Enumerate enumerate) {
    std::vector<bool> seen(count,false);
    if (start>=count) return seen;
    std::vector<std::size_t> pending{start};
    seen[start]=true;
    while (!pending.empty()) {
        const auto node=pending.back();
        pending.pop_back();
        enumerate(node,[&](std::size_t next) {
            if (next<count && !seen[next]) { seen[next]=true; pending.push_back(next); }
        });
    }
    return seen;
}
struct RouteChoice {
    std::size_t link=0;
    double cost=std::numeric_limits<double>::infinity();
};
// Enumerate accessible links in traversal order, calling visit(index,next,entry,exit).
// Cost is evaluated from the arrival position of this branch. Scratch contains
// one initially false flag per node. Equal costs retain enumeration order by default.
template<class Point,class Enumerate,class Cost,class Prefer=std::less<double>>
RouteChoice firstLink(std::size_t from,std::size_t target,Point start,std::vector<bool>& visited,
                      const Enumerate& enumerate,const Cost& distance,const Prefer& prefer={}) {
    RouteChoice best;
    if(from>=visited.size() || visited[from]) return best;
    struct VisitGuard {
        std::vector<bool>& flags;
        std::size_t node;
        ~VisitGuard() { flags[node]=false; }
    } guard{visited,from};
    visited[from]=true;
    enumerate(from,[&](std::size_t index,std::size_t next,Point entry,Point exit) {
        if(next>=visited.size() || visited[next]) return;
        const double tail=next==target ? 0 : firstLink(next,target,exit,visited,enumerate,distance,prefer).cost;
        const double cost=distance(start,entry)+tail;
        if(prefer(cost,best.cost)) best={index,cost};
    });
    return best;
}
}
