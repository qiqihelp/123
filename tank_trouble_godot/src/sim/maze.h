#pragma once

#include "sim/types.h"
#include <vector>

namespace tank_trouble {

class Maze {
public:
    Maze() = default;

    // Generates a Tank Trouble style looped maze with open pockets & tactical cover.
    void generate(int cols, int rows, float cell_size, Vec2 origin, Rng &rng);
    void load_state(int cols, int rows, float cell_size, Vec2 origin,
                    const std::vector<uint8_t> &h_walls,
                    const std::vector<uint8_t> &v_walls);

    int cols() const { return cols_; }
    int rows() const { return rows_; }
    float cell_size() const { return cell_size_; }
    Vec2 origin() const { return origin_; }
    float width_px() const { return static_cast<float>(cols_) * cell_size_; }
    float height_px() const { return static_cast<float>(rows_) * cell_size_; }

    const std::vector<uint8_t> &h_walls() const { return h_walls_; }
    const std::vector<uint8_t> &v_walls() const { return v_walls_; }
    const std::vector<WallSegment> &walls() const { return walls_; }

    Vec2 cell_center(int col, int row) const;
    void world_to_cell(Vec2 p, int &out_col, int &out_row) const;
    bool is_valid_cell(int col, int row) const {
        return col >= 0 && col < cols_ && row >= 0 && row < rows_;
    }

    // Checks if two adjacent cells can pass directly without an interior wall between them.
    bool can_step(int c1, int r1, int c2, int r2) const;

    // Shortest path next cell center from `from_world` to `to_world` via BFS on the grid.
    Vec2 next_path_waypoint(Vec2 from_world, Vec2 to_world) const;

    // Grid distance in steps (-1 if unreachable; always >=0 in connected maze).
    int cell_distance(int c1, int r1, int c2, int r2) const;

    // Circle vs all wall segments push-out resolution (for smooth tank sliding around corners).
    // Returns true if any wall touched, and writes accumulated normal.
    bool resolve_circle_collision(Vec2 &pos, float radius, Vec2 *out_normal = nullptr) const;

    // Swept raycast / circle-cast against walls.
    struct RayHit {
        bool hit = false;
        float t = 1.0f;      // [0, 1] along segment p0 -> p1
        Vec2 point;
        Vec2 normal;
        int wall_index = -1;
    };

    RayHit cast_circle_segment(Vec2 p0, Vec2 p1, float radius) const;
    bool has_line_of_sight(Vec2 a, Vec2 b, float clearance = 2.0f) const;

private:
    int cols_ = 9;
    int rows_ = 6;
    float cell_size_ = 92.0f;
    Vec2 origin_ = {80.0f, 96.0f};
    float wall_thickness_ = 7.0f;

    // h_walls_[r * cols_ + c] for r in [0..rows_], c in [0..cols_-1]
    std::vector<uint8_t> h_walls_;
    // v_walls_[r * (cols_ + 1) + c] for r in [0..rows_-1], c in [0..cols_]
    std::vector<uint8_t> v_walls_;

    std::vector<WallSegment> walls_;

    void rebuild_wall_segments();
};

} // namespace tank_trouble
