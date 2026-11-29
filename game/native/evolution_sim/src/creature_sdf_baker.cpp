#include "evolution/godot_extension/creature_sdf_baker.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <limits>
#include <unordered_map>
#include <vector>

namespace evolution::godot_extension {
namespace {
using godot::Vector3;
struct Primitive {
  Vector3 a, b, ra, rb;
  int bone{0}, layer{0};
  float head{0}, blend{0.04F};
};
struct Anatomy {
  std::vector<Primitive> parts;
  std::array<Vector3, 19> bones{};
  std::array<Vector3, 8> feet{};
  Vector3 head;
  int legs;
  void ell(Vector3 c, Vector3 r, int bone = 0, int layer = 0,
           float head_weight = 0, float blend = 0.04F) {
    parts.push_back({c, c, r, r, bone, layer, head_weight, blend});
  }
  void tube(Vector3 a, Vector3 b, Vector3 ra, Vector3 rb, int bone = 0,
            int layer = 0, float head_weight = 0, float blend = 0.04F) {
    parts.push_back({a, b, ra, rb, bone, layer, head_weight, blend});
  }
};
float smooth_min(float a, float b, float k) {
  const float h = std::max(k - std::abs(a - b), 0.0F) / k;
  return std::min(a, b) - h * h * k * 0.25F;
}
float distance(const Primitive &p, Vector3 x) {
  const auto ab = p.b - p.a;
  const float t =
      ab.length_squared() > 1e-10F
          ? std::clamp(float((x - p.a).dot(ab) / ab.length_squared()), 0.0F,
                       1.0F)
          : 0.0F;
  const auto r = p.ra.lerp(p.rb, t);
  const auto q = x - p.a - ab * t;
  const float k0 = (q / r).length();
  const float k1 = (q / (r * r)).length();
  return k1 > 1e-8F ? k0 * (k0 - 1.0F) / k1 : -std::min({r.x, r.y, r.z});
}
float field(const Anatomy &a, Vector3 p, unsigned mask = 31) {
  float d = 10.0F;
  for (const auto &s : a.parts)
    if (mask & (1U << s.layer))
      d = smooth_min(d, distance(s, p), s.blend);
  return std::max(
      d,
      float(-p.y)); // Flat, closed foot pads at the authoritative foot plane.
}
Vector3 gradient(const Anatomy &a, Vector3 p, unsigned mask = 31) {
  constexpr float e = 0.0007F;
  Vector3 n(field(a, p + Vector3(e, 0, 0), mask) -
                field(a, p - Vector3(e, 0, 0), mask),
            field(a, p + Vector3(0, e, 0), mask) -
                field(a, p - Vector3(0, e, 0), mask),
            field(a, p + Vector3(0, 0, e), mask) -
                field(a, p - Vector3(0, 0, e), mask));
  return n.length_squared() > 1e-12F ? n.normalized() : Vector3(0, 1, 0);
}
Vector3 project(const Anatomy &a, Vector3 p, unsigned mask) {
  for (int i = 0; i < 6; ++i)
    p -= gradient(a, p, mask) * field(a, p, mask);
  p.y = std::max(p.y, real_t(0));
  return p;
}
Anatomy anatomy(int type) {
  static constexpr int legs[] = {6, 8, 2, 2, 4, 6};
  static constexpr float reach[] = {.30F, .30F, .55F, .40F, .40F, .40F};
  Anatomy a;
  a.legs = legs[type];
  const int pairs = a.legs / 2;
  if (type < 2) {
    a.ell({-.03F, .40F, 0},
          {type == 0 ? .35F : .40F, .23F, type == 0 ? .32F : .39F}, 0, 0, 0,
          .06F);
    a.ell({-.12F, .48F, 0}, {.29F, .18F, .29F}, 0, 0, 0, .07F);
    a.head = {.31F, .35F, 0};
    a.tube({.18F, .38F, 0}, a.head, {.12F, .10F, .16F}, {.09F, .07F, .10F}, 1,
           0, .3F, .06F);
  } else if (type == 2) {
    a.ell({-.06F, .61F, 0}, {.39F, .085F, .37F}, 0, 0, 0, .06F);
    a.ell({-.15F, .65F, 0}, {.28F, .075F, .34F}, 0, 0, 0, .06F);
    a.ell({0, .55F, 0}, {.20F, .07F, .30F});
    a.tube({.14F, .66F, 0}, {.30F, .73F, 0}, {.055F, .05F, .055F},
           {.045F, .045F, .045F}, 1);
    a.tube({.30F, .73F, 0}, {-.23F, .81F, 0}, {.045F, .045F, .045F},
           {.038F, .038F, .04F}, 1);
    a.head = {-.10F, .90F, 0};
    a.tube({-.23F, .81F, 0}, a.head, {.038F, .04F, .04F}, {.05F, .04F, .05F}, 1,
           0, .3F);
    a.tube({-.24F, .62F, 0}, {-.41F, .66F, 0}, {.10F, .045F, .16F},
           {.025F, .015F, .13F}, 2, 0, 0, .035F);
  } else if (type == 3) {
    a.ell({-.19F, .56F, 0}, {.27F, .15F, .39F}, 0, 0, 0, .07F);
    a.ell({-.03F, .43F, 0}, {.25F, .115F, .39F}, 0, 0, 0, .06F);
    a.head = {-.12F, .70F, 0};
    a.tube({-.17F, .63F, 0}, a.head, {.055F, .05F, .065F},
           {.035F, .035F, .045F}, 1, 0, .3F, .05F);
    for (float side : {-1.0F, 1.0F})
      a.tube({0, .60F, side * .31F}, {.11F, .53F, side * .35F},
             {.045F, .045F, .045F}, {.028F, .03F, .03F}, 0);
    a.tube({-.17F, .44F, 0}, {-.35F, .25F, 0}, {.17F, .11F, .16F},
           {.095F, .075F, .09F}, 2, 0, 0, .06F);
    a.tube({-.35F, .25F, 0}, {-.39F, .055F, 0}, {.095F, .075F, .09F},
           {.035F, .035F, .04F}, 2, 0, 0, .04F);
  } else {
    const float y = type == 4 ? .55F : .48F;
    a.ell({-.03F, y, 0}, {.35F, type == 4 ? .21F : .14F, .30F}, 0, 0, 0, .07F);
    a.ell({.15F, y + .09F, 0}, {.22F, type == 4 ? .17F : .12F, .28F}, 0, 0, 0,
          .07F);
    a.ell({-.26F, y - .01F, 0}, {.16F, .14F, .27F}, 0, 0, 0, .07F);
    a.head = {.32F, type == 4 ? .73F : .57F, 0};
    a.tube({.20F, y + .02F, 0}, a.head, {.12F, .13F, .14F}, {.08F, .08F, .09F},
           1, 0, .25F, .07F);
    if (type == 5)
      a.tube({-.28F, .47F, 0}, {-.43F, .40F, 0}, {.10F, .09F, .13F},
             {.025F, .025F, .04F}, 2);
  }
  a.bones[1] = a.head;
  a.bones[2] = {-.22F, .44F, 0};
  const Vector3 head_radius(type == 2 ? .08F : .095F, type == 2 ? .065F : .085F,
                            .09F);
  a.ell(a.head, head_radius, 1, 0, 1, .04F);
  if (type == 2) {
    a.tube(a.head + Vector3(.045F, -.005F, 0),
           a.head + Vector3(.55F, -.015F, 0), {.045F, .028F, .045F},
           {.014F, .014F, .014F}, 1, 3, 1, .025F);
    a.tube(a.head + Vector3(.045F, .005F, 0), a.head + Vector3(.50F, .005F, 0),
           {.04F, .03F, .04F}, {.012F, .018F, .018F}, 1, 4, 1, .025F);
    a.tube(a.head + Vector3(.50F, .005F, 0), a.head + Vector3(.53F, -.04F, 0),
           {.012F, .018F, .018F}, {.008F, .008F, .012F}, 1, 4, 1, .02F);
  } else {
    a.ell(a.head + Vector3(.10F, -.025F, 0), {.045F, .04F, .065F}, 1, 3, 1,
          .03F);
    for (float side : {-1.0F, 1.0F})
      a.ell(a.head + Vector3(.11F, -.045F, side * .04F), {.055F, .04F, .03F}, 1,
            4, 1, .025F);
  }
  for (int pair = 0; pair < pairs; ++pair) {
    const float x = pairs == 1 ? 0.0F : .30F - .60F * pair / float(pairs - 1);
    for (int side = 0; side < 2; ++side) {
      const float z = side == 0 ? -1.0F : 1.0F;
      const int leg = pair * 2 + side, upper = 3 + leg * 2, lower = upper + 1;
      const Vector3 root(x, reach[type], z * .25F);
      const Vector3 knee(x + (type < 2 ? .025F : -.08F),
                         type < 2 ? .40F : reach[type] * .48F,
                         z * (type < 2 ? .42F : .28F));
      const Vector3 foot(x + .045F, .028F, z * (type < 2 ? .43F : .30F));
      if (type < 2)
        a.ell(root + Vector3(-.02F, .03F, -z * .04F), {.10F, .09F, .11F}, 0, 0,
              0, .06F);
      a.bones[upper] = root;
      a.bones[lower] = knee;
      a.feet[leg] = foot;
      const float r = type == 2 ? .040F : (type == 3 ? .075F : .048F);
      a.tube(root, knee, {r, r, r}, {r * .65F, r * .65F, r * .65F}, upper, 0, 0,
             .04F);
      a.tube(knee, foot, {r * .65F, r * .65F, r * .65F},
             {r * .55F, r * .55F, r * .55F}, lower, 0, 0, .03F);
      a.ell(foot, {type == 2 ? .055F : .065F, .037F, .038F}, lower, 0, 0, .03F);
      if (type >= 4)
        a.ell({x, reach[type] + .075F, z * .22F}, {.115F, .13F, .14F}, 0, 0, 0,
              .065F);
    }
    const float ridge_x = type == 3 ? -.19F : x;
    const auto torso_distance = [&](float y) {
      float d = 10.0F;
      for (const auto &part : a.parts)
        if (part.bone == 0 && part.layer == 0)
          d = smooth_min(d, distance(part, {ridge_x, y, 0}), part.blend);
      return d;
    };
    float low = 0;
    for (int sample = 1; sample <= 128; ++sample) {
      const float y = float(sample) / 128.0F;
      if (torso_distance(y) <= 0)
        low = y;
    }
    float high = low + 1.0F / 128.0F;
    for (int iteration = 0; iteration < 8; ++iteration) {
      const float middle = (low + high) * .5F;
      if (torso_distance(middle) < 0)
        low = middle;
      else
        high = middle;
    }
    const float dorsal = (low + high) * .5F;
    for (float z : {-1.0F, 1.0F}) {
      a.ell({ridge_x - .025F, dorsal - .015F, z * .095F}, {.14F, .05F, .14F}, 0,
            1, 0, .045F);
      a.ell({ridge_x + .045F, dorsal, z * .06F}, {.10F, .035F, .10F}, 0, 1, 0,
            .035F);
    }
    const Vector3 start(ridge_x - .035F, dorsal + .005F, 0),
        bend(ridge_x - .07F, dorsal + .075F, 0),
        tip(ridge_x - .13F, dorsal + .115F, 0);
    a.tube(start, bend, {.043F, .035F, .045F}, {.030F, .030F, .030F}, 0, 2, 0,
           .03F);
    a.tube(bend, tip, {.030F, .030F, .030F}, {.018F, .018F, .018F}, 0, 2, 0,
           .02F);
  }
  return a;
}
struct Surface {
  std::vector<Vector3> points;
  std::vector<int> indices;
};
Surface surface_nets(const Anatomy &a, int n) {
  const int nx = n, ny = n + 8, nz = n;
  const Vector3 origin(-.54F, -.045F, -.54F),
      step(1.08F / nx, 1.09F / ny, 1.08F / nz);
  const int sy = nx + 1, sz = (nx + 1) * (ny + 1);
  const auto grid = [&](int x, int y, int z) { return x + y * sy + z * sz; };
  const auto cell = [&](int x, int y, int z, int edge) {
    return (x + y * nx + z * nx * ny) * 12 + edge;
  };
  const auto pos = [&](float x, float y, float z) {
    return origin + Vector3(x * step.x, y * step.y, z * step.z);
  };
  std::vector<float> values((nx + 1) * (ny + 1) * (nz + 1));
  for (int z = 0; z <= nz; ++z)
    for (int y = 0; y <= ny; ++y)
      for (int x = 0; x <= nx; ++x)
        values[grid(x, y, z)] = field(a, pos(float(x), float(y), float(z)));
  static constexpr int corners[8][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0},
                                        {1, 1, 0}, {0, 0, 1}, {1, 0, 1},
                                        {0, 1, 1}, {1, 1, 1}};
  static constexpr int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7},
                                       {0, 2}, {1, 3}, {4, 6}, {5, 7},
                                       {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  static constexpr int faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4},
                                      {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
  static constexpr int face_edges[6][4] = {{0, 5, 1, 4},  {2, 7, 3, 6},
                                           {0, 9, 2, 8},  {1, 11, 3, 10},
                                           {4, 10, 6, 8}, {5, 11, 7, 9}};
  static constexpr float centers[6][3] = {{.5F, .5F, 0}, {.5F, .5F, 1},
                                          {.5F, 0, .5F}, {.5F, 1, .5F},
                                          {0, .5F, .5F}, {1, .5F, .5F}};
  std::vector<int> cells(nx * ny * nz * 12, -1);
  Surface out;
  for (int z = 0; z < nz; ++z)
    for (int y = 0; y < ny; ++y)
      for (int x = 0; x < nx; ++x) {
        float d[8];
        unsigned mask = 0;
        for (int c = 0; c < 8; ++c) {
          const auto &q = corners[c];
          d[c] = values[grid(x + q[0], y + q[1], z + q[2])];
          if (d[c] < 0)
            mask |= 1U << c;
        }
        if (mask == 0 || mask == 255)
          continue;
        std::array<int, 12> parents;
        std::array<bool, 12> crossed{};
        std::array<Vector3, 12> points{};
        for (int e = 0; e < 12; ++e) {
          parents[e] = e;
          const int i = edges[e][0], j = edges[e][1];
          crossed[e] = (d[i] < 0) != (d[j] < 0);
          if (crossed[e]) {
            const auto &u = corners[i];
            const auto &v = corners[j];
            points[e] = pos(float(x + u[0]), float(y + u[1]), float(z + u[2]))
                            .lerp(pos(float(x + v[0]), float(y + v[1]),
                                      float(z + v[2])),
                                  d[i] / (d[i] - d[j]));
          }
        }
        const auto root = [&](int e) {
          while (parents[e] != e)
            e = parents[e];
          return e;
        };
        const auto join = [&](int i, int j) { parents[root(i)] = root(j); };
        // Split ambiguous cells into face-connected contour loops. Shared-face
        // deciders use the same canonical sample from either adjacent cell.
        for (int f = 0; f < 6; ++f) {
          int active[4], count = 0;
          for (int e : face_edges[f])
            if (crossed[e])
              active[count++] = e;
          if (count == 2)
            join(active[0], active[1]);
          if (count == 4) {
            const auto &c = centers[f];
            const bool inside = field(a, pos(x + c[0], y + c[1], z + c[2])) < 0;
            for (int k = 0; k < 4; ++k)
              if ((d[faces[f][k]] < 0) != inside)
                join(face_edges[f][(k + 3) % 4], face_edges[f][k]);
          }
        }
        std::array<Vector3, 12> sums{};
        std::array<int, 12> counts{}, vertices{};
        vertices.fill(-1);
        for (int e = 0; e < 12; ++e)
          if (crossed[e]) {
            sums[root(e)] += points[e];
            ++counts[root(e)];
          }
        for (int e = 0; e < 12; ++e)
          if (counts[e] > 0) {
            vertices[e] = int(out.points.size());
            out.points.push_back(sums[e] / float(counts[e]));
          }
        for (int e = 0; e < 12; ++e)
          if (crossed[e])
            cells[cell(x, y, z, e)] = vertices[root(e)];
      }
  const auto quad = [&](int i, int j, int k, int l, bool inside) {
    if (std::min({i, j, k, l}) < 0)
      return;
    if (inside)
      std::swap(j, l); // Godot front faces are clockwise.
    out.indices.insert(out.indices.end(), {i, j, k, i, k, l});
  };
  for (int z = 1; z < nz; ++z)
    for (int y = 1; y < ny; ++y)
      for (int x = 0; x < nx; ++x)
        if ((values[grid(x, y, z)] < 0) != (values[grid(x + 1, y, z)] < 0))
          quad(cells[cell(x, y - 1, z - 1, 3)], cells[cell(x, y, z - 1, 2)],
               cells[cell(x, y, z, 0)], cells[cell(x, y - 1, z, 1)],
               values[grid(x, y, z)] < 0);
  for (int z = 1; z < nz; ++z)
    for (int y = 0; y < ny; ++y)
      for (int x = 1; x < nx; ++x)
        if ((values[grid(x, y, z)] < 0) != (values[grid(x, y + 1, z)] < 0))
          quad(cells[cell(x - 1, y, z - 1, 7)], cells[cell(x - 1, y, z, 5)],
               cells[cell(x, y, z, 4)], cells[cell(x, y, z - 1, 6)],
               values[grid(x, y, z)] < 0);
  for (int z = 0; z < nz; ++z)
    for (int y = 1; y < ny; ++y)
      for (int x = 1; x < nx; ++x)
        if ((values[grid(x, y, z)] < 0) != (values[grid(x, y, z + 1)] < 0))
          quad(cells[cell(x - 1, y - 1, z, 11)], cells[cell(x, y - 1, z, 10)],
               cells[cell(x, y, z, 8)], cells[cell(x - 1, y, z, 9)],
               values[grid(x, y, z)] < 0);
  return out;
}

// A dual surface can place two contour sheets on the same indexed edge. Split
// each vertex into its manifold triangle fans without moving the SDF surface.
void split_triangle_fans(Surface &surface) {
  const auto original = surface.indices;
  const int vertex_count = int(surface.points.size());
  std::vector<std::vector<int>> incident(vertex_count);
  std::unordered_map<uint64_t, std::vector<int>> edges;
  const auto key = [](int a, int b) {
    return (uint64_t(std::min(a, b)) << 32) | uint32_t(std::max(a, b));
  };
  for (int t = 0; t < int(original.size() / 3); ++t)
    for (int c = 0; c < 3; ++c) {
      incident[original[t * 3 + c]].push_back(t);
      edges[key(original[t * 3 + c], original[t * 3 + (c + 1) % 3])].push_back(
          t);
    }
  for (int v = 0; v < vertex_count; ++v) {
    const auto &triangles = incident[v];
    std::vector<int> parents(triangles.size());
    for (int i = 0; i < int(parents.size()); ++i)
      parents[i] = i;
    const auto root = [&](int i) {
      while (parents[i] != i)
        i = parents[i];
      return i;
    };
    for (int i = 0; i < int(triangles.size()); ++i) {
      const int t = triangles[i];
      for (int c = 0; c < 3; ++c)
        if (original[t * 3 + c] == v)
          for (int offset : {1, 2}) {
            const auto &adjacent =
                edges.at(key(v, original[t * 3 + (c + offset) % 3]));
            if (adjacent.size() != 2)
              continue;
            const int other = adjacent[0] == t ? adjacent[1] : adjacent[0];
            const auto found =
                std::find(triangles.begin(), triangles.end(), other);
            parents[root(i)] = root(int(found - triangles.begin()));
          }
    }
    std::vector<int> remap(parents.size(), -1);
    bool first = true;
    for (int i = 0; i < int(triangles.size()); ++i) {
      const int component = root(i);
      if (remap[component] < 0) {
        remap[component] = first ? v : int(surface.points.size());
        if (!first)
          surface.points.push_back(surface.points[v]);
        first = false;
      }
      const int t = triangles[i];
      for (int c = 0; c < 3; ++c)
        if (original[t * 3 + c] == v)
          surface.indices[t * 3 + c] = remap[component];
    }
  }
}

// A feature thinner than the grid pitch can pinch to a single vertex, and splitting its fans
// then leaves the far side as a loose closed island (archetype 0's rear dorsal spine tip at
// resolution 32: 8 vertices floating off the skin). Drop islands under 1% of the surface so the
// skin stays one continuous closed sheet; a genuinely split body is kept and still fails the probe.
void drop_small_islands(Surface &surface) {
  const int count = int(surface.points.size());
  std::vector<int> parents(count);
  for (int i = 0; i < count; ++i)
    parents[i] = i;
  const auto root = [&](int i) {
    while (parents[i] != i)
      i = parents[i] = parents[parents[i]];
    return i;
  };
  for (std::size_t t = 0; t + 2 < surface.indices.size(); t += 3)
    for (int c = 1; c < 3; ++c)
      parents[root(surface.indices[t + c])] = root(surface.indices[t]);
  std::vector<int> sizes(count, 0);
  for (int i = 0; i < count; ++i)
    ++sizes[root(i)];
  const int keep_min = std::max(1, count / 100);
  std::vector<int> remap(count, -1);
  Surface kept;
  for (int i = 0; i < count; ++i)
    if (sizes[root(i)] >= keep_min) {
      remap[i] = int(kept.points.size());
      kept.points.push_back(surface.points[i]);
    }
  if (int(kept.points.size()) == count)
    return;
  for (std::size_t t = 0; t + 2 < surface.indices.size(); t += 3)
    if (remap[surface.indices[t]] >= 0)
      for (int c = 0; c < 3; ++c)
        kept.indices.push_back(remap[surface.indices[t + c]]);
  surface = std::move(kept);
}

struct MeshArrays {
  godot::PackedVector3Array v, n;
  godot::PackedColorArray color;
  godot::PackedVector2Array uv, uv2;
  std::array<godot::PackedFloat32Array, 4> custom;
  godot::PackedInt32Array indices;
  void vertex(Vector3 p, Vector3 normal, Vector3 high_normal, Vector3 plate,
              Vector3 spine, int region, float pair, int b0, int b1, float w,
              float plate_weight, float spine_weight, float head) {
    v.push_back(p);
    n.push_back(normal);
    color.push_back(godot::Color(1, 1, 1, 1));
    uv.push_back({0, 0});
    uv2.push_back({float(region), pair});
    const float attrs[4][4] = {
        {float(b0), float(b1), w, plate_weight},
        {plate.x, plate.y, plate.z, spine_weight},
        {spine.x, spine.y, spine.z, head},
        {high_normal.x, high_normal.y, high_normal.z, 0}};
    for (int channel = 0; channel < 4; ++channel)
      for (float f : attrs[channel])
        custom[channel].push_back(f);
  }
};
} // namespace
void CreatureSdfBaker::_bind_methods() {
  godot::ClassDB::bind_method(
      godot::D_METHOD("bake", "archetype", "resolution"),
      &CreatureSdfBaker::bake, DEFVAL(40));
}
godot::Dictionary CreatureSdfBaker::bake(int type, int resolution) const {
  const auto start = std::chrono::steady_clock::now();
  ERR_FAIL_COND_V(type < 0 || type > 5, godot::Dictionary());
  const auto a = anatomy(type);
  auto surface = surface_nets(a, std::clamp(resolution, 28, 64));
  split_triangle_fans(surface);
  drop_small_islands(surface);
  MeshArrays m;
  for (const auto &p : surface.points) {
    float nearest = 10;
    int layer = 0;
    std::array<float, 19> bone_weights{};
    float head_weight = 0, total = 0, plate_weight = 0, spine_weight = 0;
    for (const auto &s : a.parts) {
      const float d = distance(s, p);
      if (d < nearest) {
        nearest = d;
        layer = s.layer;
      }
    }
    for (const auto &s : a.parts) {
      const float w = std::exp(
          std::clamp(-(distance(s, p) - nearest) / .025F, -60.0F, 0.0F));
      bone_weights[s.bone] += w;
      head_weight += w * s.head;
      total += w;
      if (s.layer == 1)
        plate_weight += w;
      if (s.layer == 2)
        spine_weight += w;
    }
    int b0 = 0, b1 = 1;
    for (int b = 0; b < 19; ++b)
      if (bone_weights[b] > bone_weights[b0])
        b0 = b;
    b1 = b0 == 0 ? 1 : 0;
    for (int b = 0; b < 19; ++b)
      if (b != b0 && bone_weights[b] > bone_weights[b1])
        b1 = b;
    const float w = bone_weights[b0] /
                    std::max(bone_weights[b0] + bone_weights[b1], 1e-20F);
    constexpr unsigned skin = 1U, plates = 1U << 1;
    Vector3 base, with_plates, dp, ds;
    int region = 0;
    if (layer == 3 || layer == 4) {
      base = project(a, p, skin);
      dp = p - base;
      region = layer;
    } else {
      base = project(a, p, skin);
      with_plates = project(a, p, skin | plates);
      dp = with_plates - base;
      ds = p - with_plates;
    }
    m.vertex(base, gradient(a, base, skin), gradient(a, p), dp, ds, region, 0,
             b0, b1, w, plate_weight / total, spine_weight / total,
             head_weight / total);
  }
  for (int i : surface.indices)
    m.indices.push_back(i);
  // Shared pole/ring vertices keep each dedicated eye sphere topologically
  // closed.
  constexpr int segments = 10, rings = 6;
  constexpr float pi = 3.14159265358979323846F;
  for (int pair = 0; pair < 3; ++pair)
    for (float side : {-1.0F, 1.0F}) {
      const auto pivot =
          a.head + Vector3(.06F - .035F * pair, .025F, side * .078F);
      const int offset = int(m.v.size());
      const auto eye_vertex = [&](Vector3 normal) {
        m.vertex(pivot + normal * .012F, normal, normal, pivot, {}, 2,
                 float(pair), 1, 0, 1, 0, 0, 1);
      };
      eye_vertex({0, 1, 0});
      for (int ring = 1; ring < rings; ++ring)
        for (int segment = 0; segment < segments; ++segment) {
          const float theta = pi * ring / rings,
                      phi = 2 * pi * segment / segments;
          eye_vertex({std::sin(theta) * std::cos(phi), std::cos(theta),
                      std::sin(theta) * std::sin(phi)});
        }
      const int bottom = int(m.v.size());
      eye_vertex({0, -1, 0});
      const auto tri = [&](int i, int j, int k) {
        const auto normal =
            ((m.v[i] + m.v[j] + m.v[k]) / 3.0F - pivot).normalized();
        if ((m.v[j] - m.v[i]).cross(m.v[k] - m.v[i]).dot(normal) > 0)
          std::swap(j, k);
        m.indices.push_back(i);
        m.indices.push_back(j);
        m.indices.push_back(k);
      };
      for (int segment = 0; segment < segments; ++segment) {
        const int next = (segment + 1) % segments;
        tri(offset, offset + 1 + segment, offset + 1 + next);
        tri(bottom, offset + 1 + (rings - 2) * segments + next,
            offset + 1 + (rings - 2) * segments + segment);
        for (int ring = 0; ring < rings - 2; ++ring) {
          const int x = offset + 1 + ring * segments;
          tri(x + segment, x + segments + segment, x + segments + next);
          tri(x + segment, x + segments + next, x + next);
        }
      }
    }
  godot::Array arrays;
  arrays.resize(godot::Mesh::ARRAY_MAX);
  arrays[godot::Mesh::ARRAY_VERTEX] = m.v;
  arrays[godot::Mesh::ARRAY_NORMAL] = m.n;
  arrays[godot::Mesh::ARRAY_COLOR] = m.color;
  arrays[godot::Mesh::ARRAY_TEX_UV] = m.uv;
  arrays[godot::Mesh::ARRAY_TEX_UV2] = m.uv2;
  arrays[godot::Mesh::ARRAY_INDEX] = m.indices;
  uint64_t flags = 0;
  for (int c = 0; c < 4; ++c) {
    arrays[godot::Mesh::ARRAY_CUSTOM0 + c] = m.custom[c];
    flags |= uint64_t(godot::Mesh::ARRAY_CUSTOM_RGBA_FLOAT)
             << (godot::Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT + 3 * c);
  }
  godot::Ref<godot::ArrayMesh> mesh;
  mesh.instantiate();
  mesh->add_surface_from_arrays(
      godot::Mesh::PRIMITIVE_TRIANGLES, arrays, godot::Array(),
      godot::Dictionary(), godot::BitField<godot::Mesh::ArrayFormat>(flags));
  godot::PackedVector3Array bones, feet;
  for (const auto &b : a.bones)
    bones.push_back(b);
  for (const auto &f : a.feet)
    feet.push_back(f);
  mesh->set_meta("bone_pivots", bones);
  mesh->set_meta("feet", feet);
  mesh->set_meta("head_pivot", a.head);
  mesh->set_meta("skin_vertices", int(surface.points.size()));
  mesh->set_custom_aabb(
      godot::AABB(Vector3(-.75F, -.02F, -.55F), Vector3(1.5F, 1.15F, 1.1F)));
  godot::Dictionary out;
  out["mesh"] = mesh;
  out["triangles"] = m.indices.size() / 3;
  out["vertices"] = m.v.size();
  out["resolution"] = resolution;
  out["bake_ms"] = std::chrono::duration<double, std::milli>(
                       std::chrono::steady_clock::now() - start)
                       .count();
  return out;
}
} // namespace evolution::godot_extension
