#include "sim/battle_world.h"

#include <algorithm>
#include <cmath>

namespace tank_trouble {

namespace {

constexpr float kTankMoveSpeed = 168.0f;
constexpr float kTankReverseSpeed = 122.0f;
constexpr float kTankTurnSpeed = 3.65f;
constexpr float kStandardBulletSpeed = 265.0f;
constexpr int kMaxStandardBullets = 5;
constexpr int kStandardBulletBounces = 7;
constexpr float kStandardBulletLife = 8.5f;

// Ray vs Circle test for laser beams
bool ray_hits_circle(Vec2 p0, Vec2 p1, Vec2 center, float radius, float &out_t) {
    Vec2 d = p1 - p0;
    float a = d.dot(d);
    if (a < 1e-8f) return false;
    Vec2 m = p0 - center;
    float b = m.dot(d);
    float c = m.dot(m) - radius * radius;
    if (c > 0.0f && b > 0.0f) return false;
    float disc = b * b - a * c;
    if (disc < 0.0f) return false;
    float t = (-b - std::sqrt(disc)) / a;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) return false;
    out_t = t;
    return true;
}

float point_to_segment_dist(Vec2 p, Vec2 a, Vec2 b) {
    Vec2 ab = b - a;
    float len2 = ab.length_sq();
    if (len2 < 1e-8f) return (p - a).length();
    float t = clampf((p - a).dot(ab) / len2, 0.0f, 1.0f);
    return (p - (a + ab * t)).length();
}

} // namespace

BattleWorld::BattleWorld() : rng_(0xC0FFEE20261129ULL) {
    // Generate a background preview maze for the title screen so the menu has a live arena backdrop
    maze_.generate(11, 7, 84.0f, {178.0f, 108.0f}, rng_);
}

const char *BattleWorld::weapon_name(WeaponType w) {
    switch (w) {
        case WeaponType::kStandard:      return "CANNON";
        case WeaponType::kGatling:       return "GATLING";
        case WeaponType::kShotgun:       return "SCATTER";
        case WeaponType::kLaser:         return "LASER";
        case WeaponType::kFragBomb:      return "FRAG BOMB";
        case WeaponType::kHomingMissile: return "HOMING";
        case WeaponType::kRcMissile:     return "RC MISSILE";
        case WeaponType::kMineLayer:     return "MINES";
        case WeaponType::kDeathRay:      return "DEATH RAY";
    }
    return "CANNON";
}

const char *BattleWorld::powerup_name(PowerupKind k) {
    switch (k) {
        case PowerupKind::kGatling:       return "GATLING x24";
        case PowerupKind::kShotgun:       return "SCATTER x2";
        case PowerupKind::kLaser:         return "BOUNCE LASER";
        case PowerupKind::kFragBomb:      return "FRAG BOMB";
        case PowerupKind::kHomingMissile: return "HOMING MISSILE";
        case PowerupKind::kRcMissile:     return "WIFI RC MISSILE";
        case PowerupKind::kMineLayer:     return "STEALTH MINES x3";
        case PowerupKind::kDeathRay:      return "DEATH RAY";
        case PowerupKind::kShield:        return "ENERGY SHIELD";
        case PowerupKind::kOverdrive:     return "TURBO ENGINE";
    }
    return "CRATE";
}

const char *BattleWorld::mode_name(GameMode m) {
    switch (m) {
        case GameMode::kSoloVsLaika:   return "1P vs LAIKA (AI)";
        case GameMode::kDuel2P:        return "2P LOCAL DUEL";
        case GameMode::kChaos3P:       return "3P KEYBOARD + MOUSE";
        case GameMode::kSquadWithAi:   return "2P + LAIKA (3-WAY)";
        case GameMode::kFourTankChaos: return "4-TANK MAYHEM (1P + 3 AI)";
    }
    return "BATTLE";
}

void BattleWorld::start_match(GameMode mode, int target_score, uint64_t seed) {
    if (seed != 0) {
        rng_.reseed(seed);
    }
    active_mode_ = mode;
    selected_mode_ = mode;
    target_score_ = std::max(1, std::min(20, target_score));
    round_number_ = 0;
    match_winner_id_ = -1;

    setup_players_for_mode(mode);
    emit_sfx(SfxEvent::kUiClick, 1.1f, 0.9f);
    start_new_round();
}

void BattleWorld::return_to_menu() {
    phase_ = GamePhase::kMenu;
    projectiles_.clear();
    lasers_.clear();
    mines_.clear();
    crates_.clear();
    toasts_.clear();
    emit_sfx(SfxEvent::kUiClick, 0.85f, 0.8f);
}

void BattleWorld::toggle_pause() {
    if (phase_ == GamePhase::kPlaying || phase_ == GamePhase::kCountdown) {
        phase_before_pause_ = phase_;
        phase_ = GamePhase::kPaused;
        emit_sfx(SfxEvent::kUiClick, 0.9f, 0.7f);
    } else if (phase_ == GamePhase::kPaused) {
        phase_ = phase_before_pause_;
        emit_sfx(SfxEvent::kUiClick, 1.15f, 0.7f);
    }
}

void BattleWorld::force_next_round() {
    if (phase_ == GamePhase::kPlaying || phase_ == GamePhase::kRoundOver) {
        start_new_round();
    }
}

void BattleWorld::setup_players_for_mode(GameMode mode) {
    tanks_.clear();

    auto make_tank = [&](int id, const char *name, Rgba prim, Rgba sec, bool ai, int scheme) {
        Tank t;
        t.id = id;
        t.name = name;
        t.primary_color = prim;
        t.secondary_color = sec;
        t.is_ai = ai;
        t.control_scheme = scheme;
        tanks_.push_back(t);
    };

    const Rgba kRed    = {0.92f, 0.25f, 0.24f, 1.0f};
    const Rgba kRedDk  = {0.56f, 0.11f, 0.12f, 1.0f};
    const Rgba kBlue   = {0.22f, 0.62f, 0.96f, 1.0f};
    const Rgba kBlueDk = {0.10f, 0.32f, 0.58f, 1.0f};
    const Rgba kGreen  = {0.26f, 0.82f, 0.42f, 1.0f};
    const Rgba kGreenDk= {0.11f, 0.46f, 0.21f, 1.0f};
    const Rgba kGold   = {0.96f, 0.74f, 0.18f, 1.0f};
    const Rgba kGoldDk = {0.60f, 0.42f, 0.07f, 1.0f};

    switch (mode) {
        case GameMode::kSoloVsLaika:
            make_tank(0, "P1 RED",   kRed,  kRedDk,  false, 0);
            make_tank(1, "LAIKA AI", kGold, kGoldDk, true,  3);
            break;
        case GameMode::kDuel2P:
            make_tank(0, "P1 RED",   kRed,  kRedDk,  false, 0);
            make_tank(1, "P2 BLUE",  kBlue, kBlueDk, false, 1);
            break;
        case GameMode::kChaos3P:
            make_tank(0, "P1 RED",   kRed,   kRedDk,   false, 0);
            make_tank(1, "P2 BLUE",  kBlue,  kBlueDk,  false, 1);
            make_tank(2, "P3 GREEN", kGreen, kGreenDk, false, 2);
            break;
        case GameMode::kSquadWithAi:
            make_tank(0, "P1 RED",   kRed,  kRedDk,  false, 0);
            make_tank(1, "P2 BLUE",  kBlue, kBlueDk, false, 1);
            make_tank(2, "LAIKA AI", kGold, kGoldDk, true,  3);
            break;
        case GameMode::kFourTankChaos:
            make_tank(0, "P1 RED",    kRed,   kRedDk,   false, 0);
            make_tank(1, "LAIKA",     kGold,  kGoldDk,  true,  3);
            make_tank(2, "BELKA AI",  kBlue,  kBlueDk,  true,  3);
            make_tank(3, "STRELKA AI",kGreen, kGreenDk, true,  3);
            break;
    }
}

void BattleWorld::start_new_round() {
    ++round_number_;
    projectiles_.clear();
    crates_.clear();
    lasers_.clear();
    mines_.clear();
    skid_marks_.clear();
    particles_.clear();
    toasts_.clear();

    // Vary maze dimensions slightly each round for classic Tank Trouble variety!
    static const int kGridPresets[4][2] = {
        {10, 6},
        {11, 7},
        {9,  6},
        {12, 7}
    };
    int preset = rng_.range_int(0, 3);
    int cols = kGridPresets[preset][0];
    int rows = kGridPresets[preset][1];

    // Fit nicely inside 1280x760 below the 84px top HUD bar and above a 34px bottom hint bar
    float avail_w = kDesignWidth - 110.0f;
    float avail_h = kDesignHeight - 134.0f;
    float cell_sz = std::floor(std::min(avail_w / static_cast<float>(cols),
                                        avail_h / static_cast<float>(rows)));
    cell_sz = clampf(cell_sz, 74.0f, 98.0f);

    float maze_w = cell_sz * static_cast<float>(cols);
    float maze_h = cell_sz * static_cast<float>(rows);
    Vec2 origin = {
        (kDesignWidth - maze_w) * 0.5f,
        88.0f + (avail_h - maze_h) * 0.5f
    };

    maze_.generate(cols, rows, cell_sz, origin, rng_);

    // Choose maximally separated spawn cells for all tanks
    std::vector<std::pair<int, int>> chosen_cells;
    for (size_t i = 0; i < tanks_.size(); ++i) {
        int best_c = 0;
        int best_r = 0;
        int best_min_dist = -1;

        for (int attempt = 0; attempt < 40; ++attempt) {
            int c = rng_.range_int(0, cols - 1);
            int r = rng_.range_int(0, rows - 1);
            int min_d = 9999;
            for (auto &prev : chosen_cells) {
                int d = maze_.cell_distance(c, r, prev.first, prev.second);
                if (d < min_d) min_d = d;
            }
            if (chosen_cells.empty()) {
                best_c = c;
                best_r = r;
                break;
            }
            if (min_d > best_min_dist) {
                best_min_dist = min_d;
                best_c = c;
                best_r = r;
            }
        }
        chosen_cells.push_back({best_c, best_r});

        Tank &t = tanks_[i];
        t.pos = maze_.cell_center(best_c, best_r);
        t.angle = static_cast<float>(rng_.range_int(0, 3)) * (kPi * 0.5f) + rng_.range_float(-0.25f, 0.25f);
        t.turret_angle = t.angle;
        t.vel = {0.0f, 0.0f};
        t.alive = true;
        t.weapon = WeaponType::kStandard;
        t.special_ammo = 0;
        t.fire_cooldown = 0.0f;
        t.active_standard_bullets = 0;
        t.active_frag_shell_id = -1;
        t.active_rc_missile_id = -1;
        t.charging_death_ray = false;
        t.death_ray_charge = 0.0f;
        t.has_shield = false;
        t.shield_timer = 0.0f;
        t.overdrive_timer = 0.0f;
        t.recoil_offset = 0.0f;
        t.muzzle_flash = 0.0f;
        t.ai_think_timer = 0.05f * static_cast<float>(i);
        t.ai_has_waypoint = false;
        t.ai_stuck_timer = 0.0f;
        t.ai_last_pos = t.pos;
        t.ai_strafe_dir = (i % 2 == 0) ? 1.0f : -1.0f;
        t.ai_fire_hesitation = 0.2f;
    }

    // Drop 1 initial crate in a middle cell to invite early contested fights!
    crate_spawn_timer_ = 3.8f;
    spawn_random_crate();

    round_settling_ = false;
    sudden_death_timer_ = 0.0f;
    phase_ = GamePhase::kCountdown;
    phase_timer_ = 1.15f;
    round_banner_title_ = "ROUND " + std::to_string(round_number_);
    round_banner_subtitle_ = "READY... FIGHT!";
}

void BattleWorld::step(float dt, const std::array<PlayerInput, 3> &inputs) {
    dt = clampf(dt, 0.0f, 0.05f);

    if (screen_shake_ > 0.0f) {
        screen_shake_ = std::max(0.0f, screen_shake_ - dt * 28.0f);
    }

    if (phase_ == GamePhase::kMenu || phase_ == GamePhase::kPaused) {
        return;
    }

    update_effects(dt);

    if (phase_ == GamePhase::kCountdown) {
        phase_timer_ -= dt;
        // Let players rotate turrets slightly or rev treads during countdown
        for (Tank &t : tanks_) {
            if (!t.is_ai && t.control_scheme >= 0 && t.control_scheme < 3) {
                const PlayerInput &in = inputs[static_cast<size_t>(t.control_scheme)];
                if (in.use_mouse_aim) {
                    Vec2 d = in.mouse_world - t.pos;
                    if (d.length_sq() > 9.0f) {
                        t.turret_angle = std::atan2(d.y, d.x);
                    }
                } else {
                    t.angle = wrap_angle(t.angle + in.turn * kTankTurnSpeed * 0.45f * dt);
                    t.turret_angle = t.angle;
                }
            }
        }
        if (phase_timer_ <= 0.0f) {
            phase_ = GamePhase::kPlaying;
            emit_sfx(SfxEvent::kUiClick, 1.35f, 0.85f);
        }
        return;
    }

    if (phase_ == GamePhase::kRoundOver) {
        // Keep simulating leftover bullets & particles during round-over banner for authentic Tank Trouble chaos
        update_projectiles(dt);
        update_mines(dt);
        phase_timer_ -= dt;
        if (phase_timer_ <= 0.0f) {
            // Check if someone reached target_score_
            int top_score = -1;
            int top_id = -1;
            int ties = 0;
            for (const Tank &t : tanks_) {
                if (t.score > top_score) {
                    top_score = t.score;
                    top_id = t.id;
                    ties = 1;
                } else if (t.score == top_score) {
                    ++ties;
                }
            }
            if (top_score >= target_score_ && ties == 1) {
                match_winner_id_ = top_id;
                phase_ = GamePhase::kMatchOver;
                for (const Tank &t : tanks_) {
                    if (t.id == top_id) {
                        round_banner_title_ = t.name + " WINS THE MATCH!";
                        round_banner_subtitle_ = "PRESS SPACE / ENTER FOR REMATCH  |  ESC FOR MENU";
                    }
                }
                emit_sfx(SfxEvent::kRoundWin, 1.15f, 1.0f);
            } else {
                start_new_round();
            }
        }
        return;
    }

    if (phase_ == GamePhase::kMatchOver) {
        return;
    }

    // GamePhase::kPlaying
    for (Tank &t : tanks_) {
        if (!t.alive) continue;
        PlayerInput in;
        if (t.is_ai) {
            in = compute_ai_input(t, dt);
        } else if (t.control_scheme >= 0 && t.control_scheme < 3) {
            in = inputs[static_cast<size_t>(t.control_scheme)];
        }
        update_tank(t, in, dt);
    }

    resolve_tank_vs_tank_collisions();
    update_projectiles(dt);
    update_mines(dt);
    update_crates(dt);
    check_round_end_condition(dt);
}

void BattleWorld::update_tank(Tank &tank, const PlayerInput &input, float dt) {
    if (tank.fire_cooldown > 0.0f) tank.fire_cooldown = std::max(0.0f, tank.fire_cooldown - dt);
    if (tank.recoil_offset > 0.0f) tank.recoil_offset = std::max(0.0f, tank.recoil_offset - dt * 24.0f);
    if (tank.muzzle_flash > 0.0f) tank.muzzle_flash = std::max(0.0f, tank.muzzle_flash - dt * 12.0f);

    if (tank.shield_timer > 0.0f) {
        tank.shield_timer -= dt;
        if (tank.shield_timer <= 0.0f) {
            tank.has_shield = false;
            tank.shield_timer = 0.0f;
        }
    }
    if (tank.overdrive_timer > 0.0f) {
        tank.overdrive_timer = std::max(0.0f, tank.overdrive_timer - dt);
    }

    // Check if tank is currently steering an active WiFi RC Missile!
    // In Tank Trouble 2, while piloting an RC missile, the tank parks in place and steers the missile.
    Projectile *rc_missile = nullptr;
    if (tank.active_rc_missile_id != -1) {
        for (Projectile &p : projectiles_) {
            if (p.alive && p.id == tank.active_rc_missile_id) {
                rc_missile = &p;
                break;
            }
        }
        if (!rc_missile) {
            tank.active_rc_missile_id = -1;
        }
    }

    if (rc_missile) {
        tank.vel = {0.0f, 0.0f};
        float missile_speed = rc_missile->vel.length();
        float cur_ang = std::atan2(rc_missile->vel.y, rc_missile->vel.x);
        if (input.use_mouse_aim) {
            Vec2 to_m = input.mouse_world - rc_missile->pos;
            if (to_m.length_sq() > 16.0f) {
                float diff = wrap_angle(std::atan2(to_m.y, to_m.x) - cur_ang);
                cur_ang = wrap_angle(cur_ang + clampf(diff, -5.8f * dt, 5.8f * dt));
            }
        } else {
            cur_ang = wrap_angle(cur_ang + input.turn * 5.2f * dt);
        }
        rc_missile->vel = Vec2::from_angle(cur_ang) * missile_speed;
        return;
    }

    float speed_mult = (tank.overdrive_timer > 0.0f) ? 1.38f : 1.0f;
    if (tank.charging_death_ray) {
        speed_mult *= 0.35f; // Heavy beam charge slows chassis
    }

    float throttle = clampf(input.throttle, -1.0f, 1.0f);
    float turn = clampf(input.turn, -1.0f, 1.0f);

    if (input.use_mouse_aim) {
        Vec2 to_mouse = input.mouse_world - tank.pos;
        float dist = to_mouse.length();
        if (dist > 4.0f) {
            float target_angle = std::atan2(to_mouse.y, to_mouse.x);
            tank.turret_angle = target_angle;
            float diff = wrap_angle(target_angle - tank.angle);
            float max_step = kTankTurnSpeed * 1.25f * speed_mult * dt;
            tank.angle = wrap_angle(tank.angle + clampf(diff, -max_step, max_step));
            if (input.mouse_drive && dist > 26.0f) {
                throttle = clampf((dist - 26.0f) / 70.0f, 0.0f, 1.0f);
                if (std::fabs(diff) > 1.2f) throttle *= 0.35f;
            }
        }
    } else {
        tank.angle = wrap_angle(tank.angle + turn * kTankTurnSpeed * speed_mult * dt);
        tank.turret_angle = tank.angle;
    }

    float move_spd = (throttle >= 0.0f ? kTankMoveSpeed : kTankReverseSpeed) * speed_mult;
    Vec2 forward = Vec2::from_angle(tank.angle);
    Vec2 prev_pos = tank.pos;
    tank.vel = forward * (throttle * move_spd);
    tank.pos += tank.vel * dt;

    maze_.resolve_circle_collision(tank.pos, tank.radius);

    // Track tread animation & subtle skid marks
    float moved = (tank.pos - prev_pos).length();
    tank.tread_anim += moved * 0.25f + std::fabs(turn) * dt * 8.0f;
    tank.skid_accum += moved;
    if (tank.skid_accum > 13.0f) {
        tank.skid_accum = 0.0f;
        Vec2 perp = {-forward.y, forward.x};
        for (float side : {-1.0f, 1.0f}) {
            Vec2 tread_pt = tank.pos - forward * 8.0f + perp * (side * 10.5f);
            SkidMark sm;
            sm.a = tread_pt - forward * 4.5f;
            sm.b = tread_pt + forward * 2.5f;
            sm.alpha = (tank.overdrive_timer > 0.0f) ? 0.36f : 0.19f;
            sm.life = 4.5f;
            skid_marks_.push_back(sm);
            if (skid_marks_.size() > 260) {
                skid_marks_.erase(skid_marks_.begin(), skid_marks_.begin() + 40);
            }
        }
    }

    handle_tank_fire(tank, input, dt);
}

void BattleWorld::handle_tank_fire(Tank &tank, const PlayerInput &input, float dt) {
    // Handle DeathRay charge-up
    if (tank.charging_death_ray) {
        tank.death_ray_charge += dt;
        if (tank.death_ray_charge >= 0.52f) {
            tank.charging_death_ray = false;
            tank.death_ray_charge = 0.0f;
            fire_death_ray(tank);
            tank.special_ammo -= 1;
            if (tank.special_ammo <= 0) {
                tank.weapon = WeaponType::kStandard;
            }
        }
        return;
    }

    // Check if an active FragShell belongs to this tank so pressing fire again mid-flight detonates it!
    if (input.fire_pressed && tank.active_frag_shell_id != -1) {
        for (Projectile &p : projectiles_) {
            if (p.alive && p.id == tank.active_frag_shell_id) {
                detonate_frag_shell(p);
                tank.active_frag_shell_id = -1;
                tank.fire_cooldown = 0.25f;
                return;
            }
        }
        tank.active_frag_shell_id = -1;
    }

    bool wants_fire = input.fire_pressed ||
                      (tank.weapon == WeaponType::kGatling && input.fire_held);
    if (!wants_fire || tank.fire_cooldown > 0.0f) {
        return;
    }

    Vec2 aim_dir = Vec2::from_angle(tank.turret_angle);
    // Spawn bullet safely inside/just past muzzle, checking if muzzle is pressed right up against a wall!
    float barrel_len = tank.radius + 7.5f;
    Vec2 muzzle = tank.pos + aim_dir * barrel_len;

    auto consume_special = [&]() {
        tank.special_ammo -= 1;
        if (tank.special_ammo <= 0) {
            tank.weapon = WeaponType::kStandard;
            tank.special_ammo = 0;
        }
    };

    switch (tank.weapon) {
        case WeaponType::kStandard: {
            if (tank.active_standard_bullets >= kMaxStandardBullets) {
                return;
            }
            Projectile p;
            p.id = next_entity_id_++;
            p.owner_id = tank.id;
            p.kind = ProjectileKind::kStandardBullet;
            p.radius = 4.2f;

            // If tank nose is jammed against a wall, reflect immediately so bullet bounces back (classic self-kill trap!)
            Maze::RayHit muzzle_check = maze_.cast_circle_segment(tank.pos, muzzle, p.radius);
            if (muzzle_check.hit) {
                p.pos = muzzle_check.point + muzzle_check.normal * 0.8f;
                Vec2 refl = aim_dir - muzzle_check.normal * (2.0f * aim_dir.dot(muzzle_check.normal));
                p.vel = refl.normalized() * kStandardBulletSpeed;
                p.bounces_left = kStandardBulletBounces - 1;
                p.bounce_count = 1;
                p.self_hit_grace = 0.0f; // Bounced off wall right in front of you — lethal!
            } else {
                p.pos = muzzle;
                p.vel = aim_dir * kStandardBulletSpeed;
                p.bounces_left = kStandardBulletBounces;
                p.bounce_count = 0;
                p.self_hit_grace = 0.12f;
            }
            p.prev_pos = p.pos;
            p.lifetime = kStandardBulletLife;
            p.max_lifetime = kStandardBulletLife;
            projectiles_.push_back(p);

            tank.active_standard_bullets += 1;
            tank.fire_cooldown = 0.18f;
            tank.recoil_offset = 4.5f;
            tank.muzzle_flash = 1.0f;
            emit_sfx(SfxEvent::kFireStandard, rng_.range_float(0.95f, 1.06f), 0.85f);
            break;
        }

        case WeaponType::kGatling: {
            Projectile p;
            p.id = next_entity_id_++;
            p.owner_id = tank.id;
            p.kind = ProjectileKind::kGatlingBullet;
            p.radius = 2.9f;
            float spread = rng_.range_float(-0.085f, 0.085f);
            Vec2 dir = aim_dir.rotated(spread);
            Maze::RayHit mc = maze_.cast_circle_segment(tank.pos, tank.pos + dir * barrel_len, p.radius);
            if (mc.hit) {
                p.pos = mc.point + mc.normal * 0.6f;
                Vec2 refl = dir - mc.normal * (2.0f * dir.dot(mc.normal));
                p.vel = refl.normalized() * 345.0f;
                p.bounces_left = 2;
                p.bounce_count = 1;
                p.self_hit_grace = 0.0f;
            } else {
                p.pos = tank.pos + dir * barrel_len;
                p.vel = dir * 345.0f;
                p.bounces_left = 3;
                p.self_hit_grace = 0.10f;
            }
            p.prev_pos = p.pos;
            p.lifetime = 2.6f;
            p.max_lifetime = 2.6f;
            projectiles_.push_back(p);

            tank.fire_cooldown = 0.075f;
            tank.recoil_offset = 2.6f;
            tank.muzzle_flash = 0.85f;
            emit_sfx(SfxEvent::kFireGatling, rng_.range_float(1.05f, 1.25f), 0.6f);
            consume_special();
            break;
        }

        case WeaponType::kShotgun: {
            const int pellets = 7;
            for (int i = 0; i < pellets; ++i) {
                float frac = (static_cast<float>(i) / static_cast<float>(pellets - 1)) - 0.5f;
                float ang = frac * 0.34f + rng_.range_float(-0.02f, 0.02f);
                Vec2 dir = aim_dir.rotated(ang);
                Projectile p;
                p.id = next_entity_id_++;
                p.owner_id = tank.id;
                p.kind = ProjectileKind::kShotgunPellet;
                p.radius = 3.2f;
                float spd = rng_.range_float(300.0f, 335.0f);
                Maze::RayHit mc = maze_.cast_circle_segment(tank.pos, tank.pos + dir * barrel_len, p.radius);
                if (mc.hit) {
                    p.pos = mc.point + mc.normal * 0.7f;
                    Vec2 refl = dir - mc.normal * (2.0f * dir.dot(mc.normal));
                    p.vel = refl.normalized() * spd;
                    p.bounces_left = 2;
                    p.bounce_count = 1;
                    p.self_hit_grace = 0.0f;
                } else {
                    p.pos = tank.pos + dir * barrel_len;
                    p.vel = dir * spd;
                    p.bounces_left = 3;
                    p.self_hit_grace = 0.11f;
                }
                p.prev_pos = p.pos;
                p.lifetime = 3.2f;
                p.max_lifetime = 3.2f;
                projectiles_.push_back(p);
            }
            tank.fire_cooldown = 0.48f;
            tank.recoil_offset = 7.0f;
            tank.muzzle_flash = 1.0f;
            screen_shake_ = std::max(screen_shake_, 4.5f);
            emit_sfx(SfxEvent::kFireHeavy, 0.92f, 0.95f);
            consume_special();
            break;
        }

        case WeaponType::kLaser: {
            fire_bouncing_laser(tank);
            tank.fire_cooldown = 0.35f;
            tank.recoil_offset = 3.5f;
            tank.muzzle_flash = 1.0f;
            emit_sfx(SfxEvent::kFireLaser, 1.0f, 0.95f);
            consume_special();
            break;
        }

        case WeaponType::kFragBomb: {
            Projectile p;
            p.id = next_entity_id_++;
            p.owner_id = tank.id;
            p.kind = ProjectileKind::kFragShell;
            p.radius = 6.0f;
            Maze::RayHit mc = maze_.cast_circle_segment(tank.pos, muzzle, p.radius);
            if (mc.hit) {
                p.pos = mc.point + mc.normal * 0.8f;
                Vec2 refl = aim_dir - mc.normal * (2.0f * aim_dir.dot(mc.normal));
                p.vel = refl.normalized() * 235.0f;
                p.bounces_left = 4;
                p.bounce_count = 1;
                p.self_hit_grace = 0.0f;
            } else {
                p.pos = muzzle;
                p.vel = aim_dir * 235.0f;
                p.bounces_left = 5;
                p.self_hit_grace = 0.14f;
            }
            p.prev_pos = p.pos;
            p.lifetime = 3.4f;
            p.max_lifetime = 3.4f;
            projectiles_.push_back(p);
            tank.active_frag_shell_id = p.id;

            tank.fire_cooldown = 0.22f;
            tank.recoil_offset = 6.0f;
            tank.muzzle_flash = 1.0f;
            emit_sfx(SfxEvent::kFireHeavy, 0.82f, 0.9f);
            consume_special();
            break;
        }

        case WeaponType::kHomingMissile: {
            Projectile p;
            p.id = next_entity_id_++;
            p.owner_id = tank.id;
            p.kind = ProjectileKind::kHomingMissile;
            p.radius = 5.2f;
            Maze::RayHit mc = maze_.cast_circle_segment(tank.pos, muzzle, p.radius);
            if (mc.hit) {
                p.pos = mc.point + mc.normal * 0.8f;
                Vec2 refl = aim_dir - mc.normal * (2.0f * aim_dir.dot(mc.normal));
                p.vel = refl.normalized() * 215.0f;
                p.bounces_left = 4;
                p.bounce_count = 1;
                p.self_hit_grace = 0.0f;
            } else {
                p.pos = muzzle;
                p.vel = aim_dir * 215.0f;
                p.bounces_left = 5;
                p.self_hit_grace = 0.35f; // Homing locks after 0.35s launch!
            }
            p.prev_pos = p.pos;
            p.lifetime = 8.5f;
            p.max_lifetime = 8.5f;
            projectiles_.push_back(p);

            tank.fire_cooldown = 0.55f;
            tank.recoil_offset = 5.5f;
            tank.muzzle_flash = 1.0f;
            emit_sfx(SfxEvent::kFireHeavy, 1.15f, 0.9f);
            consume_special();
            break;
        }

        case WeaponType::kRcMissile: {
            Projectile p;
            p.id = next_entity_id_++;
            p.owner_id = tank.id;
            p.kind = ProjectileKind::kRcMissile;
            p.radius = 5.4f;
            p.pos = muzzle;
            p.prev_pos = muzzle;
            p.vel = aim_dir * 238.0f;
            p.bounces_left = 4;
            p.lifetime = 6.5f;
            p.max_lifetime = 6.5f;
            p.self_hit_grace = 0.25f;
            p.smoke_color = tank.primary_color;
            projectiles_.push_back(p);

            tank.active_rc_missile_id = p.id;
            tank.fire_cooldown = 0.45f;
            tank.recoil_offset = 5.0f;
            tank.muzzle_flash = 1.0f;
            emit_sfx(SfxEvent::kFireHeavy, 1.25f, 0.9f);
            consume_special();
            break;
        }

        case WeaponType::kMineLayer: {
            Mine m;
            m.id = next_entity_id_++;
            m.owner_id = tank.id;
            m.pos = tank.pos - Vec2::from_angle(tank.angle) * (tank.radius + 8.0f);
            maze_.resolve_circle_collision(m.pos, 8.0f);
            m.arm_timer = 0.75f;
            m.lifetime = 30.0f;
            mines_.push_back(m);

            tank.fire_cooldown = 0.32f;
            emit_sfx(SfxEvent::kMinePlace, 1.0f, 0.8f);
            consume_special();
            break;
        }

        case WeaponType::kDeathRay: {
            tank.charging_death_ray = true;
            tank.death_ray_charge = 0.0f;
            emit_sfx(SfxEvent::kDeathRayCharge, 1.0f, 0.9f);
            break;
        }
    }
}

LaserSightPreview BattleWorld::compute_laser_preview(const Tank &tank) const {
    LaserSightPreview preview;
    Vec2 dir = Vec2::from_angle(tank.turret_angle);
    Vec2 cur = tank.pos + dir * (tank.radius + 6.0f);
    preview.points.push_back(cur);

    if (tank.weapon == WeaponType::kDeathRay || tank.charging_death_ray) {
        Vec2 end_pt = cur + dir * 1500.0f;
        preview.points.push_back(end_pt);
        for (const Tank &other : tanks_) {
            if (!other.alive || other.id == tank.id) continue;
            float t_hit = 1.0f;
            if (ray_hits_circle(cur, end_pt, other.pos, other.radius + 4.0f, t_hit)) {
                preview.locks_target = true;
                preview.target_hit_pos = cur + (end_pt - cur) * t_hit;
                break;
            }
        }
        return preview;
    }

    float remaining = 1250.0f;
    int max_bounces = 4;
    for (int seg = 0; seg <= max_bounces && remaining > 1.0f; ++seg) {
        Vec2 target = cur + dir * remaining;
        Maze::RayHit wall_hit = maze_.cast_circle_segment(cur, target, 1.5f);
        Vec2 seg_end = wall_hit.hit ? wall_hit.point : target;

        // Check if any tank lies earlier on this segment
        float best_tank_t = 2.0f;
        for (const Tank &other : tanks_) {
            if (!other.alive) continue;
            if (seg == 0 && other.id == tank.id) continue;
            float t_hit = 2.0f;
            if (ray_hits_circle(cur, seg_end, other.pos, other.radius, t_hit) && t_hit < best_tank_t) {
                best_tank_t = t_hit;
            }
        }

        if (best_tank_t <= 1.0f) {
            Vec2 hit_pt = cur + (seg_end - cur) * best_tank_t;
            preview.points.push_back(hit_pt);
            preview.locks_target = true;
            preview.target_hit_pos = hit_pt;
            break;
        }

        preview.points.push_back(seg_end);
        if (!wall_hit.hit) break;

        float used = (seg_end - cur).length();
        remaining -= used;
        dir = (dir - wall_hit.normal * (2.0f * dir.dot(wall_hit.normal))).normalized();
        cur = seg_end + wall_hit.normal * 0.8f;
    }
    return preview;
}

void BattleWorld::fire_bouncing_laser(Tank &tank) {
    LaserBeamEffect beam;
    beam.owner_id = tank.id;
    beam.color = {0.18f, 0.96f, 1.0f, 1.0f};
    beam.width = 5.5f;
    beam.timer = 0.34f;
    beam.max_timer = 0.34f;
    beam.wall_piercing = false;

    Vec2 dir = Vec2::from_angle(tank.turret_angle);
    Vec2 cur = tank.pos + dir * (tank.radius + 6.0f);
    beam.points.push_back(cur);

    float remaining = 1350.0f;
    int max_bounces = 4;
    for (int seg = 0; seg <= max_bounces && remaining > 1.0f; ++seg) {
        Vec2 target = cur + dir * remaining;
        Maze::RayHit wall_hit = maze_.cast_circle_segment(cur, target, 1.5f);
        Vec2 seg_end = wall_hit.hit ? wall_hit.point : target;

        int hit_tank_idx = -1;
        float best_t = 2.0f;
        for (size_t i = 0; i < tanks_.size(); ++i) {
            if (!tanks_[i].alive) continue;
            if (seg == 0 && tanks_[i].id == tank.id) continue;
            float t_hit = 2.0f;
            if (ray_hits_circle(cur, seg_end, tanks_[i].pos, tanks_[i].radius, t_hit) && t_hit < best_t) {
                best_t = t_hit;
                hit_tank_idx = static_cast<int>(i);
            }
        }

        if (hit_tank_idx != -1) {
            Vec2 hit_pt = cur + (seg_end - cur) * best_t;
            beam.points.push_back(hit_pt);
            damage_tank(tanks_[static_cast<size_t>(hit_tank_idx)], tank.id, dir, "LASER", seg);
            break;
        }

        beam.points.push_back(seg_end);
        if (!wall_hit.hit) break;

        // Spark particles at laser reflection point
        spawn_explosion(seg_end, beam.color, 6, 0.45f);
        remaining -= (seg_end - cur).length();
        dir = (dir - wall_hit.normal * (2.0f * dir.dot(wall_hit.normal))).normalized();
        cur = seg_end + wall_hit.normal * 0.8f;
    }

    screen_shake_ = std::max(screen_shake_, 5.0f);
    lasers_.push_back(std::move(beam));
}

void BattleWorld::fire_death_ray(Tank &tank) {
    Vec2 dir = Vec2::from_angle(tank.turret_angle);
    Vec2 start_pt = tank.pos + dir * (tank.radius + 6.0f);
    Vec2 end_pt = start_pt + dir * 1600.0f;

    LaserBeamEffect beam;
    beam.owner_id = tank.id;
    beam.points = {start_pt, end_pt};
    beam.color = {1.0f, 0.24f, 0.68f, 1.0f};
    beam.width = 16.0f;
    beam.timer = 0.50f;
    beam.max_timer = 0.50f;
    beam.wall_piercing = true;
    lasers_.push_back(beam);

    // Recoil pushes the firing tank backward
    tank.pos -= dir * 8.0f;
    maze_.resolve_circle_collision(tank.pos, tank.radius);
    tank.recoil_offset = 9.0f;
    screen_shake_ = std::max(screen_shake_, 11.0f);
    emit_sfx(SfxEvent::kFireLaser, 0.68f, 1.0f);

    for (Tank &other : tanks_) {
        if (!other.alive || other.id == tank.id) continue;
        float d = point_to_segment_dist(other.pos, start_pt, end_pt);
        if (d <= other.radius + 9.0f) {
            damage_tank(other, tank.id, dir, "DEATH RAY", 0);
        }
    }
}

void BattleWorld::detonate_frag_shell(Projectile &proj) {
    if (!proj.alive) return;
    proj.alive = false;
    Vec2 center = proj.pos;
    int owner = proj.owner_id;

    spawn_explosion(center, {1.0f, 0.64f, 0.16f, 1.0f}, 22, 0.9f);
    screen_shake_ = std::max(screen_shake_, 6.5f);
    emit_sfx(SfxEvent::kTankExplode, 1.35f, 0.85f);

    // Burst into 12 lethal bouncing shrapnel fragments in all directions!
    const int count = 12;
    for (int i = 0; i < count; ++i) {
        float ang = (static_cast<float>(i) / static_cast<float>(count)) * kTwoPi +
                    rng_.range_float(-0.08f, 0.08f);
        Vec2 dir = Vec2::from_angle(ang);
        Projectile frag;
        frag.id = next_entity_id_++;
        frag.owner_id = owner;
        frag.kind = ProjectileKind::kShrapnel;
        frag.pos = center + dir * 4.0f;
        maze_.resolve_circle_collision(frag.pos, 3.0f);
        frag.prev_pos = frag.pos;
        frag.vel = dir * rng_.range_float(275.0f, 330.0f);
        frag.radius = 3.1f;
        frag.bounces_left = 3;
        frag.lifetime = 1.85f;
        frag.max_lifetime = 1.85f;
        frag.self_hit_grace = 0.0f; // Classic Tank Trouble: firework shrapnel CAN kill its own shooter!
        projectiles_.push_back(frag);
    }
}

void BattleWorld::detonate_mine(Mine &mine) {
    if (!mine.alive) return;
    mine.alive = false;

    spawn_explosion(mine.pos, {1.0f, 0.45f, 0.12f, 1.0f}, 30, 1.15f);
    screen_shake_ = std::max(screen_shake_, 9.0f);
    emit_sfx(SfxEvent::kTankExplode, 1.05f, 0.95f);

    // Blast damage in radius (respecting walls unless super close)
    for (Tank &t : tanks_) {
        if (!t.alive) continue;
        Vec2 diff = t.pos - mine.pos;
        float dist = diff.length();
        if (dist <= mine.blast_radius + t.radius) {
            if (dist < 28.0f || maze_.has_line_of_sight(mine.pos, t.pos, 1.0f)) {
                damage_tank(t, mine.owner_id, diff.normalized(), "MINE", 0);
            }
        }
    }

    // Also spray 8 shrapnel shards!
    for (int i = 0; i < 8; ++i) {
        float ang = (static_cast<float>(i) / 8.0f) * kTwoPi + rng_.range_float(-0.1f, 0.1f);
        Vec2 dir = Vec2::from_angle(ang);
        Projectile frag;
        frag.id = next_entity_id_++;
        frag.owner_id = mine.owner_id;
        frag.kind = ProjectileKind::kShrapnel;
        frag.pos = mine.pos;
        frag.prev_pos = mine.pos;
        frag.vel = dir * 280.0f;
        frag.radius = 3.0f;
        frag.bounces_left = 2;
        frag.lifetime = 1.2f;
        frag.max_lifetime = 1.2f;
        frag.self_hit_grace = 0.0f;
        projectiles_.push_back(frag);
    }

    // Chain-detonate nearby mines!
    for (Mine &other : mines_) {
        if (other.alive && !other.triggered && (other.pos - mine.pos).length() < mine.blast_radius * 1.1f) {
            other.triggered = true;
            other.detonate_delay = 0.08f;
        }
    }
}

void BattleWorld::update_projectiles(float dt) {
    // Note: detonate_frag_shell appends shrapnel to projectiles_, so iterate by index over initial count
    size_t initial_count = projectiles_.size();
    for (size_t idx = 0; idx < initial_count; ++idx) {
        Projectile &p = projectiles_[idx];
        if (!p.alive) continue;

        p.prev_pos = p.pos;
        p.lifetime -= dt;
        if (p.self_hit_grace > 0.0f) {
            p.self_hit_grace = std::max(0.0f, p.self_hit_grace - dt);
        }

        if (p.lifetime <= 0.0f) {
            if (p.kind == ProjectileKind::kFragShell) {
                int shell_id = p.id;
                int owner = p.owner_id;
                detonate_frag_shell(p);
                for (Tank &t : tanks_) {
                    if (t.id == owner && t.active_frag_shell_id == shell_id) {
                        t.active_frag_shell_id = -1;
                    }
                }
            } else {
                p.alive = false;
                // Little puff when standard bullet vanishes
                spawn_explosion(p.pos, {0.75f, 0.78f, 0.82f, 0.8f}, 4, 0.25f);
            }
            continue;
        }

        // Homing missile target tracking (Tank Trouble 2: dynamically locks nearest tank, smoke matches target color!)
        if (p.kind == ProjectileKind::kHomingMissile && p.self_hit_grace <= 0.0f) {
            int nearest_id = -1;
            float best_score = 1e9f;
            Vec2 target_pos = p.pos;
            Rgba target_col = {0.75f, 0.75f, 0.75f, 1.0f};

            for (const Tank &t : tanks_) {
                if (!t.alive) continue;
                float d = (t.pos - p.pos).length();
                // Slight bias against targeting self unless self is genuinely closest!
                float effective_d = (t.id == p.owner_id) ? (d * 1.18f + 24.0f) : d;
                if (!maze_.has_line_of_sight(p.pos, t.pos, 2.0f)) {
                    effective_d += 140.0f;
                }
                if (effective_d < best_score) {
                    best_score = effective_d;
                    nearest_id = t.id;
                    // If no direct LOS, steer along BFS maze path!
                    target_pos = maze_.has_line_of_sight(p.pos, t.pos, 2.0f)
                                     ? t.pos
                                     : maze_.next_path_waypoint(p.pos, t.pos);
                    target_col = t.primary_color;
                }
            }

            p.target_tank_id = nearest_id;
            p.smoke_color = target_col;

            if (nearest_id != -1) {
                float cur_ang = std::atan2(p.vel.y, p.vel.x);
                float desired_ang = std::atan2(target_pos.y - p.pos.y, target_pos.x - p.pos.x);
                float diff = wrap_angle(desired_ang - cur_ang);
                float turn_rate = 3.85f * dt;
                cur_ang = wrap_angle(cur_ang + clampf(diff, -turn_rate, turn_rate));
                float spd = std::min(265.0f, p.vel.length() + 28.0f * dt);
                p.vel = Vec2::from_angle(cur_ang) * spd;
            }
        }

        // Emit missile exhaust smoke
        if (p.kind == ProjectileKind::kHomingMissile || p.kind == ProjectileKind::kRcMissile) {
            p.smoke_timer -= dt;
            if (p.smoke_timer <= 0.0f) {
                p.smoke_timer = 0.032f;
                Particle sm;
                sm.pos = p.pos - p.vel.normalized() * 6.0f;
                sm.vel = p.vel * -0.08f + Vec2{rng_.range_float(-14.0f, 14.0f), rng_.range_float(-14.0f, 14.0f)};
                sm.color = p.smoke_color.with_alpha(0.75f);
                sm.size = 4.5f;
                sm.life = 0.42f;
                sm.max_life = 0.42f;
                particles_.push_back(sm);
            }
        }

        // Sub-stepped continuous wall reflection + tank hit check
        float rem_dt = dt;
        for (int bounce_iter = 0; bounce_iter < 4 && rem_dt > 1e-5f && p.alive; ++bounce_iter) {
            Vec2 next_pos = p.pos + p.vel * rem_dt;
            Maze::RayHit wall_hit = maze_.cast_circle_segment(p.pos, next_pos, p.radius);
            Vec2 seg_end = wall_hit.hit ? wall_hit.point : next_pos;

            // Check tank collision along p.pos -> seg_end
            int hit_tank_idx = -1;
            float best_tank_t = 2.0f;
            for (size_t ti = 0; ti < tanks_.size(); ++ti) {
                const Tank &t = tanks_[ti];
                if (!t.alive) continue;
                if (t.id == p.owner_id && p.self_hit_grace > 0.0f && p.bounce_count == 0) continue;
                float t_hit = 2.0f;
                if (ray_hits_circle(p.pos, seg_end, t.pos, t.radius + p.radius * 0.85f, t_hit)) {
                    if (t_hit < best_tank_t) {
                        best_tank_t = t_hit;
                        hit_tank_idx = static_cast<int>(ti);
                    }
                }
            }

            if (hit_tank_idx != -1) {
                p.pos = p.pos + (seg_end - p.pos) * best_tank_t;
                if (p.kind == ProjectileKind::kFragShell) {
                    int sid = p.id;
                    int own = p.owner_id;
                    detonate_frag_shell(p);
                    for (Tank &t : tanks_) {
                        if (t.id == own && t.active_frag_shell_id == sid) t.active_frag_shell_id = -1;
                    }
                } else {
                    p.alive = false;
                    const char *tag = (p.kind == ProjectileKind::kHomingMissile) ? "HOMING" :
                                      (p.kind == ProjectileKind::kRcMissile)     ? "RC MISSILE" :
                                      (p.kind == ProjectileKind::kShrapnel)      ? "SHRAPNEL" : "BULLET";
                    damage_tank(tanks_[static_cast<size_t>(hit_tank_idx)], p.owner_id,
                                p.vel.normalized(), tag, p.bounce_count);
                }
                break;
            }

            if (wall_hit.hit) {
                p.pos = wall_hit.point + wall_hit.normal * 0.6f;
                rem_dt *= (1.0f - wall_hit.t);
                p.bounce_count += 1;
                p.self_hit_grace = 0.0f; // Once bounced off a wall, your own bullet is 100% lethal to you!

                if (p.bounces_left <= 0) {
                    if (p.kind == ProjectileKind::kFragShell) {
                        detonate_frag_shell(p);
                    } else {
                        p.alive = false;
                        spawn_explosion(p.pos, {0.85f, 0.85f, 0.85f, 0.9f}, 6, 0.35f);
                    }
                    break;
                }

                p.bounces_left -= 1;
                Vec2 n = wall_hit.normal;
                p.vel = p.vel - n * (2.0f * p.vel.dot(n));
                spawn_explosion(p.pos, {1.0f, 0.92f, 0.65f, 0.85f}, 3, 0.3f);
                emit_sfx(SfxEvent::kWallBounce, rng_.range_float(0.9f, 1.2f), 0.32f);
            } else {
                p.pos = next_pos;
                rem_dt = 0.0f;
            }
        }
    }

    // Recompute active standard bullet counts & purge dead projectiles
    projectiles_.erase(
        std::remove_if(projectiles_.begin(), projectiles_.end(),
                       [](const Projectile &p) { return !p.alive; }),
        projectiles_.end());

    for (Tank &t : tanks_) {
        t.active_standard_bullets = 0;
    }
    for (const Projectile &p : projectiles_) {
        if (p.kind == ProjectileKind::kStandardBullet) {
            for (Tank &t : tanks_) {
                if (t.id == p.owner_id) {
                    t.active_standard_bullets += 1;
                }
            }
        }
    }
}

void BattleWorld::update_mines(float dt) {
    for (Mine &m : mines_) {
        if (!m.alive) continue;
        if (m.arm_timer > 0.0f) {
            m.arm_timer = std::max(0.0f, m.arm_timer - dt);
            continue;
        }

        m.lifetime -= dt;
        if (m.lifetime <= 0.0f) {
            detonate_mine(m);
            continue;
        }

        if (m.triggered) {
            m.detonate_delay -= dt;
            if (m.detonate_delay <= 0.0f) {
                detonate_mine(m);
            }
            continue;
        }

        // Check proximity trigger (once armed, ANY tank including careless owner can trip it if they drive back onto it,
        // or enemies within trigger_radius!)
        for (const Tank &t : tanks_) {
            if (!t.alive) continue;
            float trig_r = (t.id == m.owner_id) ? (m.trigger_radius * 0.72f) : m.trigger_radius;
            if ((t.pos - m.pos).length() <= trig_r + t.radius * 0.5f) {
                m.triggered = true;
                m.detonate_delay = 0.14f;
                emit_sfx(SfxEvent::kUiClick, 1.65f, 0.7f);
                break;
            }
        }

        // Projectiles hitting an armed mine also detonate it!
        for (Projectile &p : projectiles_) {
            if (!p.alive) continue;
            if ((p.pos - m.pos).length() <= 10.0f + p.radius) {
                p.alive = false;
                detonate_mine(m);
                break;
            }
        }
    }

    mines_.erase(
        std::remove_if(mines_.begin(), mines_.end(), [](const Mine &m) { return !m.alive; }),
        mines_.end());
}

void BattleWorld::update_crates(float dt) {
    crate_spawn_timer_ -= dt;
    if (crate_spawn_timer_ <= 0.0f) {
        crate_spawn_timer_ = rng_.range_float(5.2f, 8.2f);
        if (crates_.size() < 4) {
            spawn_random_crate();
        }
    }

    for (PowerupCrate &c : crates_) {
        if (!c.active) continue;
        c.spawn_anim = std::min(1.0f, c.spawn_anim + dt * 3.5f);
        c.bob_phase += dt * 3.2f;

        for (Tank &t : tanks_) {
            if (!t.alive) continue;
            if ((t.pos - c.pos).length() <= t.radius + 14.0f) {
                c.active = false;
                emit_sfx(SfxEvent::kPickup, 1.0f, 0.9f);
                push_toast(t.pos + Vec2{0.0f, -24.0f}, powerup_name(c.kind), {1.0f, 0.94f, 0.35f, 1.0f});
                spawn_explosion(c.pos, {1.0f, 0.92f, 0.45f, 1.0f}, 10, 0.45f);

                switch (c.kind) {
                    case PowerupKind::kGatling:
                        t.weapon = WeaponType::kGatling;
                        t.special_ammo = 24;
                        break;
                    case PowerupKind::kShotgun:
                        t.weapon = WeaponType::kShotgun;
                        t.special_ammo = 2;
                        break;
                    case PowerupKind::kLaser:
                        t.weapon = WeaponType::kLaser;
                        t.special_ammo = 3;
                        break;
                    case PowerupKind::kFragBomb:
                        t.weapon = WeaponType::kFragBomb;
                        t.special_ammo = 2;
                        break;
                    case PowerupKind::kHomingMissile:
                        t.weapon = WeaponType::kHomingMissile;
                        t.special_ammo = 2;
                        break;
                    case PowerupKind::kRcMissile:
                        t.weapon = WeaponType::kRcMissile;
                        t.special_ammo = 1;
                        break;
                    case PowerupKind::kMineLayer:
                        t.weapon = WeaponType::kMineLayer;
                        t.special_ammo = 3;
                        break;
                    case PowerupKind::kDeathRay:
                        t.weapon = WeaponType::kDeathRay;
                        t.special_ammo = 1;
                        break;
                    case PowerupKind::kShield:
                        t.has_shield = true;
                        t.shield_timer = 7.5f;
                        break;
                    case PowerupKind::kOverdrive:
                        t.overdrive_timer = 7.5f;
                        break;
                }
                break;
            }
        }
    }

    crates_.erase(
        std::remove_if(crates_.begin(), crates_.end(), [](const PowerupCrate &c) { return !c.active; }),
        crates_.end());
}

void BattleWorld::update_effects(float dt) {
    for (LaserBeamEffect &b : lasers_) {
        b.timer -= dt;
    }
    lasers_.erase(
        std::remove_if(lasers_.begin(), lasers_.end(), [](const LaserBeamEffect &b) { return b.timer <= 0.0f; }),
        lasers_.end());

    for (SkidMark &s : skid_marks_) {
        s.life -= dt;
    }
    skid_marks_.erase(
        std::remove_if(skid_marks_.begin(), skid_marks_.end(), [](const SkidMark &s) { return s.life <= 0.0f; }),
        skid_marks_.end());

    for (Particle &p : particles_) {
        p.life -= dt;
        p.pos += p.vel * dt;
        p.vel *= std::max(0.0f, 1.0f - p.drag * dt);
    }
    particles_.erase(
        std::remove_if(particles_.begin(), particles_.end(), [](const Particle &p) { return p.life <= 0.0f; }),
        particles_.end());

    for (FloatingToast &ft : toasts_) {
        ft.timer -= dt;
        ft.pos.y -= 22.0f * dt;
    }
    toasts_.erase(
        std::remove_if(toasts_.begin(), toasts_.end(), [](const FloatingToast &ft) { return ft.timer <= 0.0f; }),
        toasts_.end());
}

void BattleWorld::resolve_tank_vs_tank_collisions() {
    for (size_t i = 0; i < tanks_.size(); ++i) {
        if (!tanks_[i].alive) continue;
        for (size_t j = i + 1; j < tanks_.size(); ++j) {
            if (!tanks_[j].alive) continue;
            Vec2 diff = tanks_[j].pos - tanks_[i].pos;
            float dist = diff.length();
            float min_d = tanks_[i].radius + tanks_[j].radius;
            if (dist < min_d) {
                // Turbo Overdrive ramming mechanic (inspired by Tank Trouble 2 speed collision!)
                bool i_turbo = tanks_[i].overdrive_timer > 0.0f && tanks_[i].vel.length() > 195.0f;
                bool j_turbo = tanks_[j].overdrive_timer > 0.0f && tanks_[j].vel.length() > 195.0f;
                if (i_turbo && !j_turbo) {
                    damage_tank(tanks_[j], tanks_[i].id, diff.normalized(), "TURBO RAM", 0);
                    continue;
                } else if (j_turbo && !i_turbo) {
                    damage_tank(tanks_[i], tanks_[j].id, (diff * -1.0f).normalized(), "TURBO RAM", 0);
                    continue;
                }

                Vec2 n = dist > 1e-4f ? (diff / dist) : Vec2{1.0f, 0.0f};
                float overlap = (min_d - dist) * 0.5f;
                tanks_[i].pos -= n * overlap;
                tanks_[j].pos += n * overlap;
                maze_.resolve_circle_collision(tanks_[i].pos, tanks_[i].radius);
                maze_.resolve_circle_collision(tanks_[j].pos, tanks_[j].radius);
            }
        }
    }
}

void BattleWorld::check_round_end_condition(float dt) {
    int alive_count = 0;
    int survivor_idx = -1;
    for (size_t i = 0; i < tanks_.size(); ++i) {
        if (tanks_[i].alive) {
            ++alive_count;
            survivor_idx = static_cast<int>(i);
        }
    }

    if (alive_count <= 1) {
        if (!round_settling_) {
            round_settling_ = true;
            // Authentic Tank Trouble suspense window: wait 1.25s while remaining bullets bounce!
            // If the survivor gets hit by a leftover bullet during those 1.25s, NOBODY scores (DRAW)!
            sudden_death_timer_ = 1.25f;
        } else {
            sudden_death_timer_ -= dt;
            if (alive_count == 0) {
                sudden_death_timer_ = std::min(sudden_death_timer_, 0.35f);
            }
            if (sudden_death_timer_ <= 0.0f) {
                phase_ = GamePhase::kRoundOver;
                phase_timer_ = 2.0f;
                if (alive_count == 1 && survivor_idx != -1) {
                    Tank &winner = tanks_[static_cast<size_t>(survivor_idx)];
                    winner.score += 1;
                    round_banner_title_ = winner.name + " SCORES!";
                    round_banner_subtitle_ = "SCORE " + std::to_string(winner.score) + " / " + std::to_string(target_score_);
                    emit_sfx(SfxEvent::kRoundWin, 1.0f, 0.9f);
                } else {
                    round_banner_title_ = "DOUBLE KO - DRAW!";
                    round_banner_subtitle_ = "NO POINTS AWARDED";
                    emit_sfx(SfxEvent::kUiClick, 0.72f, 0.85f);
                }
            }
        }
    }
}

bool BattleWorld::damage_tank(Tank &victim, int attacker_id, Vec2 hit_dir, const char * /*cause_tag*/, int bounce_count) {
    if (!victim.alive) return false;

    if (victim.has_shield) {
        victim.has_shield = false;
        victim.shield_timer = 0.0f;
        spawn_explosion(victim.pos, {0.25f, 0.92f, 1.0f, 1.0f}, 20, 0.8f);
        push_toast(victim.pos + Vec2{0.0f, -24.0f}, "SHIELD BLOCKED!", {0.3f, 0.95f, 1.0f, 1.0f});
        emit_sfx(SfxEvent::kShieldBreak, 1.0f, 0.95f);
        screen_shake_ = std::max(screen_shake_, 5.0f);
        return false;
    }

    victim.alive = false;
    victim.charging_death_ray = false;
    victim.active_rc_missile_id = -1;

    // Spectacular multi-layered tank explosion
    spawn_explosion(victim.pos, victim.primary_color, 34, 1.15f);
    spawn_explosion(victim.pos, {1.0f, 0.76f, 0.22f, 1.0f}, 22, 0.95f);
    screen_shake_ = std::max(screen_shake_, 11.5f);
    emit_sfx(SfxEvent::kTankExplode, rng_.range_float(0.92f, 1.08f), 1.0f);

    if (attacker_id == victim.id) {
        victim.self_kills += 1;
        push_toast(victim.pos + Vec2{0.0f, -20.0f}, "SELF DESTRUCT!", {1.0f, 0.42f, 0.42f, 1.0f});
    } else {
        for (Tank &t : tanks_) {
            if (t.id == attacker_id) {
                t.kills += 1;
                if (bounce_count >= 3) {
                    push_toast(victim.pos + Vec2{0.0f, -22.0f},
                               "TRICK SHOT x" + std::to_string(bounce_count) + "!",
                               {1.0f, 0.88f, 0.25f, 1.0f});
                } else if (!t.alive) {
                    push_toast(victim.pos + Vec2{0.0f, -22.0f}, "FROM THE GRAVE!", {0.85f, 0.55f, 1.0f, 1.0f});
                }
                break;
            }
        }
    }
    (void)hit_dir;
    return true;
}

void BattleWorld::spawn_explosion(Vec2 pos, Rgba base_color, int count, float speed_scale) {
    for (int i = 0; i < count; ++i) {
        float ang = rng_.range_float(0.0f, kTwoPi);
        float spd = rng_.range_float(35.0f, 240.0f) * speed_scale;
        Particle p;
        p.pos = pos + Vec2::from_angle(ang) * rng_.range_float(0.0f, 6.0f);
        p.vel = Vec2::from_angle(ang) * spd;
        p.color = (i % 3 == 0) ? base_color.lightened(0.45f) : base_color;
        p.size = rng_.range_float(3.0f, 7.5f);
        p.life = rng_.range_float(0.25f, 0.72f);
        p.max_life = p.life;
        p.drag = rng_.range_float(2.2f, 4.5f);
        p.additive = (i % 2 == 0);
        particles_.push_back(p);
    }
}

void BattleWorld::push_toast(Vec2 pos, const std::string &text, Rgba color) {
    FloatingToast ft;
    ft.pos = pos;
    ft.text = text;
    ft.color = color;
    ft.timer = 1.35f;
    ft.max_timer = 1.35f;
    toasts_.push_back(ft);
}

void BattleWorld::emit_sfx(SfxEvent ev, float pitch, float vol) {
    sfx_queue_.push_back({ev, pitch, vol});
}

std::vector<SfxTrigger> BattleWorld::consume_sfx_triggers() {
    std::vector<SfxTrigger> out;
    out.swap(sfx_queue_);
    return out;
}

void BattleWorld::spawn_random_crate() {
    for (int attempt = 0; attempt < 25; ++attempt) {
        int c = rng_.range_int(0, maze_.cols() - 1);
        int r = rng_.range_int(0, maze_.rows() - 1);
        Vec2 pos = maze_.cell_center(c, r);

        bool too_close = false;
        for (const Tank &t : tanks_) {
            if (t.alive && (t.pos - pos).length() < 68.0f) {
                too_close = true;
                break;
            }
        }
        for (const PowerupCrate &cr : crates_) {
            if (cr.active && (cr.pos - pos).length() < 55.0f) {
                too_close = true;
                break;
            }
        }
        if (too_close) continue;

        PowerupCrate crate;
        crate.id = next_entity_id_++;
        crate.pos = pos;
        crate.angle = rng_.range_float(-0.22f, 0.22f);
        crate.kind = static_cast<PowerupKind>(rng_.range_int(0, 9));
        crate.spawn_anim = 0.0f;
        crate.bob_phase = rng_.range_float(0.0f, kTwoPi);
        crate.active = true;
        crates_.push_back(crate);
        return;
    }
}

void BattleWorld::debug_spawn_crate(Vec2 pos, PowerupKind kind) {
    PowerupCrate crate;
    crate.id = next_entity_id_++;
    crate.pos = pos;
    crate.kind = kind;
    crate.spawn_anim = 1.0f;
    crate.active = true;
    crates_.push_back(crate);
}

void BattleWorld::debug_give_weapon(int tank_idx, WeaponType w, int ammo) {
    if (tank_idx >= 0 && static_cast<size_t>(tank_idx) < tanks_.size()) {
        tanks_[static_cast<size_t>(tank_idx)].weapon = w;
        tanks_[static_cast<size_t>(tank_idx)].special_ammo = ammo;
    }
}

bool BattleWorld::simulate_ricochet_hit(Vec2 muzzle, Vec2 dir, int shooter_id,
                                        float max_dist, int max_bounces, int &out_hit_tank) const {
    out_hit_tank = -1;
    Vec2 cur = muzzle;
    float rem = max_dist;
    for (int seg = 0; seg <= max_bounces && rem > 2.0f; ++seg) {
        Vec2 target = cur + dir * rem;
        Maze::RayHit wh = maze_.cast_circle_segment(cur, target, 4.0f);
        Vec2 seg_end = wh.hit ? wh.point : target;

        int hit_id = -1;
        float best_t = 2.0f;
        for (const Tank &t : tanks_) {
            if (!t.alive) continue;
            if (seg == 0 && t.id == shooter_id) continue;
            float th = 2.0f;
            if (ray_hits_circle(cur, seg_end, t.pos, t.radius + 2.0f, th) && th < best_t) {
                best_t = th;
                hit_id = t.id;
            }
        }

        if (hit_id != -1) {
            out_hit_tank = hit_id;
            return hit_id != shooter_id; // Returns true only if it hits an ENEMY and not self!
        }

        if (!wh.hit) break;
        rem -= (seg_end - cur).length();
        dir = (dir - wh.normal * (2.0f * dir.dot(wh.normal))).normalized();
        cur = seg_end + wh.normal * 0.8f;
    }
    return false;
}

PlayerInput BattleWorld::compute_ai_input(Tank &ai, float dt) {
    PlayerInput out;

    // If piloting RC missile, steer missile straight toward closest living enemy!
    if (ai.active_rc_missile_id != -1) {
        for (const Projectile &p : projectiles_) {
            if (p.alive && p.id == ai.active_rc_missile_id) {
                const Tank *best_enemy = nullptr;
                float best_d = 1e9f;
                for (const Tank &t : tanks_) {
                    if (!t.alive || t.id == ai.id) continue;
                    float d = (t.pos - p.pos).length();
                    if (d < best_d) { best_d = d; best_enemy = &t; }
                }
                if (best_enemy) {
                    Vec2 goal = maze_.has_line_of_sight(p.pos, best_enemy->pos, 3.0f)
                                    ? best_enemy->pos
                                    : maze_.next_path_waypoint(p.pos, best_enemy->pos);
                    float diff = wrap_angle(std::atan2(goal.y - p.pos.y, goal.x - p.pos.x) -
                                            std::atan2(p.vel.y, p.vel.x));
                    out.turn = clampf(diff * 3.0f, -1.0f, 1.0f);
                }
                return out;
            }
        }
    }

    // If AI has an airborne FragShell and it's near an enemy (and safe from self), detonate!
    if (ai.active_frag_shell_id != -1) {
        for (const Projectile &p : projectiles_) {
            if (p.alive && p.id == ai.active_frag_shell_id) {
                float self_d = (p.pos - ai.pos).length();
                if (self_d > 95.0f) {
                    for (const Tank &t : tanks_) {
                        if (t.alive && t.id != ai.id && (t.pos - p.pos).length() < 85.0f) {
                            out.fire_pressed = true;
                            return out;
                        }
                    }
                }
            }
        }
    }

    // 1. Find nearest enemy & tempting nearby crate
    const Tank *nearest_enemy = nullptr;
    float enemy_dist = 1e9f;
    for (const Tank &t : tanks_) {
        if (!t.alive || t.id == ai.id) continue;
        float d = (t.pos - ai.pos).length();
        if (d < enemy_dist) {
            enemy_dist = d;
            nearest_enemy = &t;
        }
    }
    if (!nearest_enemy) return out;

    // 2. Priority #1: Bullet evasion! Check incoming projectiles heading toward `ai.pos`
    Vec2 dodge_vec = {0.0f, 0.0f};
    bool urgent_dodge = false;
    for (const Projectile &p : projectiles_) {
        if (!p.alive) continue;
        Vec2 to_ai = ai.pos - p.pos;
        float dist = to_ai.length();
        if (dist > 220.0f) continue;

        Vec2 vdir = p.vel.normalized();
        float proj_along = to_ai.dot(vdir);
        if (proj_along > -12.0f && proj_along < 210.0f) {
            Vec2 perp_offset = to_ai - vdir * proj_along;
            float miss_dist = perp_offset.length();
            if (miss_dist < ai.radius + p.radius + 26.0f) {
                Vec2 side = miss_dist > 1.0f ? perp_offset.normalized() : Vec2{-vdir.y, vdir.x};
                float weight = (230.0f - dist) / 230.0f;
                dodge_vec += side * (weight * 2.2f);
                urgent_dodge = true;
            }
        }
    }

    // Also avoid armed mines!
    for (const Mine &m : mines_) {
        if (!m.alive) continue;
        Vec2 away = ai.pos - m.pos;
        float d = away.length();
        if (d < 68.0f && d > 1e-3f) {
            dodge_vec += away.normalized() * 2.0f;
            urgent_dodge = true;
        }
    }

    // 3. Navigation goal: pick up nearby crate if unarmed, or navigate via BFS toward enemy
    Vec2 nav_goal = nearest_enemy->pos;
    if (ai.weapon == WeaponType::kStandard && !crates_.empty()) {
        float best_crate_d = 280.0f;
        for (const PowerupCrate &c : crates_) {
            if (!c.active) continue;
            float d = (c.pos - ai.pos).length();
            if (d < best_crate_d) {
                best_crate_d = d;
                nav_goal = c.pos;
            }
        }
    }

    bool has_los_to_enemy = maze_.has_line_of_sight(ai.pos, nearest_enemy->pos, 6.0f);

    Vec2 desired_move_dir;
    if (urgent_dodge && dodge_vec.length_sq() > 0.04f) {
        desired_move_dir = dodge_vec.normalized();
    } else if (has_los_to_enemy && enemy_dist < 190.0f && nav_goal.x == nearest_enemy->pos.x) {
        // Tactical strafe so AI doesn't suicidally kiss the opponent
        Vec2 to_e = (nearest_enemy->pos - ai.pos).normalized();
        Vec2 strafe = Vec2{-to_e.y, to_e.x} * ai.ai_strafe_dir;
        if (enemy_dist < 110.0f) {
            desired_move_dir = (strafe - to_e * 0.65f).normalized();
        } else {
            desired_move_dir = (strafe + to_e * 0.35f).normalized();
        }
    } else {
        Vec2 wp = maze_.next_path_waypoint(ai.pos, nav_goal);
        desired_move_dir = (wp - ai.pos).normalized();
    }

    // Unstick logic if tank hasn't moved for 0.6s
    if ((ai.pos - ai.ai_last_pos).length() < 4.0f) {
        ai.ai_stuck_timer += dt;
    } else {
        ai.ai_stuck_timer = 0.0f;
        ai.ai_last_pos = ai.pos;
    }
    if (ai.ai_stuck_timer > 0.55f) {
        ai.ai_strafe_dir = -ai.ai_strafe_dir;
        out.throttle = -0.85f;
        out.turn = ai.ai_strafe_dir;
        if (ai.ai_stuck_timer > 1.05f) ai.ai_stuck_timer = 0.0f;
        return out;
    }

    // 4. Aiming & Ricochet Trick-Shot Solver!
    // Check if our current forward barrel (or small turn toward enemy / wall bounce) can score a clean hit
    if (ai.ai_fire_hesitation > 0.0f) {
        ai.ai_fire_hesitation -= dt;
    }

    Vec2 forward = Vec2::from_angle(ai.angle);
    Vec2 muzzle = ai.pos + forward * (ai.radius + 8.0f);

    if (ai.weapon == WeaponType::kMineLayer) {
        // Drop mines when moving through corridors near enemies
        if (enemy_dist < 260.0f && ai.fire_cooldown <= 0.0f) {
            out.fire_pressed = true;
        }
    } else if (ai.weapon == WeaponType::kDeathRay) {
        // DeathRay pierces walls! Aim straight at nearest enemy!
        float target_ang = std::atan2(nearest_enemy->pos.y - ai.pos.y, nearest_enemy->pos.x - ai.pos.x);
        float diff = wrap_angle(target_ang - ai.angle);
        out.turn = clampf(diff * 3.5f, -1.0f, 1.0f);
        out.throttle = 0.25f;
        if (std::fabs(diff) < 0.09f) {
            out.fire_pressed = true;
        }
        return out;
    }

    // Scan candidate angles around enemy LOS and 1-2 bounce bank shots
    int max_bounces_scan = (ai_difficulty_ >= 2) ? 3 : (ai_difficulty_ == 1 ? 2 : 1);
    int hit_tank_id = -1;
    bool current_aim_hits_enemy = simulate_ricochet_hit(muzzle, forward, ai.id, 680.0f, max_bounces_scan, hit_tank_id);
    bool current_aim_hits_self = (hit_tank_id == ai.id);

    if (current_aim_hits_enemy && !current_aim_hits_self && ai.ai_fire_hesitation <= 0.0f) {
        out.fire_pressed = true;
        out.fire_held = true;
        ai.ai_fire_hesitation = (ai_difficulty_ == 0) ? 0.55f : (ai_difficulty_ == 1 ? 0.24f : 0.11f);
    }

    // Decide steering: if in LOS or close, blend aim angle; otherwise steer along desired_move_dir
    float goal_angle = std::atan2(desired_move_dir.y, desired_move_dir.x);
    if (has_los_to_enemy && !urgent_dodge) {
        // Lead target slightly
        Vec2 lead_pos = nearest_enemy->pos + nearest_enemy->vel * (enemy_dist / kStandardBulletSpeed) * 0.55f;
        goal_angle = std::atan2(lead_pos.y - ai.pos.y, lead_pos.x - ai.pos.x);
    } else if (!urgent_dodge && ai_difficulty_ >= 1 && enemy_dist < 420.0f) {
        // Probe 12 angles to discover a sneaky bank shot around a corner!
        for (int k = 0; k < 12; ++k) {
            float probe_ang = ai.angle + (static_cast<float>(k) - 5.5f) * 0.22f;
            Vec2 pdir = Vec2::from_angle(probe_ang);
            int hid = -1;
            if (simulate_ricochet_hit(ai.pos + pdir * (ai.radius + 8.0f), pdir, ai.id, 560.0f, max_bounces_scan, hid)) {
                goal_angle = probe_ang;
                break;
            }
        }
    }

    float ang_diff = wrap_angle(goal_angle - ai.angle);
    // Tanks can reverse if target direction is nearly behind them during urgent dodge!
    if (urgent_dodge && std::fabs(ang_diff) > 1.95f) {
        float rev_diff = wrap_angle(goal_angle - (ai.angle + kPi));
        out.turn = clampf(rev_diff * 3.2f, -1.0f, 1.0f);
        out.throttle = -1.0f;
    } else {
        out.turn = clampf(ang_diff * 3.2f, -1.0f, 1.0f);
        if (has_los_to_enemy && !urgent_dodge && enemy_dist < 220.0f && std::fabs(ang_diff) > 0.25f) {
            out.throttle = 0.25f; // Pivot quickly to line up shot
        } else {
            out.throttle = (std::fabs(ang_diff) < 1.15f) ? 0.92f : 0.35f;
        }
    }

    return out;
}

} // namespace tank_trouble
