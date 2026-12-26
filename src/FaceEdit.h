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
Mesh meshOf(const manifold::Manifold& solid, const std::vector<int>& face);

// What to do to a solid: material to add and to cut away. Either can be empty.
struct Change {
    manifold::Manifold add, cut;
    manifold::Manifold on(const manifold::Manifold& part) const;
};

// Move the triangles of these faces out along their normals (distance < 0: in).
Change offset(const Mesh& m, const std::vector<char>& picked, double distance, std::string& error);
// A plate on these faces, this thick, with sides square to them (thickness < 0: on the inside).
manifold::Manifold thicken(const Mesh& m, const std::vector<char>& picked, double thickness, std::string& error);
// Lean the faces over by `degrees`, turning them where they cross the plane through `at` square to `pull`.
// More than 0: narrower and narrower along `pull`.
Change draft(const Mesh& m, const std::vector<char>& picked, manifold::vec3 at, manifold::vec3 pull, double degrees, std::string& error);
// Bring the faces to the plane dot(n, p) = d: what sticks out of it is cut off, what is short of it is filled up. The faces
// beside them are carried on until they meet it.
Change replace(const Mesh& m, const std::vector<char>& picked, manifold::vec3 n, double d, std::string& error);
// The layer over these faces between two distances from them (less than 0: inside the part), with sides square to them.
manifold::Manifold skin(const Mesh& m, const std::vector<char>& picked, double from, double to, std::string& error);
// Take the faces away and close the part again by carrying on the faces around them.
Change remove(const manifold::Manifold& part, const Mesh& m, std::vector<char> picked, std::string& error);

}  // namespace faces
