#pragma once

#include "sim/battle_world.h"
#include "sim/synth_audio.h"

#include <godot_cpp/classes/audio_stream_generator.hpp>
#include <godot_cpp/classes/audio_stream_generator_playback.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/node2d.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include <map>

namespace godot {

// Main root Godot C++ node for Tank Trouble (坦克动荡).
// Zero GDScript required: Main.tscn simply instantiates TankTroubleGame as root!
// Supports Desktop (Keyboard + Mouse) AND Android arm64 (Multi-touch Joysticks + Split-screen 2P Touch!).
class TankTroubleGame : public Node2D {
    GDCLASS(TankTroubleGame, Node2D);

protected:
    static void _bind_methods();

public:
    TankTroubleGame();
    ~TankTroubleGame() override = default;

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

    // Viewport-to-design coordinate mapping (responsive scaling + letterboxing)
    float view_scale_ = 1.0f;
    Vector2 view_offset_ = Vector2(0.0f, 0.0f);

    void setup_procedural_audio();
    void pump_audio_buffer();
    std::array<tank_trouble::PlayerInput, 3> poll_player_inputs() const;
    void apply_touch_stick_to_tank(const TouchStick &stick, int tank_index, tank_trouble::PlayerInput &io_input) const;
    tank_trouble::Vec2 screen_to_design(Vector2 screen_pt) const;
    bool handle_pointer_tap_ui(tank_trouble::Vec2 dp);
    void reset_touch_controls();

    // Custom CanvasItem drawing helpers in design space (1280x760)
    void draw_arena_backdrop();
    void draw_maze_walls();
    void draw_skid_marks();
    void draw_mines();
    void draw_crates();
    void draw_tanks_and_lasers();
    void draw_single_tank(const tank_trouble::Tank &t);
    void draw_projectiles();
    void draw_particles_and_toasts(const Ref<Font> &font);
    void draw_top_hud(const Ref<Font> &font);
    void draw_mobile_touch_hud(const Ref<Font> &font);
    void draw_round_banner(const Ref<Font> &font);
    void draw_menu_overlay(const Ref<Font> &font);
    void draw_pause_overlay(const Ref<Font> &font);
    void draw_crate_icon(tank_trouble::Vec2 center, tank_trouble::PowerupKind kind, float scale);

    static Color to_gd_color(const tank_trouble::Rgba &c) {
        return Color(c.r, c.g, c.b, c.a);
    }
    static Vector2 to_gd_vec(const tank_trouble::Vec2 &v) {
        return Vector2(v.x, v.y);
    }
};

} // namespace godot
