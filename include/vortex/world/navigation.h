#pragma once
#include <cstddef>
#include <optional>
#include <cmath>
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
// Follow crossings of one directed displacement through connected regions.
// Equal fractions select the last enumerated edge. A strict lower bound
// prevents revisiting coincident crossings, including the entry edge. Enumerate a stable finite set for the segment.
template<class Enumerate,class Blocked>
bool blockedAlongSegment(std::size_t count,std::size_t node,double after,Enumerate enumerate,Blocked blocked) {
    while (node<count) {
        double nearest=1;
        std::size_t destination=count, firstEdge=0;
        enumerate(node,[&](std::size_t edge,std::size_t next,double fraction) {
            if (next<count && fraction>after && fraction<=nearest) {
                nearest=fraction;
                destination=next;
                firstEdge=edge;
            }
        });
        if (destination==count) return false;
        if (blocked(node,firstEdge)) return true;
        node=destination;
        after=nearest;
    }
    return false;
}
// Native adjacency tables with a separate crossing query per link. The
// executor owns enumeration order, ties and the advancing segment cursor.
struct Crossing { std::size_t next; double fraction; };
template<class Count,class Query,class Blocked>
bool blockedAlongSegment(std::size_t regions,std::size_t from,double after,Count count,Query query,Blocked blocked) {
    return blockedAlongSegment(regions,from,after,[&](std::size_t node,auto visit) {
        const auto n=count(node);
        for (std::size_t edge=0;edge<n;++edge)
            if (const auto link=query(node,edge)) visit(edge,link->next,link->fraction);
    },blocked);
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
template<class Point> struct PositionedLink { std::size_t next; Point entry,exit; };
template<class Point> struct Waypoint {
    std::size_t region;
    std::optional<Point> point; // Empty after following all near portals.
};

// Walk the least-cost route until the next far portal or the target region.
// The caller provides adjacency data, a decoder and the policy that accepts
// a nearby portal. Keep the original start for all distance tests. An invalid
// near transition or missing route returns no result. A cycle returns the
// last region after count steps so the host can select its fallback.
template<class Point,class Links,class Decode,class Cost,class Accept>
std::optional<Waypoint<Point>> nextWaypoint(std::size_t count,std::size_t from,std::size_t target,
        Point start,double nearDistance,Links links,Decode decode,Cost cost,Accept accept) {
    if (from>=count || target>=count) return {};
    std::vector<bool> visited(count);
    const auto enumerate=[&](std::size_t node,const auto& visit) {
        const auto& edges=links(node);
        for (std::size_t i=0;i<edges.size();++i) {
            const auto link=decode(edges[i]);
            visit(i,link.next,link.entry,link.exit);
        }
    };
    for (std::size_t hop=0;from!=target && hop<count;++hop) {
        const auto choice=firstLink(from,target,start,visited,enumerate,cost);
        if (!std::isfinite(choice.cost)) return {};
        const auto link=decode(links(from)[choice.link]);
        if (cost(start,link.entry)>=nearDistance) return Waypoint<Point>{from,link.entry};
        if (!accept(link)) return {};
        from=link.next;
    }
    return Waypoint<Point>{from,{}};
}

// A count and two synchronous accessors. links(node) returns the ordered
// adjacency list. decode(edge) returns a PositionedLink in world coordinates.
template<class Links,class Decode>
struct PositionedGraph {
    std::size_t count;
    Links links;
    Decode decode;
};
template<class Links,class Decode>
PositionedGraph(std::size_t,Links,Decode)->PositionedGraph<Links,Decode>;

enum class UnlocatedPortal { reject, direct };

// Route across sectors, then polygons inside the reached sector. Location
// has sector and polygon indices. locate(point, preferred sector) returns
// an optional Location. local(sector) supplies that sector's PositionedGraph.
// Near crossings must resolve in the destination. A far portal outside the
// current polygons may be used directly if the caller selects that policy.
// Missing routes return empty. All data is borrowed, stable through return.
// See tests/vortex/actor_system.cpp for boundary and missing-route cases.
template<class Location,class Point,class Graph,class Local,class Locate,class Cost>
std::optional<Point> hierarchicalWaypoint(Location from,Point start,Location target,Point goal,
        double nearDistance,const Graph& regions,Local local,Locate locate,Cost cost,
        UnlocatedPortal outside=UnlocatedPortal::reject) {
    const auto region=nextWaypoint(regions.count,from.sector,target.sector,start,nearDistance,
        regions.links,regions.decode,cost,[&](const auto& link) {
            const auto next=locate(link.exit,link.next);
            if (!next || next->sector!=link.next) return false;
            from=*next;
            return true;
        });
    if (!region) return {};
    if (region->point) {
        goal=*region->point;
        const auto entrance=locate(goal,from.sector);
        if (!entrance || entrance->sector!=from.sector) {
            if (outside==UnlocatedPortal::direct) return goal;
            return {};
        }
        target=*entrance;
    }
    if (from.sector!=target.sector) return {};
    if (from.polygon==target.polygon) return goal;
    const auto polygons=local(from.sector);
    const auto waypoint=nextWaypoint(polygons.count,from.polygon,target.polygon,start,nearDistance,
        polygons.links,polygons.decode,cost,[](const auto&){return true;});
    if (!waypoint) return {};
    return waypoint->point.value_or(goal);
}
}
