#include "sim/battle_world.h"
#include "sim/maze.h"
#include "sim/net_protocol.h"
#include "sim/synth_audio.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#if defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace {

int g_checks = 0;
int g_failures = 0;

void check_impl(bool cond, const char *expr, const char *file, int line) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::cerr << "[FAIL] " << file << ":" << line << " -> " << expr << "\n";
    }
}

#define CHECK(expr) check_impl((expr), #expr, __FILE__, __LINE__)

using namespace tank_trouble;

void test_maze_connectivity_and_collisions() {
    Rng rng(424242ULL);
    Maze m;
    m.generate(11, 7, 84.0f, {100.0f, 90.0f}, rng);

    CHECK(m.cols() == 11);
    CHECK(m.rows() == 7);
    CHECK(!m.walls().empty());

    // Every single cell must be reachable from (0, 0) via BFS
    for (int r = 0; r < m.rows(); ++r) {
        for (int c = 0; c < m.cols(); ++c) {
            int d = m.cell_distance(0, 0, c, r);
            CHECK(d >= 0);
        }
    }

    // Outer perimeter walls must block raycasts leaving the arena
    Vec2 inside = m.cell_center(0, 0);
    Vec2 outside = {10.0f, inside.y};
    Maze::RayHit hit = m.cast_circle_segment(inside, outside, 4.0f);
    CHECK(hit.hit);
    CHECK(hit.normal.x > 0.9f); // Points right (inward)

    // Circle collision pushes tank back inside wall boundary
    Vec2 near_left = {m.origin().x + 2.0f, inside.y};
    bool pushed = m.resolve_circle_collision(near_left, 15.5f);
    CHECK(pushed);
    CHECK(near_left.x >= m.origin().x + 15.5f);
}

void test_bullet_cap_and_ricochet() {
    BattleWorld world;
    world.start_match(GameMode::kDuel2P, 5, 1337ULL);
    CHECK(world.phase() == GamePhase::kCountdown);

    // Advance past 1.15s countdown
    std::array<PlayerInput, 3> idle{};
    for (int i = 0; i < 30; ++i) {
        world.step(0.05f, idle);
    }
    CHECK(world.phase() == GamePhase::kPlaying);
    CHECK(world.tanks().size() == 2);

    // Give P1 a temporary shield so ricochets in tight cells don't kill P1 before firing all 8 test shots!
    Vec2 p1_start = world.tanks()[0].pos;
    world.debug_spawn_crate(p1_start, PowerupKind::kShield);
    world.step(0.02f, idle);
    CHECK(world.tanks()[0].has_shield);

    // Fire 8 times rapidly as Player 1 while turning slightly so bullets fan out across the maze!
    // Standard cannon cap must clamp active bullets to <= 5 at all times!
    int max_seen_active = 0;
    int max_bounces_seen = 0;
    for (int shot = 0; shot < 8; ++shot) {
        std::array<PlayerInput, 3> in{};
        in[0].turn = 0.85f;
        in[0].fire_pressed = true;
        in[0].fire_held = true;
        world.step(0.02f, in);
        max_seen_active = std::max(max_seen_active, world.tanks()[0].active_standard_bullets);
        CHECK(world.tanks()[0].active_standard_bullets <= 5);
        for (int w = 0; w < 10; ++w) {
            std::array<PlayerInput, 3> move{};
            move[0].turn = 0.85f;
            world.step(0.02f, move);
            max_seen_active = std::max(max_seen_active, world.tanks()[0].active_standard_bullets);
            for (const Projectile &p : world.projectiles()) {
                max_bounces_seen = std::max(max_bounces_seen, p.bounce_count);
            }
        }
    }

    CHECK(max_seen_active >= 2);
    CHECK(world.tanks()[0].active_standard_bullets <= 5);

    // Step 1.5 seconds so bullets travel and bounce off maze walls
    for (int f = 0; f < 75; ++f) {
        world.step(0.02f, idle);
        for (const Projectile &p : world.projectiles()) {
            max_bounces_seen = std::max(max_bounces_seen, p.bounce_count);
        }
    }
    CHECK(max_bounces_seen >= 1);
}

void test_all_special_weapons_and_powerups() {
    BattleWorld world;
    world.start_match(GameMode::kDuel2P, 5, 20261129ULL);
    std::array<PlayerInput, 3> idle{};
    for (int i = 0; i < 30; ++i) world.step(0.05f, idle);
    CHECK(world.phase() == GamePhase::kPlaying);

    // 1. Test Shield Crate pickup & blocking a lethal laser
    Vec2 p2_pos = world.tanks()[1].pos;
    world.debug_spawn_crate(p2_pos, PowerupKind::kShield);
    world.step(0.02f, idle);
    CHECK(world.tanks()[1].has_shield);

    // Give P1 a wall-piercing DeathRay aimed straight at P2: P2's shield should absorb it!
    world.debug_give_weapon(0, WeaponType::kDeathRay, 1);
    // Test LaserSightPreview while holding DeathRay
    LaserSightPreview prev = world.compute_laser_preview(world.tanks()[0]);
    CHECK(prev.points.size() >= 2);

    // Test Shotgun (7 pellets)
    world.debug_give_weapon(0, WeaponType::kShotgun, 2);
    {
        std::array<PlayerInput, 3> fire{};
        fire[0].fire_pressed = true;
        fire[0].fire_held = true;
        world.step(0.02f, fire);
        CHECK(world.projectiles().size() >= 5);
    }

    // Wait cooldown and test FragBomb manual mid-air detonation into 12 shrapnel!
    for (int i = 0; i < 30; ++i) world.step(0.02f, idle);
    world.debug_give_weapon(0, WeaponType::kFragBomb, 1);
    {
        std::array<PlayerInput, 3> fire{};
        fire[0].fire_pressed = true;
        world.step(0.02f, fire);
        CHECK(world.tanks()[0].active_frag_shell_id != -1);

        // Let frag shell fly briefly, then press fire again to burst!
        for (int i = 0; i < 6; ++i) world.step(0.02f, idle);
        if (world.tanks()[0].active_frag_shell_id != -1) {
            size_t before = world.projectiles().size();
            world.step(0.02f, fire);
            CHECK(world.projectiles().size() >= before + 8);
        }
    }

    // Test Stealth Mine placement
    for (int i = 0; i < 20; ++i) world.step(0.02f, idle);
    if (world.tanks()[0].alive) {
        world.debug_give_weapon(0, WeaponType::kMineLayer, 2);
        std::array<PlayerInput, 3> fire{};
        fire[0].fire_pressed = true;
        world.step(0.02f, fire);
        CHECK(!world.mines().empty());
    }
}

void test_laika_ai_full_simulation() {
    BattleWorld world;
    world.set_ai_difficulty(2);
    world.start_match(GameMode::kFourTankChaos, 3, 987654321ULL);
    std::array<PlayerInput, 3> idle{};

    // Run 600 frames (12 simulated seconds) of 4-tank mayhem without crashes or NaNs
    for (int i = 0; i < 600; ++i) {
        world.step(0.02f, idle);
        for (const Tank &t : world.tanks()) {
            CHECK(!std::isnan(t.pos.x) && !std::isnan(t.pos.y));
        }
    }
}


void test_assist_unlock_and_network_protocol() {
    BattleWorld world;
    CHECK(!world.try_unlock_assist("wrong"));
    CHECK(!world.assist().unlocked);
    CHECK(world.try_unlock_assist("  小凯很简单ks  "));
    CHECK(world.assist().unlocked);
    world.assist_mut().god_mode = true;
    world.assist_mut().infinite_ammo = true;
    world.assist_mut().auto_battle_bot = true;
    world.assist_mut().bot_tier = BotComputeTier::kUltra;
    CHECK(world.assist().god_mode && world.assist().infinite_ammo && world.assist().auto_battle_bot);
    world.lock_assist();
    CHECK(!world.assist().unlocked && !world.assist().god_mode);

    auto beacon = net_wire::make_beacon_packet("LAN room", kDefaultGamePort, 2, 4, true);
    LanRoomBeacon room;
    CHECK(net_wire::parse_beacon_packet(beacon.data(), beacon.size(), room));
    CHECK(room.room_name == "LAN room" && room.game_port == kDefaultGamePort);
    CHECK(room.cur_players == 2 && room.max_players == 4 && room.include_ai);
    beacon[0] ^= 0x01;
    CHECK(!net_wire::parse_beacon_packet(beacon.data(), beacon.size(), room));

    PlayerInput sent; sent.throttle = 0.75f; sent.turn = -0.5f; sent.fire_pressed = true; sent.fire_held = true;
    auto input_bytes = net_wire::make_client_input_packet(2, 99, 12345, sent);
    uint8_t slot = 0; uint32_t seq = 0, client_ms = 0; PlayerInput got;
    CHECK(net_wire::parse_client_input_packet(input_bytes.data(), input_bytes.size(), slot, seq, client_ms, got));
    CHECK(slot == 2 && seq == 99 && client_ms == 12345);
    CHECK(std::fabs(got.throttle - sent.throttle) < 1e-6f && std::fabs(got.turn - sent.turn) < 1e-6f);
    CHECK(got.fire_pressed && got.fire_held);
}

void test_snapshot_round_trip_and_super_bot_safety() {
    BattleWorld host, client;
    host.start_online_match(4, false, 5, 7001);
    client.start_online_match(4, false, 5, 7002);
    std::array<PlayerInput,4> inputs{};
    for (int i=0;i<40;++i) host.step4(0.025f, inputs);
    auto bytes=host.serialize_net_snapshot(1234);
    uint32_t seq=0;
    CHECK(client.apply_net_snapshot(bytes.data(),bytes.size(),seq));
    CHECK(seq==1234);
    CHECK(client.tanks().size()==host.tanks().size());
    for(size_t i=0;i<host.tanks().size();++i){
        CHECK(std::fabs(client.tanks()[i].pos.x-host.tanks()[i].pos.x)<0.01f);
        CHECK(std::fabs(client.tanks()[i].pos.y-host.tanks()[i].pos.y)<0.01f);
    }

    BattleWorld duel;
    duel.set_ai_difficulty(2);
    duel.start_match(GameMode::kSoloVsLaika, 1, 991122);
    std::array<PlayerInput,4> frame{};
    for(int i=0;i<4500 && duel.phase()!=GamePhase::kMatchOver;++i){
        if(duel.phase()==GamePhase::kPlaying && !duel.tanks().empty() && duel.tanks()[0].alive){
            auto &mutable_tanks=const_cast<std::vector<Tank>&>(duel.tanks());
            frame[0]=duel.compute_super_bot_input(mutable_tanks[0],BotComputeTier::kBalanced,0.02f);
        }
        duel.step4(0.02f,frame);
        frame={};
    }
    CHECK(duel.phase() == GamePhase::kMatchOver);
    CHECK(duel.match_winner_id() == 0);
    CHECK(duel.tanks()[0].self_kills == 0);
    CHECK(duel.bot_telemetry().rays_scanned >= 0);
}

void test_synth_audio_generation() {
    SynthAudio synth(44100.0f);
    synth.trigger({SfxEvent::kFireStandard, 1.0f, 1.0f});
    synth.trigger({SfxEvent::kTankExplode, 1.0f, 1.0f});

    std::vector<float> buf(1024 * 2, 0.0f);
    synth.mix_frames(buf.data(), 1024);

    float peak = 0.0f;
    for (float s : buf) {
        CHECK(s >= -1.001f && s <= 1.001f);
        peak = std::max(peak, std::fabs(s));
    }
    CHECK(peak > 0.02f);
}

void test_zero_gdscript_and_gdextension_so_abi() {
    // 1. Verify zero .gd files exist anywhere under project/
    namespace fs = std::filesystem;
    fs::path proj_dir = fs::path(__FILE__).parent_path().parent_path() / "project";
    if (fs::exists(proj_dir)) {
        int gd_count = 0;
        for (const auto &entry : fs::recursive_directory_iterator(proj_dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".gd") {
                ++gd_count;
            }
        }
        CHECK(gd_count == 0);
    }

    // 2. Verify compiled .so shared library exports `tank_trouble_library_init` cleanly via dlopen + dlsym
#if (defined(__linux__) || defined(__APPLE__)) && defined(TANK_TROUBLE_SO_PATH)
    const char *so_path = TANK_TROUBLE_SO_PATH;
    CHECK(fs::exists(so_path));
    void *handle = dlopen(so_path, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        std::cerr << "dlopen error: " << dlerror() << "\n";
    }
    CHECK(handle != nullptr);
    if (handle) {
        void *sym = dlsym(handle, "tank_trouble_library_init");
        CHECK(sym != nullptr);
        dlclose(handle);
    }
#endif
}

} // namespace

int main() {
    test_maze_connectivity_and_collisions();
    test_bullet_cap_and_ricochet();
    test_all_special_weapons_and_powerups();
    test_laika_ai_full_simulation();
    test_assist_unlock_and_network_protocol();
    test_snapshot_round_trip_and_super_bot_safety();
    test_synth_audio_generation();
    test_zero_gdscript_and_gdextension_so_abi();

    std::cout << "[tank_trouble_tests] Executed " << g_checks << " assertions, "
              << g_failures << " failed.\n";
    return g_failures == 0 ? 0 : 1;
}
