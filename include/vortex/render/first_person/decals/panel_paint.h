#pragma once
#include "vortex/effects/panel_contacts.h"
#include "vortex/render/first_person/decals/perspective_paint.h"
namespace vortex::perspective {
// Local tile clipping for the same publication that received the contact.
inline PaintWindow panelWindow(const effects::Decal& tile, const world::Walker& walker,
                               const effects::PanelContacts& contacts) {
    if (tile.surface != effects::Surface::Wall) return {};
    auto bounds = [&](double x, double y, double w, double h) {
        return PaintWindow{.5 - x / tile.width, .5 - y / tile.height, .5 + (w - x) / tile.width,
                           .5 + (h - y) / tile.height};
    };
    if (tile.attached) {
        auto pose = walker.doors.pose(contacts.mechanism(tile.surfaceId));
        const auto index = tile.surfaceId % 8 / 4;
        if (index >= pose.count) return {0, 0, 0, 0};
        const effects::FaceWindow span(pose.parts[index], tile.surfaceId % 2);
        return bounds(tile.restPoint.x - span.left, tile.restPoint.z - span.bottom, span.width, span.height);
    }
    const auto& band = contacts.strips.at(tile.surfaceId);
    auto coordinate = [&](Point point) {
        return (tile.point.x - point.x) * -tile.normal.y + (tile.point.y - point.y) * tile.normal.x;
    };
    return bounds(std::max(coordinate(band.a), coordinate(band.b)), tile.point.z - band.lo,
                  std::hypot(band.b.x - band.a.x, band.b.y - band.a.y), band.hi - band.lo);
}

inline bool containsPaint(const effects::Decal& tile, Vector p, const world::Walker& walker,
                          const effects::PanelContacts* contacts = nullptr, double tolerance = .01) {
    if (tile.surface == effects::Surface::Wall) {
        if (!contacts) return true;
        const auto& s = contacts->strips.at(tile.surfaceId);
        auto q = closestSegmentPoint(s.a, s.b, p.xy());
        return p.z >= s.lo && p.z <= s.hi && std::hypot(p.x - q.x, p.y - q.y) < tolerance;
    }
    const auto room = walker.spaceAt(p.xy());
    return (!contacts || !room.solid) && (tile.normal.z > 0 ? room.floor : room.ceiling) == p.z;
}
}
