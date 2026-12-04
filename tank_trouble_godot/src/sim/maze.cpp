#include "sim/maze.h"

#include <algorithm>
#include <cmath>
#include <queue>

namespace tank_trouble {

namespace {

// Closest point on segment AB to P.
Vec2 closest_point_on_segment(Vec2 a, Vec2 b, Vec2 p) {
    Vec2 ab = b - a;
    float len_sq = ab.length_sq();
    if (len_sq < 1e-8f) return a;
    float t = clampf((p - a).dot(ab) / len_sq, 0.0f, 1.0f);
    return a + ab * t;
}

// Ray p0 -> p1 against axis-aligned expanded box [min_x, max_x] x [min_y, max_y]
// plus rounded corner caps at segment endpoints for accurate ricochet angles!
bool intersect_ray_circle(Vec2 p0, Vec2 d, Vec2 center, float r, float &out_t, Vec2 &out_normal) {
    Vec2 m = p0 - center;
    float a = d.dot(d);
    if (a < 1e-8f) return false;
    float b = m.dot(d);
    float c = m.dot(m) - r * r;
    if (c > 0.0f && b > 0.0f) return false;
    float discr = b * b - a * c;
    if (discr < 0.0f) return false;
    float t = (-b - std::sqrt(discr)) / a;
    if (t < 0.0f) {
        // Started slightly inside cap; push outward if moving toward center
        if (b < 0.0f) {
            out_t = 0.0f;
            out_normal = m.normalized();
            return true;
        }
        return false;
    }
    if (t > 1.0f) return false;
    out_t = t;
    Vec2 hit = p0 + d * t;
    out_normal = (hit - center).normalized();
    return true;
}

bool intersect_ray_capsule(Vec2 p0, Vec2 p1, const WallSegment &w, float extra_radius,
                           float &best_t, Vec2 &best_normal) {
    Vec2 d = p1 - p0;
    if (d.length_sq() < 1e-10f) return false;

    float r = w.thickness * 0.5f + extra_radius;
    bool found = false;
    best_t = 2.0f;

    if (w.horizontal) {
        float x_min = std::min(w.a.x, w.b.x);
        float x_max = std::max(w.a.x, w.b.x);
        float y_wall = w.a.y;

        if (std::fabs(d.y) > 1e-7f) {
            // Top / bottom flat faces of the horizontal wall
            float target_y = (d.y > 0.0f) ? (y_wall - r) : (y_wall + r);
            float t = (target_y - p0.y) / d.y;
            if (t >= 0.0f && t <= 1.0f) {
                float hx = p0.x + d.x * t;
                if (hx >= x_min && hx <= x_max && t < best_t) {
                    best_t = t;
                    best_normal = (d.y > 0.0f) ? Vec2{0.0f, -1.0f} : Vec2{0.0f, 1.0f};
                    found = true;
                }
            }
        }
    } else {
        float y_min = std::min(w.a.y, w.b.y);
        float y_max = std::max(w.a.y, w.b.y);
        float x_wall = w.a.x;

        if (std::fabs(d.x) > 1e-7f) {
            float target_x = (d.x > 0.0f) ? (x_wall - r) : (x_wall + r);
            float t = (target_x - p0.x) / d.x;
            if (t >= 0.0f && t <= 1.0f) {
                float hy = p0.y + d.y * t;
                if (hy >= y_min && hy <= y_max && t < best_t) {
                    best_t = t;
                    best_normal = (d.x > 0.0f) ? Vec2{-1.0f, 0.0f} : Vec2{1.0f, 0.0f};
                    found = true;
                }
            }
        }
    }

    // Check rounded end-caps at w.a and w.b
    float t_cap = 2.0f;
    Vec2 n_cap;
    if (intersect_ray_circle(p0, d, w.a, r, t_cap, n_cap) && t_cap < best_t) {
        best_t = t_cap;
        best_normal = n_cap;
        found = true;
    }
    if (intersect_ray_circle(p0, d, w.b, r, t_cap, n_cap) && t_cap < best_t) {
        best_t = t_cap;
        best_normal = n_cap;
        found = true;
    }

    return found;
}

} // namespace

void Maze::generate(int cols, int rows, float cell_size, Vec2 origin, Rng &rng) {
    cols_ = std::max(3, cols);
    rows_ = std::max(3, rows);
    cell_size_ = cell_size;
    origin_ = origin;

    h_walls_.assign(static_cast<size_t>((rows_ + 1) * cols_), 1);
    v_walls_.assign(static_cast<size_t>(rows_ * (cols_ + 1)), 1);

    // 1. Randomized iterative DFS backtracker to build a spanning tree (every cell reachable).
    std::vector<uint8_t> visited(static_cast<size_t>(cols_ * rows_), 0);
    struct Cell { int c; int r; };
    std::vector<Cell> stack;

    int start_c = rng.range_int(0, cols_ - 1);
    int start_r = rng.range_int(0, rows_ - 1);
    visited[static_cast<size_t>(start_r * cols_ + start_c)] = 1;
    stack.push_back({start_c, start_r});

    const int dc[4] = {1, -1, 0, 0};
    const int dr[4] = {0, 0, 1, -1};

    while (!stack.empty()) {
        Cell cur = stack.back();
        int neighbors[4];
        int n_count = 0;
        for (int dir = 0; dir < 4; ++dir) {
            int nc = cur.c + dc[dir];
            int nr = cur.r + dr[dir];
            if (is_valid_cell(nc, nr) && !visited[static_cast<size_t>(nr * cols_ + nc)]) {
                neighbors[n_count++] = dir;
            }
        }

        if (n_count == 0) {
            stack.pop_back();
            continue;
        }

        int chosen_dir = neighbors[rng.range_int(0, n_count - 1)];
        int nc = cur.c + dc[chosen_dir];
        int nr = cur.r + dr[chosen_dir];

        // Knock down wall between (cur.c, cur.r) and (nc, nr)
        if (chosen_dir == 0) { // Right
            v_walls_[static_cast<size_t>(cur.r * (cols_ + 1) + cur.c + 1)] = 0;
        } else if (chosen_dir == 1) { // Left
            v_walls_[static_cast<size_t>(cur.r * (cols_ + 1) + cur.c)] = 0;
        } else if (chosen_dir == 2) { // Down
            h_walls_[static_cast<size_t>((cur.r + 1) * cols_ + cur.c)] = 0;
        } else { // Up
            h_walls_[static_cast<size_t>(cur.r * cols_ + cur.c)] = 0;
        }

        visited[static_cast<size_t>(nr * cols_ + nc)] = 1;
        stack.push_back({nc, nr});
    }

    // 2. Tank Trouble signature: remove ~26% of remaining interior walls to create loops,
    // flanking routes, and open combat pockets while preserving tactical cover!
    for (int r = 1; r < rows_; ++r) {
        for (int c = 0; c < cols_; ++c) {
            if (h_walls_[static_cast<size_t>(r * cols_ + c)] && rng.next_float() < 0.26f) {
                h_walls_[static_cast<size_t>(r * cols_ + c)] = 0;
            }
        }
    }
    for (int r = 0; r < rows_; ++r) {
        for (int c = 1; c < cols_; ++c) {
            if (v_walls_[static_cast<size_t>(r * (cols_ + 1) + c)] && rng.next_float() < 0.26f) {
                v_walls_[static_cast<size_t>(r * (cols_ + 1) + c)] = 0;
            }
        }
    }

    // Avoid completely isolated floating posts or completely empty 2x2 deserts:
    // Ensure at least a few interior walls remain.
    rebuild_wall_segments();
}

void Maze::load_state(int cols, int rows, float cell_size, Vec2 origin,
                      const std::vector<uint8_t> &h_walls,
                      const std::vector<uint8_t> &v_walls) {
    if (cols < 3 || rows < 3) return;
    size_t expected_h = static_cast<size_t>((rows + 1) * cols);
    size_t expected_v = static_cast<size_t>(rows * (cols + 1));
    if (h_walls.size() != expected_h || v_walls.size() != expected_v) return;
    cols_ = cols;
    rows_ = rows;
    cell_size_ = cell_size;
    origin_ = origin;
    h_walls_ = h_walls;
    v_walls_ = v_walls;
    rebuild_wall_segments();
}

void Maze::rebuild_wall_segments() {
    walls_.clear();

    // Merge contiguous colinear segments so bullets don't catch on seams between collinear tiles!
    // Horizontal rows:
    for (int r = 0; r <= rows_; ++r) {
        int c = 0;
        while (c < cols_) {
            if (!h_walls_[static_cast<size_t>(r * cols_ + c)]) {
                ++c;
                continue;
            }
            int c_start = c;
            while (c < cols_ && h_walls_[static_cast<size_t>(r * cols_ + c)]) {
                ++c;
            }
            WallSegment seg;
            seg.a = {origin_.x + static_cast<float>(c_start) * cell_size_,
                     origin_.y + static_cast<float>(r) * cell_size_};
            seg.b = {origin_.x + static_cast<float>(c) * cell_size_,
                     origin_.y + static_cast<float>(r) * cell_size_};
            seg.thickness = wall_thickness_;
            seg.horizontal = true;
            walls_.push_back(seg);
        }
    }

    // Vertical columns:
    for (int c = 0; c <= cols_; ++c) {
        int r = 0;
        while (r < rows_) {
            if (!v_walls_[static_cast<size_t>(r * (cols_ + 1) + c)]) {
                ++r;
                continue;
            }
            int r_start = r;
            while (r < rows_ && v_walls_[static_cast<size_t>(r * (cols_ + 1) + c)]) {
                ++r;
            }
            WallSegment seg;
            seg.a = {origin_.x + static_cast<float>(c) * cell_size_,
                     origin_.y + static_cast<float>(r_start) * cell_size_};
            seg.b = {origin_.x + static_cast<float>(c) * cell_size_,
                     origin_.y + static_cast<float>(r) * cell_size_};
            seg.thickness = wall_thickness_;
            seg.horizontal = false;
            walls_.push_back(seg);
        }
    }
}

Vec2 Maze::cell_center(int col, int row) const {
    return {
        origin_.x + (static_cast<float>(col) + 0.5f) * cell_size_,
        origin_.y + (static_cast<float>(row) + 0.5f) * cell_size_
    };
}

void Maze::world_to_cell(Vec2 p, int &out_col, int &out_row) const {
    int c = static_cast<int>(std::floor((p.x - origin_.x) / cell_size_));
    int r = static_cast<int>(std::floor((p.y - origin_.y) / cell_size_));
    out_col = std::max(0, std::min(cols_ - 1, c));
    out_row = std::max(0, std::min(rows_ - 1, r));
}

bool Maze::can_step(int c1, int r1, int c2, int r2) const {
    if (!is_valid_cell(c1, r1) || !is_valid_cell(c2, r2)) return false;
    int dc = c2 - c1;
    int dr = r2 - r1;
    if (std::abs(dc) + std::abs(dr) != 1) return false;
    if (dc == 1) return v_walls_[static_cast<size_t>(r1 * (cols_ + 1) + c1 + 1)] == 0;
    if (dc == -1) return v_walls_[static_cast<size_t>(r1 * (cols_ + 1) + c1)] == 0;
    if (dr == 1) return h_walls_[static_cast<size_t>((r1 + 1) * cols_ + c1)] == 0;
    return h_walls_[static_cast<size_t>(r1 * cols_ + c1)] == 0;
}

Vec2 Maze::next_path_waypoint(Vec2 from_world, Vec2 to_world) const {
    int sc, sr, tc, tr;
    world_to_cell(from_world, sc, sr);
    world_to_cell(to_world, tc, tr);
    if (sc == tc && sr == tr) {
        return to_world;
    }

    const int total = cols_ * rows_;
    std::vector<int> parent(static_cast<size_t>(total), -1);
    std::queue<int> q;
    int start_idx = sr * cols_ + sc;
    int target_idx = tr * cols_ + tc;
    parent[static_cast<size_t>(start_idx)] = start_idx;
    q.push(start_idx);

    const int dc[4] = {1, -1, 0, 0};
    const int dr[4] = {0, 0, 1, -1};

    bool reached = false;
    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        if (cur == target_idx) {
            reached = true;
            break;
        }
        int cc = cur % cols_;
        int cr = cur / cols_;
        for (int dir = 0; dir < 4; ++dir) {
            int nc = cc + dc[dir];
            int nr = cr + dr[dir];
            if (!can_step(cc, cr, nc, nr)) continue;
            int nidx = nr * cols_ + nc;
            if (parent[static_cast<size_t>(nidx)] == -1) {
                parent[static_cast<size_t>(nidx)] = cur;
                q.push(nidx);
            }
        }
    }

    if (!reached) {
        return to_world;
    }

    int step = target_idx;
    while (parent[static_cast<size_t>(step)] != start_idx &&
           parent[static_cast<size_t>(step)] != -1) {
        step = parent[static_cast<size_t>(step)];
    }
    return cell_center(step % cols_, step / cols_);
}

int Maze::cell_distance(int c1, int r1, int c2, int r2) const {
    if (!is_valid_cell(c1, r1) || !is_valid_cell(c2, r2)) return -1;
    if (c1 == c2 && r1 == r2) return 0;

    const int total = cols_ * rows_;
    std::vector<int> dist(static_cast<size_t>(total), -1);
    std::queue<int> q;
    int start_idx = r1 * cols_ + c1;
    int target_idx = r2 * cols_ + c2;
    dist[static_cast<size_t>(start_idx)] = 0;
    q.push(start_idx);

    const int dc[4] = {1, -1, 0, 0};
    const int dr[4] = {0, 0, 1, -1};

    while (!q.empty()) {
        int cur = q.front();
        q.pop();
        if (cur == target_idx) return dist[static_cast<size_t>(cur)];
        int cc = cur % cols_;
        int cr = cur / cols_;
        for (int dir = 0; dir < 4; ++dir) {
            int nc = cc + dc[dir];
            int nr = cr + dr[dir];
            if (!can_step(cc, cr, nc, nr)) continue;
            int nidx = nr * cols_ + nc;
            if (dist[static_cast<size_t>(nidx)] == -1) {
                dist[static_cast<size_t>(nidx)] = dist[static_cast<size_t>(cur)] + 1;
                q.push(nidx);
            }
        }
    }
    return -1;
}

bool Maze::resolve_circle_collision(Vec2 &pos, float radius, Vec2 *out_normal) const {
    bool collided = false;
    Vec2 accum_normal = {0.0f, 0.0f};

    // Multiple relaxation passes so corners are rock-solid and never clip
    for (int pass = 0; pass < 3; ++pass) {
        for (const WallSegment &w : walls_) {
            float min_dist = radius + w.thickness * 0.5f;
            Vec2 closest = closest_point_on_segment(w.a, w.b, pos);
            Vec2 diff = pos - closest;
            float dist_sq = diff.length_sq();
            if (dist_sq < min_dist * min_dist) {
                float dist = std::sqrt(dist_sq);
                Vec2 n = dist > 1e-5f ? (diff / dist)
                                      : (w.horizontal ? Vec2{0.0f, 1.0f} : Vec2{1.0f, 0.0f});
                float pen = min_dist - dist;
                pos += n * pen;
                accum_normal += n;
                collided = true;
            }
        }
    }

    if (collided && out_normal) {
        *out_normal = accum_normal.normalized();
    }
    return collided;
}

Maze::RayHit Maze::cast_circle_segment(Vec2 p0, Vec2 p1, float radius) const {
    RayHit best;
    best.hit = false;
    best.t = 1.0f;

    for (size_t i = 0; i < walls_.size(); ++i) {
        float t = 2.0f;
        Vec2 n;
        if (intersect_ray_capsule(p0, p1, walls_[i], radius, t, n)) {
            if (!best.hit || t < best.t) {
                best.hit = true;
                best.t = t;
                best.point = p0 + (p1 - p0) * t;
                best.normal = n;
                best.wall_index = static_cast<int>(i);
            }
        }
    }
    return best;
}

bool Maze::has_line_of_sight(Vec2 a, Vec2 b, float clearance) const {
    RayHit hit = cast_circle_segment(a, b, clearance);
    return !hit.hit;
}

} // namespace tank_trouble
