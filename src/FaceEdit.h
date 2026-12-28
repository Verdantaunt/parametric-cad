#pragma once
// Changing faces of a finished solid: moving them, leaning them over, and taking them away.
//
// The solids are triangle meshes, so there are no surfaces to edit directly. Instead each tool works out the layer
// of material between the faces as they are and as they should be, and adds or cuts that layer. What is around the
// faces decides how the layer ends: its corners slide along the planes of the faces beside them.

#include <manifold/manifold.h>

#include <array>
#include <string>
#include <vector>

namespace faces {

// A solid with its triangles sorted into faces (refs::Tracker::wholeFaces says which triangle is on which face).
struct Mesh {
    std::vector<manifold::vec3>     verts;
    std::vector<std::array<int, 3>> tris;
    std::vector<manifold::vec3>     normals;  // one for each triangle, 0 for a sliver without area
    std::vector<double>             areas;
    std::vector<int>                face;
    std::vector<std::array<int, 3>> beside;   // the triangle across each side (corner k to k + 1), -1 = none
};
// Edges with the part on one side of them and nothing on the other: where a film as thin as nothing ends.
int films(const manifold::Manifold& solid);
Mesh meshOf(const manifold::Manifold& solid, const std::vector<int>& face);

// What to do to a solid: material to add and to cut away. Either can be empty.
struct Change {
    manifold::Manifold add, cut;
    manifold::Manifold on(const manifold::Manifold& part) const;
};

// Move the triangles of these faces out along their normals (distance < 0: in).
// fit.hair: how far it goes past the faces beside it, so that rounded numbers don't leave a film there.
constexpr double kHair = 2e-4;
// How the layer is fitted to the part. Which way leaves no film differs from part to part, so a step can try one after another.
struct Fit {
    double hair = kHair;
    bool   apart = false;  // when it has to be put together from pieces: one for every triangle, not only for those that turn over
    bool   sink = false;   // what is added starts a hair below the face instead of exactly on it
    Fit(double h, bool a = false, bool s = false) : hair(h), apart(a), sink(s) {}
};
Change offset(const Mesh& m, const std::vector<char>& picked, double distance, Fit fit, std::string& error);
// The same for flat faces that run into roundings: those come along, so a rounded box is still a rounded box when its top is
// pulled up. So do the bevels beside them (`bevel`: the triangles of those). False when there are none beside them, or when
// it can't be done that way; then `offset` is right.
bool carry(const Mesh& m, const std::vector<char>& picked, const std::vector<char>& bevel, double distance, Fit fit, Change& out);
// Pushing a flat face in where the part ends at that face: one straight cut across. Exact, and no crumbs at the walls beside it.
// False when it isn't that simple: `carry` or `offset` then.
bool slice(const manifold::Manifold& part, const Mesh& m, const std::vector<char>& picked, double distance, Change& out);
// Would the picked flat faces end up exactly at the other side of a wall when they go in this far? A film as thin as nothing is
// left there then, so it should go a little further.
bool through(const Mesh& m, const std::vector<char>& picked, double distance);
// Are the picked triangles one flat face with everything around it square to it?
bool upright(const Mesh& m, const std::vector<char>& picked);
// A plate on these faces, this thick, with sides square to them (thickness < 0: on the inside).
manifold::Manifold thicken(const Mesh& m, const std::vector<char>& picked, double thickness, std::string& error);
// Lean the faces over by `degrees`, turning them where they cross the plane through `at` square to `pull`.
// More than 0: narrower and narrower along `pull`.
Change draft(const Mesh& m, const std::vector<char>& picked, manifold::vec3 at, manifold::vec3 pull, double degrees, double hair, std::string& error);
// Bring the faces to the plane dot(n, p) = d: what sticks out of it is cut off, what is short of it is filled up. The faces
// beside them are carried on until they meet it.
Change replace(const Mesh& m, const std::vector<char>& picked, manifold::vec3 n, double d, double hair, std::string& error);
// The layer over these faces between two distances from them (less than 0: inside the part), with sides square to them.
manifold::Manifold skin(const Mesh& m, const std::vector<char>& picked, double from, double to, std::string& error);
// Take the faces away and close the part again by carrying on the faces around them.
Change remove(const manifold::Manifold& part, const Mesh& m, std::vector<char> picked, std::string& error);

}  // namespace faces
