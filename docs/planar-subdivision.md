# Planar segment subdivision

Include [planar_subdivision.h](../include/vortex/core/geometry/planar_subdivision.h) and link
only `Vortex::Core` (C++17). This operation nodes a finite drawing in world XY.
It reports incidence and provenance, without choosing attributes or extracting faces.

```cpp
#include <vortex/core/geometry/planar_subdivision.h>

int main() {
    vortex::PlanarSubdivision result;
    vortex::SubdivisionIssue issue;
    if (!vortex::buildPlanarSubdivision({{0,0},{10,10},{0,10},{10,0}},
                                        {{0,1},{2,3}}, result, &issue)) return 1;
    const auto first = result.fragments.at(0).at(0);
    const auto& piece = result.edges.at(first.edge);
    const auto& node = result.vertices.at(first.reversed ? piece.a : piece.b);
    return node.x == 5 && node.y == 5 && piece.sources.at(0) == 0 ? 0 : 2;
}
```

## Input and ownership

Input points and indexed segments are borrowed unchanged until return. All indices
start at zero. Empty and disconnected drawings are valid. All supplied points
participate, including isolated points. A point on a segment splits it.
A segment needs two distinct finite endpoint positions. The optional contacts argument
supplies explicit point-on-segment requests. The location is a query in world units.
Core projects it onto the closed source, clamping to the nearer endpoint outside
the parameter range. The result gives the node index per request. To attach a new
segment, use that index with the normalized vertices and edges in a second call.
The query itself adds no free vertex and moves no existing endpoint.

The result owns all storage. Vertices are ordered by increasing (x,y), with equal
coordinates shared and signed zeros equivalent. `inputVertices[i]` maps each
original point to its vertex. Vertices absent from this mapping are constructed.
`contactVertices` maps requests in order. Each edge occurs once, points from lower
to higher vertex index and is sorted by (a,b). Its `sources` list contains all
contributing input segment indices in increasing order. `fragments[i]` lists edge
indices along input segment i from start to finish. A reversed use travels b to a.
For the reverse lookup the direction also follows from comparing the two source
endpoint indices after mapping to the result. Reordering or reversing segments
leaves the geometry unchanged and remaps provenance accordingly. Reusing the result
as input preserves geometry, with provenance now relative to the new input.

Build in separate storage and replace the output only on success. A failure returns
false and preserves the previous result. A supplied issue is cleared on success.
It reports the reason and available input segment, second segment, point or request
indices. Indices are local to one invocation. Keep readers out during publication
or destruction. Independent calls have no shared scratch storage. Concurrent readers
may share immutable results. Do not alias inputs with mutable outputs.

## Numeric contract

Use IEEE binary64, round to nearest with ties to even, gradual underflow and no
fast math. As in [contour.h](../include/vortex/core/geometry/contour.h), each
input component must be zero or have magnitude in [2^-240, 2^240]. The same
bounds apply to exact nonzero constructed components. This restriction leaves room
for the exact orientation filter. No snapping radius or grid is applied.

Classify segment pairs with bounding boxes and robust orientation. Accumulate all
endpoint, T, collinear overlap and proper crossing events before forming fragments.
Construct proper crossings and explicit projections as ratios of exact integers
in units of 2^-292. This common unit represents every input exactly. Round once to
binary64 per component, checking exact remainders. Identical rounded keys require
exact rational equality. Distinct events that would merge fail. Existing endpoints
retain their original coordinates. Rounding is monotone along each axis, so sorting
along the source direction with the other axis breaking ties preserves exact order.

A rounded cut may be slightly off its mathematical line. The shared point defines
the new incident pieces. Certify the embedding by moving all X coordinates to their
rounded values, then all Y coordinates. Within each phase every orientation is
affine in time. A nonincident point can meet an atomic edge only if its rounded
position lies inside the edge's closed rounded bounds, by monotonicity. For those
candidates require the same strict side before, between and after the two moves.
This excludes new contacts and crossings, including a change in cyclic order at a
node. Distinct endpoints cannot coalesce during either move. Reject an uncertifiable
embedding rather than moving endpoints or dropping events.

## Failure and cost

`nonFinite`, `numericRange`, `invalidEndpoint`, `degenerate` and `invalidContact`
describe bad inputs. `unrepresentable` describes a constructed coordinate outside
the supported range, `collapsed` distinct events at one output point and
`inconsistent` a failed incidence certificate. `capacity` reports a container
length or allocation failure, or exceeding the optional `maxFragments` budget.
This last argument bounds the sum of fragment counts over all sources,
including repeated uses of shared edges. It defaults to the size_t maximum. The caller must
budget for quadratic output before processing untrusted large inputs.

Pair classification is quadratic in the segment count. Point and request incidence
checks may scan all sources. Ordered event and edge tables and per-source sorting
add logarithmic factors. Certification scans candidate vertices in each atomic
edge's X range and can be quadratic in output size. Storage tracks input, unique
events, fragments and provenance. No device, persistent spatial index or worker
pool is required. See [integration tests](../tests/vortex/subdivision.cpp).

## Elementary faces

Include `<vortex/core/geometry/planar_faces.h>` from the same Core component.
Pass the unchanged result of a successful subdivision. For example, this
standalone C++17 client creates two bounded faces and one unbounded face.

```cpp
#include <vortex/core/geometry/planar_faces.h>

int main() {
    vortex::PlanarSubdivision graph;
    vortex::PlanarFaces result;
    vortex::PlanarFaceIssue issue;
    if (!vortex::buildPlanarSubdivision({{0,0},{4,0},{4,4},{0,4}},
                                         {{0,1},{1,2},{2,3},{3,0},{0,2}}, graph)) return 1;
    if (!vortex::extractPlanarFaces(graph, result, &issue)) return 2;
    const auto diagonal = graph.fragments.at(4).front();
    const auto sides = result.sides.at(diagonal.edge);
    return result.faces.size() == 3 && sides.left && sides.right && sides.left != sides.right ? 0 : 3;
}
```

### Ownership and incidence

`faces[PlanarFaces::exterior]` is always present on success, even for empty
input. Its index is zero and its outer ring is empty. The other
`faces.size() - 1` entries are bounded. Each has a simple counterclockwise
`outer` ring in world XY. Every face can have clockwise `inner` rings.
These bound the immediate excluded areas, including islands in the exterior.
An island can itself contain several faces. A nested square of side 4 inside
a square of side 10 yields areas 84 and 16. The surrounding face excludes the
inner square. Rings may meet at articulation vertices.

Each ring is an implicitly closed list of directed `PlanarFragment` uses.
Look up the original edge and its sources in the corresponding subdivision.
`sides[e].left` and `.right` give constant-time face indices for edge e
from a to b. Swap them for a reversed use. Every boundary keeps its face on
the left. A bridge has equal sides and remains in the subdivision and side
table, outside the area rings. An isolated vertex produces no edge or ring.

The extraction borrows its input until return. The output owns its lists and
contains only local indices. Retain the matching subdivision to resolve them.
Do not reuse indices across edits. Calls can share immutable inputs with separate
outputs and issues. Synchronize replacement and destruction with readers.

### Traversal, validity and cost

The input must be the certified drawing with atomic edges, canonical vertex and
edge order and complete source maps described above. Extraction checks ranges,
ordering, nonempty edges, fragment continuity and matching provenance. It trusts
the geometric certificate from subdivision. It does not check all pairs for
unnoded crossings in a hand-built or mutated graph. Normalize raw segments first.

Each edge supplies two temporary uses. Sort outgoing rays counterclockwise from
positive X by half-plane and robust orientation. Take the clockwise predecessor
of the return ray to follow the left face. Process seeds by increasing edge
index, forward before reverse. Split repeated vertices with an iterative stack,
omitting twin returns from rings. Rotate each ring to its least vertex. Its turn
there determines winding without summing areas. Number bounded faces in discovery
order and append inner rings in discovery order. The same canonical drawing
gives the same order regardless of source directions or permutations.

A walk without a positive ring borders the local exterior of a connected
component. Its least vertex is strictly outside or on the boundary of all
positive rings in that component. Use `classifyContour` against other candidates
and choose the innermost containing ring, or face zero if none contains it.
Containing rings are nested. The more deeply nested one has the greater
lexicographic minimum, or the more counterclockwise departing ray at a common
minimum. No centroid, offset or reconstruction of unrounded intersections is used.

The optional fourth argument `maxUses` bounds twice the edge count before
allocation. The default is the size_t maximum. The operation returns false and
preserves the prior output on invalid references, inconsistent subdivision,
numeric range errors, ambiguous rays, broken walks, invalid rings or incidence,
capacity or allocation failure. An optional `PlanarFaceIssue` receives the reason
and available edge or vertex index and clears on success.

For V vertices, E edges and P provenance and input map entries, validation and
incidence take O(V + E + P). Sorting costs O(sum of degree times log degree).
Traversal and bridge identification are linear. For C connected components
with edges, containment costs up to O(C E), with no pairwise intersection
construction. Auxiliary space and result size are O(V + E).

### Correspondence for a pure refinement

`planarFaceParents(coarse, fine, chains, parents, issue)` maps each fine face,
including zero, to its coarse owner. Supply extracted faces for a genuine
subdivision of the previous drawing. Chain i lists the nonempty, ordered fine
pieces of coarse edge i in its canonical direction. A fine edge can be inherited
only once. To use `fineGraph.fragments` directly, pass the coarse canonical
edges as the first sources when building the refined drawing, followed by
new segments. Extra chains are ignored. For a pure deletion supply the
remaining drawing as coarse and the old drawing as fine. The resulting
many-to-one mapping then describes mergers and openings to the exterior.

Core joins adjacent fine faces across all new edges and labels these groups
from the exterior and inherited sides. Thus a new ring entirely inside a
face maps to that face even without a shared boundary. The call checks indices,
duplicate pieces and conflicting or missing labels. The actual correspondence
and unchanged embedding of inherited edges are preconditions. This query cannot
establish correspondence for arbitrary motions or simultaneous splits and
mergers. It uses linear auxiliary space, path compression and the same ownership,
transaction and threading rules as extraction. See [face tests](../tests/vortex/planar_faces.cpp).
