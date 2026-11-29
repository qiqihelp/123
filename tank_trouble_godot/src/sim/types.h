#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace tank_trouble {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float px, float py) : x(px), y(py) {}

    Vec2 operator+(const Vec2 &o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2 &o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    Vec2 operator/(float s) const { return {x / s, y / s}; }
    Vec2 &operator+=(const Vec2 &o) { x += o.x; y += o.y; return *this; }
    Vec2 &operator-=(const Vec2 &o) { x -= o.x; y -= o.y; return *this; }
    Vec2 &operator*=(float s) { x *= s; y *= s; return *this; }

    float length_sq() const { return x * x + y * y; }
    float length() const { return std::sqrt(length_sq()); }
    Vec2 normalized() const {
        float len = length();
        return len > 1e-6f ? Vec2{x / len, y / len} : Vec2{1.0f, 0.0f};
    }
    float dot(const Vec2 &o) const { return x * o.x + y * o.y; }
    float cross(const Vec2 &o) const { return x * o.y - y * o.x; }
    Vec2 rotated(float rad) const {
        float c = std::cos(rad);
        float s = std::sin(rad);
        return {x * c - y * s, x * s + y * c};
    }
    static Vec2 from_angle(float rad) {
        return {std::cos(rad), std::sin(rad)};
    }
};

inline float wrap_angle(float a) {
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

struct Rgba {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    constexpr Rgba() = default;
    constexpr Rgba(float pr, float pg, float pb, float pa = 1.0f)
        : r(pr), g(pg), b(pb), a(pa) {}

    Rgba with_alpha(float na) const { return {r, g, b, na}; }
    Rgba darkened(float factor) const {
        return {r * (1.0f - factor), g * (1.0f - factor), b * (1.0f - factor), a};
    }
    Rgba lightened(float factor) const {
        return {
            r + (1.0f - r) * factor,
            g + (1.0f - g) * factor,
            b + (1.0f - b) * factor,
            a
        };
    }
};

// Deterministic Xorshift64* RNG so simulation & tests are 100% reproducible.
class Rng {
public:
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ULL) : state_(seed ? seed : 1ULL) {}

    void reseed(uint64_t seed) { state_ = seed ? seed : 1ULL; }

    uint64_t next_u64() {
        uint64_t x = state_;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state_ = x;
        return x * 0x2545F4914F6CDD1DULL;
    }

    uint32_t next_u32() { return static_cast<uint32_t>(next_u64() >> 32); }

    int range_int(int lo, int hi_inclusive) {
        if (hi_inclusive <= lo) return lo;
        uint32_t span = static_cast<uint32_t>(hi_inclusive - lo + 1);
        return lo + static_cast<int>(next_u32() % span);
    }

    float next_float() {
        return static_cast<float>((next_u64() >> 40) * (1.0 / 16777216.0));
    }

    float range_float(float lo, float hi) {
        return lo + (hi - lo) * next_float();
    }

private:
    uint64_t state_;
};

enum class GameMode : int {
    kSoloVsLaika = 0,       // 1P vs Laika AI
    kDuel2P = 1,            // 1P vs 2P
    kChaos3P = 2,           // 1P + 2P + 3P (Mouse)
    kSquadWithAi = 3,       // 1P + 2P + Laika AI
    kFourTankChaos = 4      // 1P + 2P + 3P(Mouse) + Laika AI (or 1P + 3 AI if solo toggle)
};

enum class GamePhase : int {
    kMenu = 0,
    kCountdown = 1,
    kPlaying = 2,
    kRoundOver = 3,
    kMatchOver = 4,
    kPaused = 5
};

enum class WeaponType : int {
    kStandard = 0,     // Normal cannon: max 5 active bullets, bounces up to 7 times, 8s lifetime
    kGatling = 1,      // Machine gun (六个小圆球): rapid small bullets, 24 ammo
    kShotgun = 2,      // Scatter cannon: 2 blasts of 7 pellets in tight fan
    kLaser = 3,        // bouncing instant laser beam with live preview sightline
    kFragBomb = 4,     // Firework / Frag bomb (六芒星): press fire again or expire/hit to burst into 12 shrapnel
    kHomingMissile = 5,// Homing missile (尖刺): tracks nearest tank dynamically, colored smoke trail
    kRcMissile = 6,    // Remote-controlled missile (WiFi): tank parks & steers missile directly!
    kMineLayer = 7,    // Stealth mines (黑块): drops up to 3 mines behind tank, explodes into shrapnel
    kDeathRay = 8      // Wall-piercing super beam (三道杠): brief charge then pierces walls across arena
};

enum class PowerupKind : int {
    kGatling = 0,
    kShotgun = 1,
    kLaser = 2,
    kFragBomb = 3,
    kHomingMissile = 4,
    kRcMissile = 5,
    kMineLayer = 6,
    kDeathRay = 7,
    kShield = 8,       // Energy shield: absorbs 1 lethal hit (or 6s duration)
    kOverdrive = 9     // Turbo speed boost for 7s
};

enum class SfxEvent : int {
    kFireStandard = 0,
    kFireHeavy = 1,
    kFireLaser = 2,
    kFireGatling = 3,
    kWallBounce = 4,
    kPickup = 5,
    kShieldBreak = 6,
    kMinePlace = 7,
    kTankExplode = 8,
    kRoundWin = 9,
    kUiClick = 10,
    kDeathRayCharge = 11
};

struct SfxTrigger {
    SfxEvent event = SfxEvent::kFireStandard;
    float pitch_scale = 1.0f;
    float volume = 1.0f;
};

struct PlayerInput {
    float throttle = 0.0f;      // -1.0 reverse .. +1.0 forward
    float turn = 0.0f;          // -1.0 counter-clockwise .. +1.0 clockwise
    bool use_mouse_aim = false; // For 3P mouse mode
    Vec2 mouse_world = {0.0f, 0.0f};
    bool mouse_drive = false;   // Right-click or distance drive
    bool fire_pressed = false;  // Edge trigger
    bool fire_held = false;     // Continuous hold (for Gatling / RC / DeathRay)
};

struct WallSegment {
    Vec2 a;
    Vec2 b;
    float thickness = 6.0f;
    bool horizontal = true;
};

struct PowerupCrate {
    int id = 0;
    Vec2 pos;
    float angle = 0.0f;
    PowerupKind kind = PowerupKind::kLaser;
    float spawn_anim = 0.0f;
    float bob_phase = 0.0f;
    bool active = true;
};

enum class ProjectileKind : int {
    kStandardBullet = 0,
    kGatlingBullet = 1,
    kShotgunPellet = 2,
    kFragShell = 3,
    kShrapnel = 4,
    kHomingMissile = 5,
    kRcMissile = 6
};

struct Projectile {
    int id = 0;
    int owner_id = -1;
    ProjectileKind kind = ProjectileKind::kStandardBullet;
    Vec2 pos;
    Vec2 prev_pos;
    Vec2 vel;
    float radius = 4.2f;
    int bounces_left = 7;
    int bounce_count = 0;
    float lifetime = 8.0f;
    float max_lifetime = 8.0f;
    float self_hit_grace = 0.14f; // Prevents instant self-hit right at muzzle unless bounced
    int target_tank_id = -1;      // For Homing Missile
    Rgba smoke_color = {0.8f, 0.8f, 0.8f, 1.0f};
    float smoke_timer = 0.0f;
    bool alive = true;
};

struct LaserBeamEffect {
    int owner_id = -1;
    std::vector<Vec2> points;
    Rgba color = {0.2f, 0.95f, 1.0f, 1.0f};
    float width = 5.0f;
    float timer = 0.32f;
    float max_timer = 0.32f;
    bool wall_piercing = false;
};

struct Mine {
    int id = 0;
    int owner_id = -1;
    Vec2 pos;
    float arm_timer = 0.75f;     // Visible briefly while arming, then nearly stealth!
    float lifetime = 28.0f;
    float trigger_radius = 22.0f;
    float blast_radius = 56.0f;
    bool triggered = false;
    float detonate_delay = 0.12f;
    bool alive = true;
};

struct SkidMark {
    Vec2 a;
    Vec2 b;
    float alpha = 0.28f;
    float life = 5.5f;
};

struct Particle {
    Vec2 pos;
    Vec2 vel;
    Rgba color;
    float size = 4.0f;
    float life = 0.5f;
    float max_life = 0.5f;
    float drag = 3.0f;
    bool additive = false;
};

struct FloatingToast {
    Vec2 pos;
    std::string text;
    Rgba color;
    float timer = 1.25f;
    float max_timer = 1.25f;
};

struct Tank {
    int id = 0;
    std::string name;
    Rgba primary_color;
    Rgba secondary_color;
    bool is_ai = false;
    int control_scheme = 0; // 0: WASD+Space/Q, 1: Arrows+M/Enter, 2: Mouse, 3: AI

    Vec2 pos;
    float angle = 0.0f;
    float turret_angle = 0.0f;
    Vec2 vel = {0.0f, 0.0f};
    float radius = 15.5f;

    bool alive = true;
    int score = 0;
    int kills = 0;
    int self_kills = 0;

    WeaponType weapon = WeaponType::kStandard;
    int special_ammo = 0;
    float fire_cooldown = 0.0f;
    int active_standard_bullets = 0;
    int active_frag_shell_id = -1;
    int active_rc_missile_id = -1;

    // Death ray charging
    bool charging_death_ray = false;
    float death_ray_charge = 0.0f;

    // Buffs
    bool has_shield = false;
    float shield_timer = 0.0f;
    float overdrive_timer = 0.0f;
    float recoil_offset = 0.0f;
    float muzzle_flash = 0.0f;
    float tread_anim = 0.0f;
    float skid_accum = 0.0f;

    // AI state (Laika & friends)
    float ai_think_timer = 0.0f;
    Vec2 ai_waypoint = {0.0f, 0.0f};
    bool ai_has_waypoint = false;
    float ai_stuck_timer = 0.0f;
    Vec2 ai_last_pos = {0.0f, 0.0f};
    float ai_strafe_dir = 1.0f;
    float ai_fire_hesitation = 0.0f;
};

} // namespace tank_trouble
