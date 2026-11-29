#pragma once

#include "sim/maze.h"
#include "sim/types.h"
#include <array>
#include <string>
#include <vector>

namespace tank_trouble {

struct LaserSightPreview {
    std::vector<Vec2> points;
    bool locks_target = false;
    Vec2 target_hit_pos;
};

class BattleWorld {
public:
    static constexpr float kDesignWidth = 1280.0f;
    static constexpr float kDesignHeight = 760.0f;
    static constexpr int kMaxTanks = 4;

    BattleWorld();

    // Menu & match lifecycle
    void start_match(GameMode mode, int target_score, uint64_t seed = 0);
    void return_to_menu();
    void toggle_pause();
    void force_next_round();

    void set_selected_mode(GameMode mode) { selected_mode_ = mode; }
    GameMode selected_mode() const { return selected_mode_; }
    void set_target_score(int score) { target_score_ = std::max(1, std::min(15, score)); }
    int target_score() const { return target_score_; }
    void set_ai_difficulty(int diff) { ai_difficulty_ = std::max(0, std::min(2, diff)); }
    int ai_difficulty() const { return ai_difficulty_; }

    // Advance physics & AI by `dt` seconds.
    // `inputs` holds up to 3 human control slots:
    //   slot 0 = P1 (WASD/ESDF + Space/Q)
    //   slot 1 = P2 (Arrows + M/Enter)
    //   slot 2 = P3 (Mouse aim + Left/Right click)
    void step(float dt, const std::array<PlayerInput, 3> &inputs);

    // Compute live laser sightline for tanks holding Laser or charging DeathRay
    LaserSightPreview compute_laser_preview(const Tank &tank) const;

    // Pop pending sound triggers so Godot's AudioStreamGenerator can synthesize them
    std::vector<SfxTrigger> consume_sfx_triggers();

    // Accessors for rendering & tests
    GamePhase phase() const { return phase_; }
    GameMode active_mode() const { return active_mode_; }
    int round_number() const { return round_number_; }
    float phase_timer() const { return phase_timer_; }
    float screen_shake() const { return screen_shake_; }
    const std::string &round_banner_title() const { return round_banner_title_; }
    const std::string &round_banner_subtitle() const { return round_banner_subtitle_; }
    int match_winner_id() const { return match_winner_id_; }

    const Maze &maze() const { return maze_; }
    const std::vector<Tank> &tanks() const { return tanks_; }
    const std::vector<Projectile> &projectiles() const { return projectiles_; }
    const std::vector<PowerupCrate> &crates() const { return crates_; }
    const std::vector<LaserBeamEffect> &lasers() const { return lasers_; }
    const std::vector<Mine> &mines() const { return mines_; }
    const std::vector<SkidMark> &skid_marks() const { return skid_marks_; }
    const std::vector<Particle> &particles() const { return particles_; }
    const std::vector<FloatingToast> &toasts() const { return toasts_; }

    static const char *weapon_name(WeaponType w);
    static const char *powerup_name(PowerupKind k);
    static const char *mode_name(GameMode m);

    // Exposed helpers for unit testing
    void debug_spawn_crate(Vec2 pos, PowerupKind kind);
    void debug_give_weapon(int tank_idx, WeaponType w, int ammo);

private:
    Rng rng_;
    GameMode selected_mode_ = GameMode::kSoloVsLaika;
    GameMode active_mode_ = GameMode::kSoloVsLaika;
    int target_score_ = 5;
    int ai_difficulty_ = 1; // 0=Relaxed, 1=Classic Laika, 2=Ace

    GamePhase phase_ = GamePhase::kMenu;
    GamePhase phase_before_pause_ = GamePhase::kPlaying;
    int round_number_ = 0;
    float phase_timer_ = 0.0f;
    float sudden_death_timer_ = 0.0f; // Waits ~1.4s after 2nd-to-last tank dies so mutual bouncy kills can tie!
    bool round_settling_ = false;
    int match_winner_id_ = -1;
    std::string round_banner_title_;
    std::string round_banner_subtitle_;

    Maze maze_;
    std::vector<Tank> tanks_;
    std::vector<Projectile> projectiles_;
    std::vector<PowerupCrate> crates_;
    std::vector<LaserBeamEffect> lasers_;
    std::vector<Mine> mines_;
    std::vector<SkidMark> skid_marks_;
    std::vector<Particle> particles_;
    std::vector<FloatingToast> toasts_;
    std::vector<SfxTrigger> sfx_queue_;

    int next_entity_id_ = 1;
    float crate_spawn_timer_ = 4.5f;
    float screen_shake_ = 0.0f;

    void setup_players_for_mode(GameMode mode);
    void start_new_round();
    void update_tank(Tank &tank, const PlayerInput &input, float dt);
    void handle_tank_fire(Tank &tank, const PlayerInput &input, float dt);
    void fire_bouncing_laser(Tank &tank);
    void fire_death_ray(Tank &tank);
    void detonate_frag_shell(Projectile &proj);
    void detonate_mine(Mine &mine);
    void update_projectiles(float dt);
    void update_mines(float dt);
    void update_crates(float dt);
    void update_effects(float dt);
    void resolve_tank_vs_tank_collisions();
    void check_round_end_condition(float dt);

    bool damage_tank(Tank &victim, int attacker_id, Vec2 hit_dir, const char *cause_tag, int bounce_count = 0);
    void spawn_explosion(Vec2 pos, Rgba base_color, int count, float speed_scale = 1.0f);
    void push_toast(Vec2 pos, const std::string &text, Rgba color);
    void emit_sfx(SfxEvent ev, float pitch = 1.0f, float vol = 1.0f);
    void spawn_random_crate();

    // AI brain for Laika & AI bots
    PlayerInput compute_ai_input(Tank &ai, float dt);
    bool simulate_ricochet_hit(Vec2 muzzle, Vec2 dir, int shooter_id, float max_dist, int max_bounces, int &out_hit_tank) const;
};

} // namespace tank_trouble
