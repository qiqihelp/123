#pragma once

#include "sim/battle_world.h"
#include "sim/net_protocol.h"
#include "sim/synth_audio.h"

#include <godot_cpp/classes/audio_stream_generator.hpp>
#include <godot_cpp/classes/audio_stream_generator_playback.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/classes/packet_peer_udp.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include <array>
#include <string>
#include <vector>

namespace godot {

// Main root Godot C++ node for Tank Trouble (坦克动荡).
// 100% C++ (.so GDExtension), zero GDScript!
// Features:
//  - Classic 1P-4P Local & AI Arena + 10 Powerup Weapons + Procedural Synth Audio
//  - UDP Online / Wi-Fi LAN Multiplayer (Host Room + Auto-Discovery + Direct IP:Port Connect)
//  - Password-Protected Assist Menu ("小凯很简单ks") with 12+ Assist Features & Instant Arsenal
//  - Super Auto-Battle God-Bot with 3 Mobile Hardware Compute Tiers (Eco / Balanced / Ultra)
class TankTroubleGame : public Node2D {
    GDCLASS(TankTroubleGame, Node2D);

protected:
    static void _bind_methods();

public:
    TankTroubleGame();
    ~TankTroubleGame() override;

    void _ready() override;
    void _process(double p_delta) override;
    void _input(const Ref<InputEvent> &p_event) override;
    void _draw() override;

    void set_target_score(int p_score);
    int get_target_score() const;

    void set_default_mode(int p_mode);
    int get_default_mode() const;

    void set_ai_difficulty(int p_diff);
    int get_ai_difficulty() const;

    void set_sound_enabled(bool p_enabled);
    bool is_sound_enabled() const;

    void start_game(int p_mode);
    void back_to_menu();

private:
    enum class NetRole : int {
        kOffline = 0,
        kHost = 1,
        kClient = 2
    };

    struct RemoteClientPeer {
        bool active = false;
        std::string ip;
        uint16_t port = 0;
        uint8_t slot = 1;
        uint32_t last_seq = 0;
        uint32_t last_client_ms = 0;
        double last_recv_time = 0.0;
        tank_trouble::PlayerInput latest_input{};
        bool pending_fire_press = false;
    };

    struct TouchStick {
        int finger_id = -1;
        tank_trouble::Vec2 origin = {0.0f, 0.0f};
        tank_trouble::Vec2 current = {0.0f, 0.0f};
    };

    tank_trouble::BattleWorld world_;
    tank_trouble::SynthAudio synth_;

    AudioStreamPlayer *audio_player_ = nullptr;
    Ref<AudioStreamGenerator> audio_gen_;
    Ref<AudioStreamGeneratorPlayback> audio_playback_;
    Ref<SystemFont> cjk_font_;
    LineEdit *pwd_line_edit_ = nullptr;
    LineEdit *ip_line_edit_ = nullptr;

    bool sound_enabled_ = true;
    bool is_mobile_or_touch_ = false;

    // Multi-touch state for Android arm64 (1P virtual stick + fire, plus 2P split-touch!)
    TouchStick p1_touch_stick_;
    int p1_fire_finger_ = -1;
    TouchStick p2_touch_stick_;
    int p2_fire_finger_ = -1;

    // Edge-detected fire triggers
    bool prev_p1_fire_ = false;
    bool prev_p2_fire_ = false;
    bool prev_p3_fire_ = false;
    int menu_cursor_ = 0;
    double ui_pulse_time_ = 0.0;

    // Online / LAN Multiplayer State
    bool net_lobby_open_ = false;
    NetRole net_role_ = NetRole::kOffline;
    Ref<PacketPeerUDP> net_socket_;
    Ref<PacketPeerUDP> beacon_socket_;
    std::string local_lan_ip_ = "127.0.0.1";
    std::string join_ip_input_ = "192.168.1.100";
    uint16_t net_game_port_ = tank_trouble::kDefaultGamePort;
    bool net_host_include_ai_ = false;
    int net_host_human_slots_ = 4;
    std::string net_status_msg_ = "选择【创建房间】或点击局域网房间自动加入";
    std::vector<tank_trouble::LanRoomBeacon> discovered_rooms_;
    std::array<RemoteClientPeer, 3> remote_peers_{}; // slots 1, 2, 3
    uint8_t client_assigned_slot_ = 1;
    bool client_connected_ = false;
    std::string connected_host_ip_;
    uint16_t connected_host_port_ = tank_trouble::kDefaultGamePort;
    uint32_t net_tx_seq_ = 1;
    uint32_t net_rx_snapshot_seq_ = 0;
    double net_beacon_timer_ = 0.0;
    double net_snapshot_timer_ = 0.0;
    double net_join_retry_timer_ = 0.0;
    int net_ping_ms_ = 0;
    double net_last_snapshot_time_ = 0.0;

    // Password-Locked Assist Menu ("辅助菜单" -> password "小凯很简单ks")
    bool assist_menu_open_ = false;
    std::string assist_pwd_buffer_;
    std::string assist_feedback_msg_ = "请输入解锁密码开启全部辅助与自动战斗机器人";
    bool assist_feedback_err_ = false;

    // Viewport-to-design coordinate mapping (responsive scaling + letterboxing)
    float view_scale_ = 1.0f;
    Vector2 view_offset_ = Vector2(0.0f, 0.0f);

    void setup_cjk_font_and_inputs();
    void update_native_line_edits();
    Ref<Font> active_ui_font() const;

    void setup_procedural_audio();
    void pump_audio_buffer();
    std::array<tank_trouble::PlayerInput, 4> poll_player_inputs() const;
    void apply_touch_stick_to_tank(const TouchStick &stick, int tank_index, tank_trouble::PlayerInput &io_input) const;
    tank_trouble::Vec2 screen_to_design(Vector2 screen_pt) const;
    Rect2 design_to_screen_rect(float x, float y, float w, float h) const;
    bool handle_pointer_tap_ui(tank_trouble::Vec2 dp);
    bool handle_assist_menu_tap(tank_trouble::Vec2 dp);
    bool handle_net_lobby_tap(tank_trouble::Vec2 dp);
    void submit_assist_password();
    void reset_touch_controls();

    // Multiplayer networking methods
    void refresh_local_ip();
    void open_net_lobby();
    void stop_networking();
    bool start_hosting_room();
    bool start_joining_room(const std::string &host_ip, uint16_t port);
    void pump_network(double dt, const tank_trouble::PlayerInput &local_p1_in);

    // Custom CanvasItem drawing helpers in design space (1280x760)
    void draw_arena_backdrop();
    void draw_maze_walls();
    void draw_skid_marks();
    void draw_mines();
    void draw_crates();
    void draw_tanks_and_lasers();
    void draw_assist_esp_overlays(const Ref<Font> &font);
    void draw_single_tank(const tank_trouble::Tank &t);
    void draw_projectiles();
    void draw_particles_and_toasts(const Ref<Font> &font);
    void draw_top_hud(const Ref<Font> &font);
    void draw_mobile_touch_hud(const Ref<Font> &font);
    void draw_round_banner(const Ref<Font> &font);
    void draw_menu_overlay(const Ref<Font> &font);
    void draw_pause_overlay(const Ref<Font> &font);
    void draw_net_lobby_overlay(const Ref<Font> &font);
    void draw_assist_menu_overlay(const Ref<Font> &font);
    void draw_crate_icon(tank_trouble::Vec2 center, tank_trouble::PowerupKind kind, float scale);

    static Color to_gd_color(const tank_trouble::Rgba &c) {
        return Color(c.r, c.g, c.b, c.a);
    }
    static Vector2 to_gd_vec(const tank_trouble::Vec2 &v) {
        return Vector2(v.x, v.y);
    }
};

} // namespace godot
