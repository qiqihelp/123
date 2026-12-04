#include "gdext/tank_trouble_node.h"

#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/ip.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/packet_peer_udp.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_screen_drag.hpp>
#include <godot_cpp/classes/input_event_screen_touch.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace godot {

using tank_trouble::BattleWorld;
using tank_trouble::FloatingToast;
using tank_trouble::GameMode;
using tank_trouble::GamePhase;
using tank_trouble::LaserBeamEffect;
using tank_trouble::LaserSightPreview;
using tank_trouble::Mine;
using tank_trouble::Particle;
using tank_trouble::PlayerInput;
using tank_trouble::PowerupCrate;
using tank_trouble::PowerupKind;
using tank_trouble::Projectile;
using tank_trouble::ProjectileKind;
using tank_trouble::Rgba;
using tank_trouble::SfxEvent;
using tank_trouble::SkidMark;
using tank_trouble::Tank;
using tank_trouble::Vec2;
using tank_trouble::WallSegment;
using tank_trouble::WeaponType;
using tank_trouble::clampf;
using tank_trouble::wrap_angle;

void TankTroubleGame::_bind_methods() {
    ClassDB::bind_method(D_METHOD("set_target_score", "score"), &TankTroubleGame::set_target_score);
    ClassDB::bind_method(D_METHOD("get_target_score"), &TankTroubleGame::get_target_score);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "target_score", PROPERTY_HINT_RANGE, "1,15,1"),
                 "set_target_score", "get_target_score");

    ClassDB::bind_method(D_METHOD("set_default_mode", "mode"), &TankTroubleGame::set_default_mode);
    ClassDB::bind_method(D_METHOD("get_default_mode"), &TankTroubleGame::get_default_mode);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "default_mode", PROPERTY_HINT_ENUM,
                              "1P vs Laika:0,2P Local Duel:1,3P Keyboard+Mouse:2,2P + Laika:3,4-Tank Mayhem:4"),
                 "set_default_mode", "get_default_mode");

    ClassDB::bind_method(D_METHOD("set_ai_difficulty", "difficulty"), &TankTroubleGame::set_ai_difficulty);
    ClassDB::bind_method(D_METHOD("get_ai_difficulty"), &TankTroubleGame::get_ai_difficulty);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "ai_difficulty", PROPERTY_HINT_ENUM,
                              "Relaxed:0,Classic Laika:1,Ace Trickshot:2"),
                 "set_ai_difficulty", "get_ai_difficulty");

    ClassDB::bind_method(D_METHOD("set_sound_enabled", "enabled"), &TankTroubleGame::set_sound_enabled);
    ClassDB::bind_method(D_METHOD("is_sound_enabled"), &TankTroubleGame::is_sound_enabled);
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "sound_enabled"),
                 "set_sound_enabled", "is_sound_enabled");

    ClassDB::bind_method(D_METHOD("start_game", "mode"), &TankTroubleGame::start_game);
    ClassDB::bind_method(D_METHOD("back_to_menu"), &TankTroubleGame::back_to_menu);
}

TankTroubleGame::TankTroubleGame() : synth_(44100.0f) {}

void TankTroubleGame::set_target_score(int p_score) { world_.set_target_score(p_score); }
int TankTroubleGame::get_target_score() const { return world_.target_score(); }

void TankTroubleGame::set_default_mode(int p_mode) {
    int clamped = std::max(0, std::min(4, p_mode));
    world_.set_selected_mode(static_cast<GameMode>(clamped));
    menu_cursor_ = clamped;
}
int TankTroubleGame::get_default_mode() const { return static_cast<int>(world_.selected_mode()); }

void TankTroubleGame::set_ai_difficulty(int p_diff) { world_.set_ai_difficulty(p_diff); }
int TankTroubleGame::get_ai_difficulty() const { return world_.ai_difficulty(); }

void TankTroubleGame::set_sound_enabled(bool p_enabled) { sound_enabled_ = p_enabled; }
bool TankTroubleGame::is_sound_enabled() const { return sound_enabled_; }

void TankTroubleGame::start_game(int p_mode) {
    int clamped = std::max(0, std::min(5, p_mode));
    reset_touch_controls();
    if (clamped == static_cast<int>(GameMode::kOnlineLanDuel) && net_role_ == NetRole::kHost) {
        world_.start_online_match(net_host_human_slots_, net_host_include_ai_, world_.target_score());
    } else if (clamped == static_cast<int>(GameMode::kOnlineLanDuel) && net_role_ == NetRole::kClient) {
        world_.start_online_match(4, false, world_.target_score());
    } else {
        world_.start_match(static_cast<GameMode>(std::min(clamped, 4)), world_.target_score());
    }
}

void TankTroubleGame::back_to_menu() {
    reset_touch_controls();
    if (net_role_ != NetRole::kOffline) stop_networking();
    world_.return_to_menu();
}

void TankTroubleGame::reset_touch_controls() {
    p1_touch_stick_ = TouchStick{};
    p1_fire_finger_ = -1;
    p2_touch_stick_ = TouchStick{};
    p2_fire_finger_ = -1;
}

void TankTroubleGame::_ready() {
    if (Engine::get_singleton()->is_editor_hint()) {
        set_process(false);
        set_process_input(false);
        queue_redraw();
        return;
    }

    // Detect Android / iOS / touchscreen automatically so virtual controls appear seamlessly on Android arm64!
    if (OS::get_singleton()) {
        String os_name = OS::get_singleton()->get_name();
        if (os_name == "Android" || os_name == "iOS") {
            is_mobile_or_touch_ = true;
        }
    }
    if (DisplayServer::get_singleton() && DisplayServer::get_singleton()->is_touchscreen_available()) {
        is_mobile_or_touch_ = true;
    }

    set_process(true);
    set_process_input(true);
    setup_cjk_font_and_inputs();
    refresh_local_ip();
    setup_procedural_audio();
    queue_redraw();
}

void TankTroubleGame::setup_procedural_audio() {
    audio_player_ = memnew(AudioStreamPlayer);
    audio_player_->set_name("CppSynthPlayer");

    audio_gen_.instantiate();
    audio_gen_->set_mix_rate(44100.0f);
    audio_gen_->set_buffer_length(0.14f);

    audio_player_->set_stream(audio_gen_);
    add_child(audio_player_);
    audio_player_->play();

    Ref<AudioStreamPlayback> pb = audio_player_->get_stream_playback();
    if (pb.is_valid()) {
        audio_playback_ = Ref<AudioStreamGeneratorPlayback>(
            Object::cast_to<AudioStreamGeneratorPlayback>(pb.ptr()));
    }
    synth_.set_sample_rate(44100.0f);
}

void TankTroubleGame::pump_audio_buffer() {
    std::vector<tank_trouble::SfxTrigger> events = world_.consume_sfx_triggers();
    if (sound_enabled_) {
        for (const auto &ev : events) {
            synth_.trigger(ev);
        }
    } else {
        synth_.clear();
    }

    if (!audio_playback_.is_valid() && audio_player_ != nullptr) {
        if (!audio_player_->is_playing()) {
            audio_player_->play();
        }
        Ref<AudioStreamPlayback> pb = audio_player_->get_stream_playback();
        if (pb.is_valid()) {
            audio_playback_ = Ref<AudioStreamGeneratorPlayback>(
                Object::cast_to<AudioStreamGeneratorPlayback>(pb.ptr()));
        }
    }

    if (!audio_playback_.is_valid()) return;

    int avail = audio_playback_->get_frames_available();
    if (avail <= 0) return;
    avail = std::min(avail, 2048);

    std::vector<float> stereo(static_cast<size_t>(avail * 2), 0.0f);
    if (sound_enabled_) {
        synth_.mix_frames(stereo.data(), avail);
    }

    PackedVector2Array frames;
    frames.resize(avail);
    for (int i = 0; i < avail; ++i) {
        frames.set(i, Vector2(stereo[static_cast<size_t>(i * 2)],
                              stereo[static_cast<size_t>(i * 2 + 1)]));
    }
    audio_playback_->push_buffer(frames);
}

Vec2 TankTroubleGame::screen_to_design(Vector2 screen_pt) const {
    float inv = (view_scale_ > 1e-5f) ? (1.0f / view_scale_) : 1.0f;
    return {
        (static_cast<float>(screen_pt.x) - static_cast<float>(view_offset_.x)) * inv,
        (static_cast<float>(screen_pt.y) - static_cast<float>(view_offset_.y)) * inv
    };
}

void TankTroubleGame::apply_touch_stick_to_tank(const TouchStick &stick, int tank_index, PlayerInput &io_input) const {
    if (stick.finger_id == -1) return;
    const auto &tanks = world_.tanks();
    if (tank_index < 0 || static_cast<size_t>(tank_index) >= tanks.size()) return;
    const Tank &tank = tanks[static_cast<size_t>(tank_index)];
    if (!tank.alive) return;

    Vec2 delta = stick.current - stick.origin;
    float mag = delta.length();
    if (mag < 10.0f) return; // Deadzone

    // If piloting WiFi RC missile, steer missile angle toward stick direction!
    if (tank.active_rc_missile_id != -1) {
        for (const Projectile &p : world_.projectiles()) {
            if (p.alive && p.id == tank.active_rc_missile_id) {
                float cur_ang = std::atan2(p.vel.y, p.vel.x);
                float joy_ang = std::atan2(delta.y, delta.x);
                float diff = wrap_angle(joy_ang - cur_ang);
                io_input.turn = clampf(diff * 2.8f, -1.0f, 1.0f);
                return;
            }
        }
    }

    // Intuitive arcade world-space thumbstick steering:
    // Tank smoothly turns toward thumb direction and drives forward (or reverses if pulled sharply backward)!
    float joy_ang = std::atan2(delta.y, delta.x);
    float diff = wrap_angle(joy_ang - tank.angle);
    float strength = clampf((mag - 10.0f) / 52.0f, 0.0f, 1.0f);

    if (std::fabs(diff) > 2.25f) {
        // Pulling nearly opposite to facing direction -> reverse smoothly while aligning rear!
        float rev_diff = wrap_angle(joy_ang - (tank.angle + tank_trouble::kPi));
        io_input.turn = clampf(rev_diff * 2.6f, -1.0f, 1.0f);
        io_input.throttle = -strength;
    } else {
        io_input.turn = clampf(diff * 2.8f, -1.0f, 1.0f);
        io_input.throttle = strength * (std::fabs(diff) > 1.1f ? 0.35f : 1.0f);
    }
}

std::array<PlayerInput, 4> TankTroubleGame::poll_player_inputs() const {
    std::array<PlayerInput, 4> out{};
    Input *inp = Input::get_singleton();
    if (!inp) return out;

    // Player 1: WASD + Space / Q + Touch Stick #1
    PlayerInput &p1 = out[0];
    if (inp->is_physical_key_pressed(KEY_W)) p1.throttle += 1.0f;
    if (inp->is_physical_key_pressed(KEY_S)) p1.throttle -= 1.0f;
    if (inp->is_physical_key_pressed(KEY_A)) p1.turn -= 1.0f;
    if (inp->is_physical_key_pressed(KEY_D)) p1.turn += 1.0f;
    p1.fire_held = inp->is_physical_key_pressed(KEY_SPACE) ||
                   inp->is_physical_key_pressed(KEY_Q) ||
                   (p1_fire_finger_ != -1);
    apply_touch_stick_to_tank(p1_touch_stick_, 0, p1);

    // Player 2: Arrow keys + M / Enter / KP_0 + Touch Stick #2 (in 2P modes!)
    PlayerInput &p2 = out[1];
    if (inp->is_physical_key_pressed(KEY_UP))    p2.throttle += 1.0f;
    if (inp->is_physical_key_pressed(KEY_DOWN))  p2.throttle -= 1.0f;
    if (inp->is_physical_key_pressed(KEY_LEFT))  p2.turn -= 1.0f;
    if (inp->is_physical_key_pressed(KEY_RIGHT)) p2.turn += 1.0f;
    p2.fire_held = inp->is_physical_key_pressed(KEY_M) ||
                   inp->is_physical_key_pressed(KEY_ENTER) ||
                   inp->is_physical_key_pressed(KEY_KP_ENTER) ||
                   inp->is_physical_key_pressed(KEY_KP_0) ||
                   (p2_fire_finger_ != -1);
    apply_touch_stick_to_tank(p2_touch_stick_, 1, p2);

    // Player 3: Mouse tank (Desktop 3P mode)
    PlayerInput &p3 = out[2];
    if (!is_mobile_or_touch_) {
        p3.use_mouse_aim = true;
        p3.mouse_world = screen_to_design(get_viewport()->get_mouse_position());
        p3.mouse_drive = true;
        if (inp->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)) {
            p3.throttle = -1.0f;
            p3.mouse_drive = false;
        }
        p3.fire_held = inp->is_mouse_button_pressed(MOUSE_BUTTON_LEFT);
    }

    return out;
}

bool TankTroubleGame::handle_pointer_tap_ui(Vec2 mp) {
    if (assist_menu_open_) return handle_assist_menu_tap(mp);
    if (net_lobby_open_) return handle_net_lobby_tap(mp);
    if (world_.phase() == GamePhase::kMenu) {
        if (mp.y >= 615.0f && mp.y <= 660.0f) {
            if (mp.x >= 350.0f && mp.x <= 630.0f) {
                assist_menu_open_ = true; update_native_line_edits(); return true;
            }
            if (mp.x >= 640.0f && mp.x <= 930.0f) {
                open_net_lobby(); return true;
            }
        }
        for (int i = 0; i < 5; ++i) {
            float cy = 240.0f + static_cast<float>(i) * 64.0f;
            if (mp.x >= 350.0f && mp.x <= 930.0f && mp.y >= cy - 26.0f && mp.y <= cy + 26.0f) {
                menu_cursor_ = i;
                start_game(i);
                return true;
            }
        }
        if (mp.y >= 565.0f && mp.y <= 618.0f) {
            if (mp.x >= 280.0f && mp.x <= 510.0f) {
                int next_s = (world_.target_score() >= 10) ? 3 : (world_.target_score() + 2);
                world_.set_target_score(next_s);
                synth_.trigger({SfxEvent::kUiClick, 1.1f, 0.8f});
                return true;
            }
            if (mp.x >= 525.0f && mp.x <= 775.0f) {
                world_.set_ai_difficulty((world_.ai_difficulty() + 1) % 3);
                synth_.trigger({SfxEvent::kUiClick, 1.1f, 0.8f});
                return true;
            }
            if (mp.x >= 790.0f && mp.x <= 1000.0f) {
                sound_enabled_ = !sound_enabled_;
                if (sound_enabled_) synth_.trigger({SfxEvent::kUiClick, 1.2f, 0.8f});
                return true;
            }
        }
        return true;
    }

    if (world_.phase() == GamePhase::kMatchOver) {
        // Tap top-left [MENU] or anywhere on rematch banner
        if (mp.x <= 150.0f && mp.y <= 76.0f) {
            back_to_menu();
        } else {
            start_game(static_cast<int>(world_.active_mode()));
        }
        return true;
    }

    if (world_.phase() == GamePhase::kPaused) {
        // Resume button or Return to Menu button inside pause box
        if (mp.x >= 430.0f && mp.x <= 850.0f && mp.y >= 370.0f && mp.y <= 425.0f) {
            world_.toggle_pause();
            return true;
        }
        if (mp.x >= 430.0f && mp.x <= 850.0f && mp.y >= 432.0f && mp.y <= 488.0f) {
            back_to_menu();
            return true;
        }
        world_.toggle_pause();
        return true;
    }

    // Top HUD controls: NEXT, Assist Menu, Pause.
    if (mp.y <= 74.0f) {
        if (mp.x >= 88.0f && mp.x <= 142.0f) {
            assist_menu_open_ = true; update_native_line_edits(); return true;
        }
        if (mp.x >= BattleWorld::kDesignWidth - 88.0f) {
            world_.toggle_pause();
            return true;
        }
        if (mp.x <= 88.0f) {
            world_.force_next_round();
            return true;
        }
    }

    return false;
}

void TankTroubleGame::_input(const Ref<InputEvent> &p_event) {
    if (Engine::get_singleton()->is_editor_hint() || !p_event.is_valid()) return;

    // 1. Native Android Multi-Touch (InputEventScreenTouch + InputEventScreenDrag)
    Ref<InputEventScreenTouch> st = p_event;
    if (st.is_valid()) {
        is_mobile_or_touch_ = true;
        int idx = st->get_index();
        Vec2 dp = screen_to_design(st->get_position());

        if (st->is_pressed()) {
            if (handle_pointer_tap_ui(dp)) {
                return;
            }

            bool two_human_touch = (world_.active_mode() == GameMode::kDuel2P ||
                                    world_.active_mode() == GameMode::kSquadWithAi);

            if (!two_human_touch) {
                // 1P Touch layout: Left half = floating joystick, Right half = big Fire button!
                if (dp.x < BattleWorld::kDesignWidth * 0.52f && p1_touch_stick_.finger_id == -1) {
                    p1_touch_stick_.finger_id = idx;
                    p1_touch_stick_.origin = dp;
                    p1_touch_stick_.current = dp;
                } else {
                    p1_fire_finger_ = idx;
                }
            } else {
                // 2P Split-Screen Touch layout on Android tablets/phones!
                // Left half controls P1 Red (bottom-left stick, upper-left fire button)
                // Right half controls P2 Blue (bottom-right stick, upper-right fire button)
                if (dp.x < BattleWorld::kDesignWidth * 0.5f) {
                    if (dp.y > 410.0f && p1_touch_stick_.finger_id == -1) {
                        p1_touch_stick_.finger_id = idx;
                        p1_touch_stick_.origin = dp;
                        p1_touch_stick_.current = dp;
                    } else {
                        p1_fire_finger_ = idx;
                    }
                } else {
                    if (dp.y > 410.0f && p2_touch_stick_.finger_id == -1) {
                        p2_touch_stick_.finger_id = idx;
                        p2_touch_stick_.origin = dp;
                        p2_touch_stick_.current = dp;
                    } else {
                        p2_fire_finger_ = idx;
                    }
                }
            }
        } else {
            // Finger released
            if (p1_touch_stick_.finger_id == idx) p1_touch_stick_ = TouchStick{};
            if (p1_fire_finger_ == idx) p1_fire_finger_ = -1;
            if (p2_touch_stick_.finger_id == idx) p2_touch_stick_ = TouchStick{};
            if (p2_fire_finger_ == idx) p2_fire_finger_ = -1;
        }
        return;
    }

    Ref<InputEventScreenDrag> sd = p_event;
    if (sd.is_valid()) {
        int idx = sd->get_index();
        Vec2 dp = screen_to_design(sd->get_position());
        if (p1_touch_stick_.finger_id == idx) {
            Vec2 delta = dp - p1_touch_stick_.origin;
            if (delta.length() > 68.0f) {
                p1_touch_stick_.origin = dp - delta.normalized() * 68.0f;
            }
            p1_touch_stick_.current = dp;
        }
        if (p2_touch_stick_.finger_id == idx) {
            Vec2 delta = dp - p2_touch_stick_.origin;
            if (delta.length() > 68.0f) {
                p2_touch_stick_.origin = dp - delta.normalized() * 68.0f;
            }
            p2_touch_stick_.current = dp;
        }
        return;
    }

    // 2. Desktop Mouse clicks on UI
    Ref<InputEventMouseButton> mb = p_event;
    if (mb.is_valid() && mb->is_pressed() && mb->get_button_index() == MOUSE_BUTTON_LEFT) {
        Vec2 mp = screen_to_design(mb->get_position());
        if (world_.phase() != GamePhase::kPlaying || mp.y <= 74.0f) {
            if (handle_pointer_tap_ui(mp)) {
                return;
            }
        }
    }

    // 3. Physical Keyboard & Android Hardware Back Key (KEY_BACK / KEY_ESCAPE)
    Ref<InputEventKey> key = p_event;
    if (!key.is_valid() || !key->is_pressed() || key->is_echo()) return;

    Key kc = key->get_physical_keycode();
    if (kc == KEY_NONE) kc = key->get_keycode();

    if (assist_menu_open_) {
        if (kc == KEY_ESCAPE || kc == KEY_BACK) { assist_menu_open_ = false; update_native_line_edits(); }
        else if ((kc == KEY_ENTER || kc == KEY_KP_ENTER) && !world_.assist().unlocked) submit_assist_password();
        return;
    }
    if (net_lobby_open_) {
        if (kc == KEY_ESCAPE || kc == KEY_BACK) { net_lobby_open_ = false; update_native_line_edits(); }
        else if (kc == KEY_ENTER || kc == KEY_KP_ENTER) handle_net_lobby_tap({640.0f, 505.0f});
        return;
    }

    if (world_.phase() == GamePhase::kMenu) {
        if (kc == KEY_UP || kc == KEY_W) {
            menu_cursor_ = (menu_cursor_ + 4) % 5;
            world_.set_selected_mode(static_cast<GameMode>(menu_cursor_));
            synth_.trigger({SfxEvent::kUiClick, 1.05f, 0.75f});
        } else if (kc == KEY_DOWN || kc == KEY_S) {
            menu_cursor_ = (menu_cursor_ + 1) % 5;
            world_.set_selected_mode(static_cast<GameMode>(menu_cursor_));
            synth_.trigger({SfxEvent::kUiClick, 0.95f, 0.75f});
        } else if (kc == KEY_LEFT || kc == KEY_A) {
            world_.set_target_score(world_.target_score() - 1);
            synth_.trigger({SfxEvent::kUiClick, 0.9f, 0.75f});
        } else if (kc == KEY_RIGHT || kc == KEY_D) {
            world_.set_target_score(world_.target_score() + 1);
            synth_.trigger({SfxEvent::kUiClick, 1.1f, 0.75f});
        } else if (kc == KEY_TAB) {
            world_.set_ai_difficulty((world_.ai_difficulty() + 1) % 3);
            synth_.trigger({SfxEvent::kUiClick, 1.15f, 0.8f});
        } else if (kc == KEY_1 || kc == KEY_2 || kc == KEY_3 || kc == KEY_4 || kc == KEY_5) {
            int idx = static_cast<int>(kc - KEY_1);
            menu_cursor_ = idx;
            start_game(idx);
        } else if (kc == KEY_ENTER || kc == KEY_KP_ENTER || kc == KEY_SPACE) {
            start_game(menu_cursor_);
        } else if (kc == KEY_F1) {
            sound_enabled_ = !sound_enabled_;
        }
        return;
    }

    if (world_.phase() == GamePhase::kMatchOver) {
        if (kc == KEY_SPACE || kc == KEY_ENTER || kc == KEY_KP_ENTER) {
            start_game(static_cast<int>(world_.active_mode()));
        } else if (kc == KEY_ESCAPE || kc == KEY_BACK) {
            back_to_menu();
        }
        return;
    }

    if (kc == KEY_ESCAPE || kc == KEY_P || kc == KEY_BACK) {
        world_.toggle_pause();
    } else if (world_.phase() == GamePhase::kPaused && (kc == KEY_BACKSPACE || kc == KEY_Q || kc == KEY_M)) {
        back_to_menu();
    } else if (kc == KEY_R && (world_.phase() == GamePhase::kPlaying || world_.phase() == GamePhase::kRoundOver)) {
        world_.force_next_round();
    } else if (kc == KEY_F1) {
        sound_enabled_ = !sound_enabled_;
    }
}

void TankTroubleGame::_process(double p_delta) {
    if (Engine::get_singleton()->is_editor_hint()) return;

    ui_pulse_time_ += p_delta;

    Viewport *vp = get_viewport();
    if (vp) {
        Rect2 vp_rect = vp->get_visible_rect();
        float sx = static_cast<float>(vp_rect.size.x) / BattleWorld::kDesignWidth;
        float sy = static_cast<float>(vp_rect.size.y) / BattleWorld::kDesignHeight;
        view_scale_ = std::min(sx, sy);
        view_offset_ = Vector2(
            (vp_rect.size.x - BattleWorld::kDesignWidth * view_scale_) * 0.5,
            (vp_rect.size.y - BattleWorld::kDesignHeight * view_scale_) * 0.5
        );
    }

    update_native_line_edits();
    auto inputs = poll_player_inputs();
    inputs[0].fire_pressed = inputs[0].fire_held && !prev_p1_fire_;
    inputs[1].fire_pressed = inputs[1].fire_held && !prev_p2_fire_;
    inputs[2].fire_pressed = inputs[2].fire_held && !prev_p3_fire_;
    prev_p1_fire_ = inputs[0].fire_held;
    prev_p2_fire_ = inputs[1].fire_held;
    prev_p3_fire_ = inputs[2].fire_held;

    if (net_role_ != NetRole::kOffline || net_lobby_open_) {
        pump_network(p_delta, inputs[0]);
    }

    if (assist_menu_open_ && pwd_line_edit_ != nullptr) {
        String typed = pwd_line_edit_->get_text();
        assist_pwd_buffer_ = typed.utf8().get_data();
    }
    if (net_lobby_open_ && ip_line_edit_ != nullptr) {
        String typed = ip_line_edit_->get_text();
        if (!typed.is_empty()) join_ip_input_ = typed.utf8().get_data();
    }

    if (net_role_ == NetRole::kHost && world_.phase() != GamePhase::kMenu) {
        std::array<PlayerInput, 4> net_inputs{};
        net_inputs[0] = inputs[0];
        for (size_t i = 0; i < remote_peers_.size(); ++i) {
            net_inputs[i + 1] = remote_peers_[i].active ? remote_peers_[i].latest_input : PlayerInput{};
            net_inputs[i + 1].fire_pressed = remote_peers_[i].active && remote_peers_[i].pending_fire_press;
            remote_peers_[i].pending_fire_press = false;
        }
        world_.step4(static_cast<float>(p_delta), net_inputs);
    } else if (net_role_ == NetRole::kClient && client_connected_) {
        world_.step_client_visuals(static_cast<float>(p_delta));
    } else {
        if (world_.assist().auto_battle_bot && world_.phase() == GamePhase::kPlaying && !world_.tanks().empty()) {
            auto &tanks = const_cast<std::vector<Tank>&>(world_.tanks());
            if (!tanks.empty() && tanks[0].alive) inputs[0] = world_.compute_super_bot_input(tanks[0], world_.assist().bot_tier, static_cast<float>(p_delta));
        }
        world_.step4(static_cast<float>(p_delta), inputs);
    }
    pump_audio_buffer();
    queue_redraw();
}

void TankTroubleGame::_draw() {
    Ref<Font> font = active_ui_font();
    if (!font.is_valid()) font = ThemeDB::get_singleton()->get_fallback_font();

    Viewport *vp = get_viewport();
    if (vp && !Engine::get_singleton()->is_editor_hint()) {
        Rect2 vp_rect = vp->get_visible_rect();
        draw_rect(Rect2(Vector2(-2000, -2000), vp_rect.size + Vector2(4000, 4000)),
                  Color(0.07f, 0.08f, 0.10f, 1.0f), true);
    }

    Vector2 shake_vec(0.0, 0.0);
    float shk = world_.screen_shake();
    if (shk > 0.1f) {
        shake_vec.x = std::sin(ui_pulse_time_ * 67.0) * shk * 0.65;
        shake_vec.y = std::cos(ui_pulse_time_ * 53.0) * shk * 0.65;
    }

    draw_set_transform(view_offset_ + shake_vec * view_scale_, 0.0, Vector2(view_scale_, view_scale_));

    draw_arena_backdrop();
    draw_skid_marks();
    draw_mines();
    draw_crates();
    draw_maze_walls();
    draw_tanks_and_lasers();
    draw_projectiles();
    draw_assist_esp_overlays(font);
    draw_particles_and_toasts(font);

    draw_set_transform(view_offset_, 0.0, Vector2(view_scale_, view_scale_));

    if (world_.phase() == GamePhase::kMenu) {
        draw_menu_overlay(font);
    } else {
        draw_top_hud(font);
        if (is_mobile_or_touch_ &&
            (world_.phase() == GamePhase::kPlaying || world_.phase() == GamePhase::kCountdown)) {
            draw_mobile_touch_hud(font);
        }
        if (world_.phase() == GamePhase::kCountdown ||
            world_.phase() == GamePhase::kRoundOver ||
            world_.phase() == GamePhase::kMatchOver) {
            draw_round_banner(font);
        }
        if (world_.phase() == GamePhase::kPaused) {
            draw_pause_overlay(font);
        }
    }

    if (net_lobby_open_) draw_net_lobby_overlay(font);
    if (assist_menu_open_) draw_assist_menu_overlay(font);

    draw_set_transform(Vector2(0, 0), 0.0, Vector2(1, 1));
}

void TankTroubleGame::draw_arena_backdrop() {
    draw_rect(Rect2(0, 0, BattleWorld::kDesignWidth, BattleWorld::kDesignHeight),
              Color(0.11f, 0.125f, 0.155f, 1.0f), true);

    const auto &m = world_.maze();
    Rect2 floor_rect(m.origin().x, m.origin().y, m.width_px(), m.height_px());

    draw_rect(Rect2(floor_rect.position + Vector2(8, 10), floor_rect.size),
              Color(0.04f, 0.05f, 0.07f, 0.65f), true);
    draw_rect(floor_rect, Color(0.89f, 0.89f, 0.87f, 1.0f), true);

    float cs = m.cell_size();
    for (int r = 0; r < m.rows(); ++r) {
        for (int c = 0; c < m.cols(); ++c) {
            if ((r + c) % 2 == 1) {
                draw_rect(Rect2(m.origin().x + c * cs, m.origin().y + r * cs, cs, cs),
                          Color(0.855f, 0.855f, 0.835f, 1.0f), true);
            }
        }
    }
}

void TankTroubleGame::draw_maze_walls() {
    const auto &walls = world_.maze().walls();

    for (const WallSegment &w : walls) {
        Vector2 a = to_gd_vec(w.a) + Vector2(3.0f, 4.0f);
        Vector2 b = to_gd_vec(w.b) + Vector2(3.0f, 4.0f);
        draw_line(a, b, Color(0.0f, 0.0f, 0.0f, 0.22f), w.thickness + 2.0f, true);
    }

    Color wall_col(0.24f, 0.26f, 0.30f, 1.0f);
    Color wall_hi(0.38f, 0.41f, 0.46f, 1.0f);
    for (const WallSegment &w : walls) {
        Vector2 a = to_gd_vec(w.a);
        Vector2 b = to_gd_vec(w.b);
        draw_line(a, b, wall_col, w.thickness, true);
        draw_circle(a, w.thickness * 0.5f, wall_col);
        draw_circle(b, w.thickness * 0.5f, wall_col);
        draw_line(a, b, wall_hi, 2.0f, true);
    }
}

void TankTroubleGame::draw_skid_marks() {
    for (const SkidMark &s : world_.skid_marks()) {
        float fade = std::min(1.0f, s.life / 1.5f) * s.alpha;
        draw_line(to_gd_vec(s.a), to_gd_vec(s.b), Color(0.32f, 0.31f, 0.29f, fade), 3.2f);
    }
}

void TankTroubleGame::draw_mines() {
    for (const Mine &m : world_.mines()) {
        if (!m.alive) continue;
        Vector2 p = to_gd_vec(m.pos);
        float vis = (m.arm_timer > 0.0f) ? 0.85f : (m.triggered ? 1.0f : 0.14f);
        draw_circle(p, 8.5f, Color(0.16f, 0.17f, 0.19f, vis));
        Color led = m.triggered ? Color(1.0f, 0.15f, 0.15f, 1.0f)
                                : Color(0.95f, 0.28f, 0.20f, vis * 0.9f);
        draw_circle(p, 3.2f, led);
    }
}

void TankTroubleGame::draw_crate_icon(Vec2 center, PowerupKind kind, float scale) {
    Vector2 c = to_gd_vec(center);
    Color fg(0.18f, 0.20f, 0.24f, 1.0f);

    switch (kind) {
        case PowerupKind::kGatling:
            for (int i = 0; i < 6; ++i) {
                float a = static_cast<float>(i) * (tank_trouble::kTwoPi / 6.0f);
                draw_circle(c + Vector2(std::cos(a), std::sin(a)) * (5.5f * scale), 2.1f * scale, fg);
            }
            break;
        case PowerupKind::kShotgun:
            draw_line(c + Vector2(-5, 5) * scale, c + Vector2(5, -5) * scale, fg, 2.2f * scale, true);
            draw_line(c + Vector2(-5, 5) * scale, c + Vector2(6, 0) * scale, fg, 2.2f * scale, true);
            draw_line(c + Vector2(-5, 5) * scale, c + Vector2(0, -6) * scale, fg, 2.2f * scale, true);
            break;
        case PowerupKind::kLaser:
            draw_line(c + Vector2(-5, -6) * scale, c + Vector2(3, -1) * scale, Color(0.05f, 0.55f, 0.85f), 2.5f * scale, true);
            draw_line(c + Vector2(3, -1) * scale, c + Vector2(-3, 2) * scale, Color(0.05f, 0.55f, 0.85f), 2.5f * scale, true);
            draw_line(c + Vector2(-3, 2) * scale, c + Vector2(5, 6) * scale, Color(0.05f, 0.55f, 0.85f), 2.5f * scale, true);
            break;
        case PowerupKind::kFragBomb:
            for (int i = 0; i < 3; ++i) {
                float a = static_cast<float>(i) * (tank_trouble::kPi / 3.0f);
                Vector2 d(std::cos(a) * 7.0f * scale, std::sin(a) * 7.0f * scale);
                draw_line(c - d, c + d, Color(0.85f, 0.35f, 0.08f), 2.2f * scale, true);
            }
            break;
        case PowerupKind::kHomingMissile:
            draw_circle(c, 3.8f * scale, Color(0.82f, 0.18f, 0.22f));
            for (int i = 0; i < 4; ++i) {
                float a = static_cast<float>(i) * (tank_trouble::kPi * 0.5f) + 0.78f;
                draw_line(c, c + Vector2(std::cos(a), std::sin(a)) * 7.5f * scale, fg, 2.0f * scale, true);
            }
            break;
        case PowerupKind::kRcMissile:
            draw_circle(c + Vector2(0, 4) * scale, 2.0f * scale, fg);
            draw_arc(c + Vector2(0, 4) * scale, 5.0f * scale, -2.35f, -0.79f, 10, fg, 2.0f * scale, true);
            draw_arc(c + Vector2(0, 4) * scale, 8.5f * scale, -2.35f, -0.79f, 12, fg, 2.0f * scale, true);
            break;
        case PowerupKind::kMineLayer:
            draw_rect(Rect2(c - Vector2(5.5f, 5.5f) * scale, Vector2(11.0f, 11.0f) * scale), fg, true);
            draw_circle(c, 2.4f * scale, Color(0.95f, 0.25f, 0.20f));
            break;
        case PowerupKind::kDeathRay:
            for (int i = -1; i <= 1; ++i) {
                float y = static_cast<float>(i) * 4.2f * scale;
                draw_line(c + Vector2(-6.5f * scale, y), c + Vector2(6.5f * scale, y),
                          Color(0.82f, 0.12f, 0.55f), 2.5f * scale, true);
            }
            break;
        case PowerupKind::kShield:
            draw_arc(c, 6.2f * scale, 0.0f, tank_trouble::kTwoPi, 18, Color(0.08f, 0.68f, 0.85f), 2.6f * scale, true);
            break;
        case PowerupKind::kOverdrive:
            draw_line(c + Vector2(-4, -5) * scale, c + Vector2(2, 0) * scale, Color(0.85f, 0.58f, 0.04f), 2.5f * scale, true);
            draw_line(c + Vector2(2, 0) * scale, c + Vector2(-4, 5) * scale, Color(0.85f, 0.58f, 0.04f), 2.5f * scale, true);
            draw_line(c + Vector2(1, -5) * scale, c + Vector2(7, 0) * scale, Color(0.85f, 0.58f, 0.04f), 2.5f * scale, true);
            draw_line(c + Vector2(7, 0) * scale, c + Vector2(1, 5) * scale, Color(0.85f, 0.58f, 0.04f), 2.5f * scale, true);
            break;
    }
}

void TankTroubleGame::draw_crates() {
    for (const PowerupCrate &cr : world_.crates()) {
        if (!cr.active) continue;
        float pop = 0.4f + 0.6f * cr.spawn_anim;
        float bob = std::sin(cr.bob_phase) * 1.8f;
        Vec2 pos = {cr.pos.x, cr.pos.y + bob};
        float half = 12.5f * pop;

        draw_rect(Rect2(pos.x - half + 2.5f, pos.y - half + 3.5f, half * 2.0f, half * 2.0f),
                  Color(0.0f, 0.0f, 0.0f, 0.22f), true);
        draw_rect(Rect2(pos.x - half, pos.y - half, half * 2.0f, half * 2.0f),
                  Color(0.77f, 0.79f, 0.82f, 1.0f), true);
        draw_rect(Rect2(pos.x - half, pos.y - half, half * 2.0f, half * 2.0f),
                  Color(0.32f, 0.35f, 0.40f, 1.0f), false, 2.2f);

        draw_crate_icon(pos, cr.kind, pop);
    }
}

void TankTroubleGame::draw_single_tank(const Tank &t) {
    Vec2 fwd = Vec2::from_angle(t.angle);
    Vec2 right = {-fwd.y, fwd.x};

    auto xform = [&](float lx, float ly) -> Vector2 {
        Vec2 p = t.pos + fwd * lx + right * ly;
        return Vector2(p.x, p.y);
    };

    auto draw_rot_box = [&](float lx0, float ly0, float lx1, float ly1, Color col) {
        PackedVector2Array poly;
        poly.push_back(xform(lx0, ly0));
        poly.push_back(xform(lx1, ly0));
        poly.push_back(xform(lx1, ly1));
        poly.push_back(xform(lx0, ly1));
        draw_colored_polygon(poly, col);
    };

    draw_circle(to_gd_vec(t.pos) + Vector2(3.0f, 4.0f), t.radius + 1.5f, Color(0.0f, 0.0f, 0.0f, 0.26f));

    if (t.overdrive_timer > 0.0f) {
        draw_circle(to_gd_vec(t.pos - fwd * 14.0f), 8.0f, Color(1.0f, 0.78f, 0.15f, 0.55f));
    }

    Color track_col(0.18f, 0.20f, 0.23f, 1.0f);
    Color tread_notch(0.32f, 0.35f, 0.39f, 1.0f);
    draw_rot_box(-15.5f, -14.0f, 15.5f, -9.2f, track_col);
    draw_rot_box(-15.5f,  9.2f, 15.5f,  14.0f, track_col);

    float phase = std::fmod(t.tread_anim, 6.0f);
    if (phase < 0.0f) phase += 6.0f;
    for (float lx = -13.0f + phase * 0.5f; lx <= 13.5f; lx += 6.0f) {
        draw_line(xform(lx, -13.6f), xform(lx, -9.6f), tread_notch, 1.8f);
        draw_line(xform(lx,  9.6f),  xform(lx,  13.6f), tread_notch, 1.8f);
    }

    Color body = to_gd_color(t.primary_color);
    Color body_dark = to_gd_color(t.secondary_color);
    Color body_light = to_gd_color(t.primary_color.lightened(0.32f));

    draw_rot_box(-14.0f, -10.2f, 14.0f, 10.2f, body_dark);
    draw_rot_box(-12.2f, -8.6f,  12.2f, 8.6f,  body);
    draw_rot_box(6.5f, -7.5f, 11.5f, 7.5f, body_light);

    Vec2 tfwd = Vec2::from_angle(t.turret_angle);
    Vec2 tright = {-tfwd.y, tfwd.x};
    auto txform = [&](float lx, float ly) -> Vector2 {
        Vec2 p = t.pos + tfwd * lx + tright * ly;
        return Vector2(p.x, p.y);
    };

    float barrel_recoil = t.recoil_offset;
    float barrel_w = (t.weapon == WeaponType::kShotgun || t.weapon == WeaponType::kFragBomb) ? 4.6f :
                     (t.weapon == WeaponType::kDeathRay) ? 5.2f : 3.2f;
    float barrel_tip = 22.5f - barrel_recoil;

    PackedVector2Array barrel_poly;
    barrel_poly.push_back(txform(2.0f, -barrel_w));
    barrel_poly.push_back(txform(barrel_tip, -barrel_w));
    barrel_poly.push_back(txform(barrel_tip,  barrel_w));
    barrel_poly.push_back(txform(2.0f,  barrel_w));
    draw_colored_polygon(barrel_poly, body_dark);

    PackedVector2Array barrel_inner;
    barrel_inner.push_back(txform(3.0f, -(barrel_w - 1.1f)));
    barrel_inner.push_back(txform(barrel_tip - 1.2f, -(barrel_w - 1.1f)));
    barrel_inner.push_back(txform(barrel_tip - 1.2f,  (barrel_w - 1.1f)));
    barrel_inner.push_back(txform(3.0f,  (barrel_w - 1.1f)));
    draw_colored_polygon(barrel_inner, body);

    draw_circle(to_gd_vec(t.pos), 8.2f, body_dark);
    draw_circle(to_gd_vec(t.pos), 6.5f, body_light);

    if (t.muzzle_flash > 0.05f) {
        Vector2 mp = txform(barrel_tip + 4.0f, 0.0f);
        draw_circle(mp, 7.5f * t.muzzle_flash, Color(1.0f, 0.92f, 0.45f, 0.85f * t.muzzle_flash));
        draw_circle(mp, 4.0f * t.muzzle_flash, Color(1.0f, 1.0f, 1.0f, t.muzzle_flash));
    }

    if (t.charging_death_ray) {
        float prog = t.death_ray_charge / 0.52f;
        Vector2 mp = txform(barrel_tip + 3.0f, 0.0f);
        draw_circle(mp, 5.0f + prog * 9.0f, Color(1.0f, 0.22f, 0.72f, 0.75f));
        draw_circle(mp, 3.0f + prog * 4.5f, Color(1.0f, 1.0f, 1.0f, 0.95f));
    }

    if (t.has_shield) {
        float pulse = 0.65f + 0.25f * static_cast<float>(std::sin(ui_pulse_time_ * 9.0));
        draw_circle(to_gd_vec(t.pos), t.radius + 6.5f, Color(0.20f, 0.88f, 1.0f, 0.18f * pulse));
        draw_arc(to_gd_vec(t.pos), t.radius + 6.5f, 0.0f, tank_trouble::kTwoPi, 28,
                 Color(0.25f, 0.95f, 1.0f, 0.85f * pulse), 2.4f, true);
    }

    if (t.active_rc_missile_id != -1) {
        Vector2 top = to_gd_vec(t.pos) + Vector2(0, -24.0f);
        draw_arc(top, 6.0f, -2.35f, -0.79f, 10, Color(0.15f, 0.75f, 1.0f, 0.9f), 2.0f, true);
        draw_arc(top, 10.5f, -2.35f, -0.79f, 12, Color(0.15f, 0.75f, 1.0f, 0.7f), 2.0f, true);
    }
}

void TankTroubleGame::draw_tanks_and_lasers() {
    for (const Tank &t : world_.tanks()) {
        if (!t.alive) continue;
        if (t.weapon == WeaponType::kLaser || t.weapon == WeaponType::kDeathRay || t.charging_death_ray) {
            LaserSightPreview prev = world_.compute_laser_preview(t);
            Color sight_col = (t.weapon == WeaponType::kDeathRay || t.charging_death_ray)
                                  ? Color(1.0f, 0.25f, 0.70f, prev.locks_target ? 0.85f : 0.45f)
                                  : Color(0.10f, 0.72f, 0.95f, prev.locks_target ? 0.85f : 0.42f);
            for (size_t i = 0; i + 1 < prev.points.size(); ++i) {
                draw_dashed_line(to_gd_vec(prev.points[i]), to_gd_vec(prev.points[i + 1]),
                                 sight_col, prev.locks_target ? 2.6f : 1.8f, 7.0f, true, true);
            }
            if (prev.locks_target) {
                draw_circle(to_gd_vec(prev.target_hit_pos), 6.5f, sight_col);
            }
        }
    }

    for (const Tank &t : world_.tanks()) {
        if (t.alive) {
            draw_single_tank(t);
        }
    }

    for (const LaserBeamEffect &b : world_.lasers()) {
        float alpha = clampf(b.timer / b.max_timer, 0.0f, 1.0f);
        Color outer = to_gd_color(b.color.with_alpha(alpha * 0.55f));
        Color core(1.0f, 1.0f, 1.0f, alpha);
        for (size_t i = 0; i + 1 < b.points.size(); ++i) {
            Vector2 p0 = to_gd_vec(b.points[i]);
            Vector2 p1 = to_gd_vec(b.points[i + 1]);
            draw_line(p0, p1, outer, b.width * 1.9f * alpha, true);
            draw_line(p0, p1, to_gd_color(b.color.with_alpha(alpha)), b.width * alpha, true);
            draw_line(p0, p1, core, std::max(1.8f, b.width * 0.38f * alpha), true);
        }
    }
}

void TankTroubleGame::draw_projectiles() {
    for (const Projectile &p : world_.projectiles()) {
        if (!p.alive) continue;
        Vector2 pos = to_gd_vec(p.pos);

        switch (p.kind) {
            case ProjectileKind::kStandardBullet:
            case ProjectileKind::kGatlingBullet:
            case ProjectileKind::kShotgunPellet:
                draw_circle(pos + Vector2(1.2f, 1.8f), p.radius, Color(0.0f, 0.0f, 0.0f, 0.24f));
                draw_circle(pos, p.radius, Color(0.14f, 0.15f, 0.18f, 1.0f));
                draw_circle(pos + Vector2(-p.radius * 0.3f, -p.radius * 0.3f),
                            p.radius * 0.35f, Color(0.58f, 0.62f, 0.68f, 1.0f));
                break;

            case ProjectileKind::kFragShell:
                draw_circle(pos, p.radius + 1.2f, Color(0.20f, 0.15f, 0.12f, 1.0f));
                draw_circle(pos, p.radius - 0.8f, Color(0.98f, 0.52f, 0.14f, 1.0f));
                draw_circle(pos, 2.4f, Color(1.0f, 0.95f, 0.55f, 1.0f));
                break;

            case ProjectileKind::kShrapnel:
                draw_circle(pos, p.radius, Color(0.95f, 0.38f, 0.12f, 1.0f));
                break;

            case ProjectileKind::kHomingMissile:
            case ProjectileKind::kRcMissile: {
                Vec2 dir = p.vel.normalized();
                Vec2 perp = {-dir.y, dir.x};
                PackedVector2Array body;
                body.push_back(to_gd_vec(p.pos + dir * 8.5f));
                body.push_back(to_gd_vec(p.pos - dir * 6.0f + perp * 4.5f));
                body.push_back(to_gd_vec(p.pos - dir * 6.0f - perp * 4.5f));
                Color mcol = (p.kind == ProjectileKind::kRcMissile)
                                 ? Color(0.15f, 0.72f, 0.98f, 1.0f)
                                 : Color(0.92f, 0.22f, 0.24f, 1.0f);
                draw_colored_polygon(body, mcol);
                draw_circle(to_gd_vec(p.pos - dir * 6.5f), 2.8f, Color(1.0f, 0.82f, 0.25f, 0.9f));
                break;
            }
        }
    }
}

void TankTroubleGame::draw_particles_and_toasts(const Ref<Font> &font) {
    for (const Particle &pt : world_.particles()) {
        float t = clampf(pt.life / pt.max_life, 0.0f, 1.0f);
        Color c = to_gd_color(pt.color.with_alpha(pt.color.a * t));
        draw_circle(to_gd_vec(pt.pos), pt.size * (0.4f + 0.6f * t), c);
    }

    if (font.is_valid()) {
        for (const FloatingToast &ft : world_.toasts()) {
            float alpha = clampf(ft.timer / 0.45f, 0.0f, 1.0f);
            Color fg = to_gd_color(ft.color.with_alpha(alpha));
            Vector2 p(ft.pos.x - 120.0f, ft.pos.y);
            draw_string_outline(font, p, String::utf8(ft.text.c_str()),
                                HORIZONTAL_ALIGNMENT_CENTER, 240.0, 16, 4,
                                Color(0.06f, 0.07f, 0.09f, alpha));
            draw_string(font, p, String::utf8(ft.text.c_str()),
                        HORIZONTAL_ALIGNMENT_CENTER, 240.0, 16, fg);
        }
    }
}

void TankTroubleGame::draw_top_hud(const Ref<Font> &font) {
    draw_rect(Rect2(0, 0, BattleWorld::kDesignWidth, 76.0f),
              Color(0.08f, 0.095f, 0.12f, 0.96f), true);
    draw_line(Vector2(0, 76.0f), Vector2(BattleWorld::kDesignWidth, 76.0f),
              Color(0.24f, 0.28f, 0.35f, 1.0f), 2.0f);

    if (!font.is_valid()) return;

    // Top-left [SKIP] & top-right [PAUSE] touch-friendly buttons
    Rect2 skip_btn(12.0f, 14.0f, 72.0f, 48.0f);
    draw_rect(skip_btn, Color(0.15f, 0.18f, 0.24f, 1.0f), true);
    draw_rect(skip_btn, Color(0.32f, 0.38f, 0.48f, 1.0f), false, 1.5f);
    draw_string(font, Vector2(skip_btn.position.x, skip_btn.position.y + 30.0f),
                String::utf8("NEXT"), HORIZONTAL_ALIGNMENT_CENTER, skip_btn.size.x, 14,
                Color(0.84f, 0.88f, 0.94f));

    Rect2 pause_btn(BattleWorld::kDesignWidth - 84.0f, 14.0f, 72.0f, 48.0f);
    draw_rect(pause_btn, Color(0.15f, 0.18f, 0.24f, 1.0f), true);
    draw_rect(pause_btn, Color(0.32f, 0.38f, 0.48f, 1.0f), false, 1.5f);
    draw_string(font, Vector2(pause_btn.position.x, pause_btn.position.y + 30.0f),
                String::utf8("II"), HORIZONTAL_ALIGNMENT_CENTER, pause_btn.size.x, 18,
                Color(0.95f, 0.84f, 0.35f));
    Rect2 assist_btn(88.0f, 14.0f, 54.0f, 48.0f);
    draw_rect(assist_btn, Color(0.18f, 0.15f, 0.27f, 1.0f), true);
    draw_rect(assist_btn, Color(0.52f, 0.40f, 0.72f, 1.0f), false, 1.2f);
    draw_string(font, Vector2(assist_btn.position.x, assist_btn.position.y + 30.0f), String::utf8("辅"), HORIZONTAL_ALIGNMENT_CENTER, assist_btn.size.x, 16, Color(0.95f,0.9f,1.0f));

    const auto &tanks = world_.tanks();
    int n = static_cast<int>(tanks.size());
    float card_w = 236.0f;
    float gap = 14.0f;
    float total_w = n * card_w + (n - 1) * gap;
    float start_x = (BattleWorld::kDesignWidth - total_w) * 0.5f;

    for (int i = 0; i < n; ++i) {
        const Tank &t = tanks[static_cast<size_t>(i)];
        float x = start_x + i * (card_w + gap);
        Rect2 card(x, 10.0f, card_w, 56.0f);

        Color bg = t.alive ? Color(0.14f, 0.16f, 0.20f, 1.0f) : Color(0.10f, 0.11f, 0.13f, 0.7f);
        draw_rect(card, bg, true);
        Color accent = to_gd_color(t.primary_color);
        if (!t.alive) accent.a = 0.35f;
        draw_rect(Rect2(x, 10.0f, 7.0f, 56.0f), accent, true);
        draw_rect(card, accent, false, 1.6f);

        draw_string(font, Vector2(x + 15.0f, 30.0f), String::utf8(t.name.c_str()),
                    HORIZONTAL_ALIGNMENT_LEFT, 145.0, 15,
                    t.alive ? Color(0.95f, 0.96f, 0.98f) : Color(0.52f, 0.54f, 0.58f));

        std::string w_str = BattleWorld::weapon_name(t.weapon);
        if (t.weapon != WeaponType::kStandard) {
            w_str += " x" + std::to_string(t.special_ammo);
        } else {
            int rem = std::max(0, 5 - t.active_standard_bullets);
            w_str += " [" + std::to_string(rem) + "/5]";
        }
        draw_string(font, Vector2(x + 15.0f, 52.0f), String::utf8(w_str.c_str()),
                    HORIZONTAL_ALIGNMENT_LEFT, 160.0, 13,
                    (t.weapon == WeaponType::kStandard) ? Color(0.68f, 0.72f, 0.78f)
                                                        : Color(1.0f, 0.88f, 0.32f));

        std::string sc = std::to_string(t.score);
        draw_string(font, Vector2(x + card_w - 64.0f, 47.0f), String::utf8(sc.c_str()),
                    HORIZONTAL_ALIGNMENT_RIGHT, 52.0, 29, accent.lightened(0.25f));
    }

    std::string bottom_hint = (net_role_ == NetRole::kClient)
        ? (client_connected_ ? "ONLINE · RTT " + std::to_string(net_ping_ms_) + " ms · SLOT " + std::to_string(client_assigned_slot_) : "ONLINE · " + net_status_msg_)
        : (net_role_ == NetRole::kHost ? "LAN HOST · " + local_lan_ip_ + ":27182 · PLAYERS " + std::to_string(1 + static_cast<int>(std::count_if(remote_peers_.begin(), remote_peers_.end(), [](const RemoteClientPeer &p) { return p.active; })) + ((net_host_include_ai_ && net_host_human_slots_ < 4) ? 1 : 0)) :
           (is_mobile_or_touch_
            ? "ANDROID TOUCH: Drag Left Side to Steer Tank  |  Tap/Hold Right Side to FIRE!"
            : "P1: WASD + Space/Q   |   P2: Arrows + M/Enter   |   P3: Mouse + Click   |   [R] Next Maze   [ESC] Pause"));
    draw_string(font, Vector2(0.0f, BattleWorld::kDesignHeight - 10.0f),
                String::utf8(bottom_hint.c_str()),
                HORIZONTAL_ALIGNMENT_CENTER, BattleWorld::kDesignWidth, 13,
                Color(0.62f, 0.67f, 0.75f, 0.9f));
}

void TankTroubleGame::draw_mobile_touch_hud(const Ref<Font> &font) {
    bool two_human = (world_.active_mode() == GameMode::kDuel2P ||
                      world_.active_mode() == GameMode::kSquadWithAi);

    auto draw_stick_visual = [&](const TouchStick &st, Vector2 default_pos, Color col) {
        Vector2 base = (st.finger_id != -1) ? to_gd_vec(st.origin) : default_pos;
        Vector2 knob = (st.finger_id != -1) ? to_gd_vec(st.current) : default_pos;
        float alpha = (st.finger_id != -1) ? 0.52f : 0.22f;
        draw_circle(base, 58.0f, Color(0.08f, 0.10f, 0.14f, alpha * 0.75f));
        draw_arc(base, 58.0f, 0.0f, tank_trouble::kTwoPi, 32, Color(col.r, col.g, col.b, alpha), 3.0f, true);
        draw_circle(knob, 25.0f, Color(col.r, col.g, col.b, alpha + 0.18f));
    };

    auto draw_fire_pad = [&](Vector2 pos, bool pressed, Color col, const char *label) {
        float r = pressed ? 50.0f : 54.0f;
        float alpha = pressed ? 0.62f : 0.26f;
        draw_circle(pos, r, Color(col.r, col.g, col.b, alpha));
        draw_arc(pos, r, 0.0f, tank_trouble::kTwoPi, 32, Color(1.0f, 1.0f, 1.0f, alpha + 0.15f), 3.0f, true);
        if (font.is_valid()) {
            draw_string(font, pos + Vector2(-48.0f, 7.0f), String::utf8(label),
                        HORIZONTAL_ALIGNMENT_CENTER, 96.0, 17,
                        Color(1.0f, 1.0f, 1.0f, alpha + 0.3f));
        }
    };

    if (!two_human) {
        draw_stick_visual(p1_touch_stick_, Vector2(128.0f, 622.0f), Color(0.95f, 0.32f, 0.30f));
        draw_fire_pad(Vector2(1152.0f, 622.0f), p1_fire_finger_ != -1, Color(0.95f, 0.32f, 0.28f), "FIRE");
    } else {
        // 2-Player Split-Screen Touch Overlay!
        draw_stick_visual(p1_touch_stick_, Vector2(115.0f, 632.0f), Color(0.95f, 0.32f, 0.30f));
        draw_fire_pad(Vector2(115.0f, 250.0f), p1_fire_finger_ != -1, Color(0.95f, 0.32f, 0.28f), "P1 FIRE");

        draw_stick_visual(p2_touch_stick_, Vector2(1165.0f, 632.0f), Color(0.25f, 0.65f, 0.98f));
        draw_fire_pad(Vector2(1165.0f, 250.0f), p2_fire_finger_ != -1, Color(0.25f, 0.65f, 0.98f), "P2 FIRE");
    }
}

void TankTroubleGame::draw_round_banner(const Ref<Font> &font) {
    if (!font.is_valid()) return;

    Rect2 box(320.0f, 305.0f, 640.0f, 132.0f);
    draw_rect(box, Color(0.06f, 0.07f, 0.10f, 0.88f), true);
    draw_rect(box, Color(0.95f, 0.76f, 0.22f, 0.95f), false, 2.5f);

    draw_string(font, Vector2(box.position.x, box.position.y + 58.0f),
                String::utf8(world_.round_banner_title().c_str()),
                HORIZONTAL_ALIGNMENT_CENTER, box.size.x, 34,
                Color(1.0f, 0.92f, 0.36f, 1.0f));

    std::string sub = world_.round_banner_subtitle();
    if (world_.phase() == GamePhase::kMatchOver && is_mobile_or_touch_) {
        sub = "TAP SCREEN FOR REMATCH  |  TAP TOP-LEFT FOR MENU";
    }
    draw_string(font, Vector2(box.position.x, box.position.y + 98.0f),
                String::utf8(sub.c_str()),
                HORIZONTAL_ALIGNMENT_CENTER, box.size.x, 17,
                Color(0.86f, 0.89f, 0.94f, 1.0f));

    if (world_.phase() == GamePhase::kMatchOver) {
        Rect2 menu_btn(16.0f, 14.0f, 128.0f, 48.0f);
        draw_rect(menu_btn, Color(0.20f, 0.24f, 0.32f, 1.0f), true);
        draw_rect(menu_btn, Color(0.95f, 0.78f, 0.25f, 1.0f), false, 2.0f);
        draw_string(font, Vector2(menu_btn.position.x, menu_btn.position.y + 31.0f),
                    String::utf8("< MENU"), HORIZONTAL_ALIGNMENT_CENTER, menu_btn.size.x, 16,
                    Color(1.0f, 0.94f, 0.65f));
    }
}

void TankTroubleGame::draw_menu_overlay(const Ref<Font> &font) {
    draw_rect(Rect2(0, 0, BattleWorld::kDesignWidth, BattleWorld::kDesignHeight),
              Color(0.05f, 0.065f, 0.09f, 0.80f), true);

    Rect2 panel(230.0f, 54.0f, 820.0f, 652.0f);
    draw_rect(panel, Color(0.10f, 0.12f, 0.16f, 0.96f), true);
    draw_rect(panel, Color(0.32f, 0.38f, 0.48f, 1.0f), false, 2.5f);

    if (!font.is_valid()) return;

    draw_string(font, Vector2(panel.position.x, 122.0f),
                String::utf8("TANK TROUBLE  ·  坦克动荡 C++"),
                HORIZONTAL_ALIGNMENT_CENTER, panel.size.x, 38,
                Color(0.98f, 0.80f, 0.22f, 1.0f));

    draw_string(font, Vector2(panel.position.x, 158.0f),
                String::utf8("Pure C++ GDExtension (.so)  |  Linux x86_64 & Android arm64  |  10 Classic Weapons"),
                HORIZONTAL_ALIGNMENT_CENTER, panel.size.x, 15,
                Color(0.70f, 0.76f, 0.84f, 1.0f));

    static const char *kModeLabels[5] = {
        "[1]  单人挑战莱卡   1P vs LAIKA AI",
        "[2]  双人同屏对决   2P LOCAL DUEL (Keyboard / Split-Touch)",
        "[3]  三人键鼠混战   3P CHAOS (WASD + ARROWS + MOUSE)",
        "[4]  双人迎战莱卡   2P + LAIKA AI (3-WAY)",
        "[5]  四人装甲乱斗   4-TANK MAYHEM (1P + 3 AI BOTS)"
    };

    for (int i = 0; i < 5; ++i) {
        float cy = 240.0f + static_cast<float>(i) * 64.0f;
        Rect2 btn(350.0f, cy - 25.0f, 580.0f, 50.0f);
        bool sel = (menu_cursor_ == i);

        Color fill = sel ? Color(0.22f, 0.28f, 0.38f, 1.0f) : Color(0.14f, 0.165f, 0.21f, 1.0f);
        Color border = sel ? Color(0.98f, 0.78f, 0.22f, 1.0f) : Color(0.26f, 0.30f, 0.38f, 1.0f);
        draw_rect(btn, fill, true);
        draw_rect(btn, border, false, sel ? 2.6f : 1.4f);

        draw_string(font, Vector2(btn.position.x + 24.0f, cy + 7.0f),
                    String::utf8(kModeLabels[i]),
                    HORIZONTAL_ALIGNMENT_LEFT, btn.size.x - 48.0f, 18,
                    sel ? Color(1.0f, 0.94f, 0.62f, 1.0f) : Color(0.84f, 0.87f, 0.92f, 1.0f));
    }

    static const char *kDiffNames[3] = {"RELAXED", "LAIKA", "ACE"};
    std::string pill1 = "FIRST TO: " + std::to_string(world_.target_score()) + " PTS";
    std::string pill2 = std::string("AI SKILL: ") + kDiffNames[world_.ai_difficulty()];
    std::string pill3 = std::string("SFX: ") + (sound_enabled_ ? "ON" : "OFF");

    auto draw_pill = [&](Rect2 r, const std::string &txt) {
        draw_rect(r, Color(0.14f, 0.17f, 0.22f, 1.0f), true);
        draw_rect(r, Color(0.32f, 0.38f, 0.46f, 1.0f), false, 1.4f);
        draw_string(font, Vector2(r.position.x, r.position.y + 28.0f),
                    String::utf8(txt.c_str()), HORIZONTAL_ALIGNMENT_CENTER, r.size.x, 15,
                    Color(0.88f, 0.92f, 0.96f, 1.0f));
    };

    draw_pill(Rect2(280.0f, 568.0f, 230.0f, 44.0f), pill1);
    draw_pill(Rect2(525.0f, 568.0f, 250.0f, 44.0f), pill2);
    draw_pill(Rect2(790.0f, 568.0f, 210.0f, 44.0f), pill3);

    Rect2 assist_btn(350.0f, 620.0f, 280.0f, 38.0f);
    draw_rect(assist_btn, Color(0.24f, 0.20f, 0.34f, 1.0f), true);
    draw_rect(assist_btn, Color(0.56f, 0.42f, 0.78f, 1.0f), false, 1.5f);
    draw_string(font, Vector2(assist_btn.position.x, assist_btn.position.y + 25.0f), String::utf8("辅助控制中心"), HORIZONTAL_ALIGNMENT_CENTER, assist_btn.size.x, 15, Color(0.95f,0.9f,1.0f));
    Rect2 online_btn(650.0f, 620.0f, 280.0f, 38.0f);
    draw_rect(online_btn, Color(0.14f, 0.28f, 0.34f, 1.0f), true);
    draw_rect(online_btn, Color(0.32f, 0.68f, 0.74f, 1.0f), false, 1.5f);
    draw_string(font, Vector2(online_btn.position.x, online_btn.position.y + 25.0f), String::utf8("在线 / 局域网房间"), HORIZONTAL_ALIGNMENT_CENTER, online_btn.size.x, 15, Color(0.88f,1.0f,1.0f));

    draw_string(font, Vector2(panel.position.x, 678.0f),
                String::utf8("TAP A MODE CARD  or  PRESS ENTER / SPACE TO LAUNCH BATTLE"),
                HORIZONTAL_ALIGNMENT_CENTER, panel.size.x, 14,
                Color(0.98f, 0.82f, 0.32f, 0.95f));

    draw_string(font, Vector2(panel.position.x, 700.0f),
                String::utf8("Weapons: Gatling · Scatter · Bounce Laser · Frag Bomb · Homing · WiFi RC · Mines · Death Ray · Shield · Turbo"),
                HORIZONTAL_ALIGNMENT_CENTER, panel.size.x, 13,
                Color(0.60f, 0.67f, 0.76f, 1.0f));
}

void TankTroubleGame::draw_pause_overlay(const Ref<Font> &font) {
    draw_rect(Rect2(0, 0, BattleWorld::kDesignWidth, BattleWorld::kDesignHeight),
              Color(0.04f, 0.05f, 0.07f, 0.72f), true);
    if (!font.is_valid()) return;

    Rect2 box(390.0f, 265.0f, 500.0f, 240.0f);
    draw_rect(box, Color(0.11f, 0.13f, 0.18f, 0.96f), true);
    draw_rect(box, Color(0.45f, 0.55f, 0.70f, 1.0f), false, 2.2f);

    draw_string(font, Vector2(box.position.x, box.position.y + 62.0f),
                String::utf8("GAME PAUSED"),
                HORIZONTAL_ALIGNMENT_CENTER, box.size.x, 32,
                Color(0.98f, 0.85f, 0.30f, 1.0f));

    Rect2 resume_btn(430.0f, 372.0f, 420.0f, 48.0f);
    draw_rect(resume_btn, Color(0.18f, 0.25f, 0.35f, 1.0f), true);
    draw_rect(resume_btn, Color(0.95f, 0.78f, 0.25f, 1.0f), false, 1.8f);
    draw_string(font, Vector2(resume_btn.position.x, resume_btn.position.y + 31.0f),
                String::utf8("RESUME BATTLE  [ESC / P]"),
                HORIZONTAL_ALIGNMENT_CENTER, resume_btn.size.x, 17,
                Color(0.98f, 0.95f, 0.80f));

    Rect2 menu_btn(430.0f, 434.0f, 420.0f, 48.0f);
    draw_rect(menu_btn, Color(0.22f, 0.16f, 0.18f, 1.0f), true);
    draw_rect(menu_btn, Color(0.75f, 0.35f, 0.38f, 1.0f), false, 1.6f);
    draw_string(font, Vector2(menu_btn.position.x, menu_btn.position.y + 31.0f),
                String::utf8("MAIN MENU  [Q / M]"),
                HORIZONTAL_ALIGNMENT_CENTER, menu_btn.size.x, 17,
                Color(0.94f, 0.84f, 0.86f));
}


Ref<Font> TankTroubleGame::active_ui_font() const {
    return cjk_font_.is_valid() ? Ref<Font>(cjk_font_) : Ref<Font>();
}

void TankTroubleGame::setup_cjk_font_and_inputs() {
    cjk_font_.instantiate();
    PackedStringArray names;
    names.push_back("Noto Sans CJK SC");
    names.push_back("Droid Sans Fallback");
    names.push_back("WenQuanYi Micro Hei");
    names.push_back("sans-serif");
    cjk_font_->set_font_names(names);
    cjk_font_->set_allow_system_fallback(true);

    CanvasLayer *layer = memnew(CanvasLayer);
    layer->set_name("NativeInputLayer");
    add_child(layer);
    pwd_line_edit_ = memnew(LineEdit);
    pwd_line_edit_->set_name("AssistPasswordInput");
    pwd_line_edit_->set_placeholder(String::utf8("输入密码：小凯很简单ks"));
    pwd_line_edit_->set_virtual_keyboard_enabled(true);
    pwd_line_edit_->add_theme_font_override("font", cjk_font_);
    pwd_line_edit_->set_visible(false);
    layer->add_child(pwd_line_edit_);
    ip_line_edit_ = memnew(LineEdit);
    ip_line_edit_->set_name("DirectIpInput");
    ip_line_edit_->set_text(String(join_ip_input_.c_str()));
    ip_line_edit_->set_placeholder("192.168.1.100:27182");
    ip_line_edit_->set_virtual_keyboard_enabled(true);
    ip_line_edit_->add_theme_font_override("font", cjk_font_);
    ip_line_edit_->set_visible(false);
    layer->add_child(ip_line_edit_);
    update_native_line_edits();
}

void TankTroubleGame::update_native_line_edits() {
    if (!get_viewport()) return;
    Vector2 viewport_size = get_viewport()->get_visible_rect().size;
    if (pwd_line_edit_) {
        pwd_line_edit_->set_visible(assist_menu_open_ && !world_.assist().unlocked);
        pwd_line_edit_->set_position(Vector2(view_offset_.x + 310.0f * view_scale_, view_offset_.y + 354.0f * view_scale_));
        pwd_line_edit_->set_size(Vector2(490.0f * view_scale_, 44.0f * view_scale_));
    }
    if (ip_line_edit_) {
        ip_line_edit_->set_visible(net_lobby_open_);
        ip_line_edit_->set_position(Vector2(view_offset_.x + 378.0f * view_scale_, view_offset_.y + 350.0f * view_scale_));
        ip_line_edit_->set_size(Vector2(std::min(500.0f * view_scale_, viewport_size.x - 40.0f), 42.0f * view_scale_));
    }
}

void TankTroubleGame::refresh_local_ip() {
    local_lan_ip_ = "127.0.0.1";
    IP *ip = IP::get_singleton();
    if (!ip) return;
    PackedStringArray addresses = ip->get_local_addresses();
    for (int i = 0; i < addresses.size(); ++i) {
        std::string candidate = addresses[i].utf8().get_data();
        if (candidate.find('.') != std::string::npos && candidate.rfind("127.", 0) != 0) {
            local_lan_ip_ = candidate;
            break;
        }
    }
}

void TankTroubleGame::open_net_lobby() {
    net_lobby_open_ = true;
    net_status_msg_ = "正在扫描局域网房间…";
    if (net_socket_.is_null()) {
        net_socket_.instantiate();
        net_socket_->bind(0, "*");
    }
    if (beacon_socket_.is_null()) {
        beacon_socket_.instantiate();
        beacon_socket_->set_broadcast_enabled(true);
        if (beacon_socket_->bind(tank_trouble::kDefaultBeaconPort, "*") != OK) {
            beacon_socket_.unref();
            beacon_socket_.instantiate();
            beacon_socket_->set_broadcast_enabled(true);
            beacon_socket_->bind(0, "*");
        }
    }
    refresh_local_ip();
    update_native_line_edits();
}

void TankTroubleGame::stop_networking() {
    if (net_socket_.is_valid()) net_socket_->close();
    if (beacon_socket_.is_valid()) beacon_socket_->close();
    net_socket_.unref();
    beacon_socket_.unref();
    net_role_ = NetRole::kOffline;
    client_connected_ = false;
    net_lobby_open_ = false;
    for (auto &peer : remote_peers_) peer = RemoteClientPeer{};
    update_native_line_edits();
}

bool TankTroubleGame::start_hosting_room() {
    stop_networking();
    net_socket_.instantiate();
    if (net_socket_->bind(net_game_port_, "*") != OK) {
        net_status_msg_ = "主机端口绑定失败，请检查端口 27182 是否被占用";
        net_lobby_open_ = true;
        return false;
    }
    beacon_socket_.instantiate();
    beacon_socket_->set_broadcast_enabled(true);
    beacon_socket_->bind(0, "*");
    refresh_local_ip();
    net_role_ = NetRole::kHost;
    net_lobby_open_ = false;
    world_.start_online_match(net_host_human_slots_, net_host_include_ai_, world_.target_score());
    net_status_msg_ = "房间已创建：" + local_lan_ip_ + ":27182 · 等待玩家加入";
    net_beacon_timer_ = 0.0;
    update_native_line_edits();
    return true;
}

bool TankTroubleGame::start_joining_room(const std::string &host_ip, uint16_t port) {
    stop_networking();
    net_socket_.instantiate();
    if (net_socket_->bind(0, "*") != OK || net_socket_->set_dest_address(String(host_ip.c_str()), port) != OK) {
        net_status_msg_ = "无法连接此地址，请检查 IP 与端口";
        net_lobby_open_ = true;
        return false;
    }
    connected_host_ip_ = host_ip;
    connected_host_port_ = port;
    net_role_ = NetRole::kClient;
    client_connected_ = false;
    net_join_retry_timer_ = 0.0;
    net_status_msg_ = "正在请求加入 " + host_ip + ":" + std::to_string(port);
    net_lobby_open_ = false;
    world_.start_online_match(4, false, world_.target_score());
    update_native_line_edits();
    return true;
}

void TankTroubleGame::pump_network(double dt, const PlayerInput &local_p1_in) {
    net_beacon_timer_ += dt;
    net_snapshot_timer_ += dt;
    net_join_retry_timer_ += dt;
    const uint32_t now_ms = static_cast<uint32_t>(ui_pulse_time_ * 1000.0);
    if (net_role_ == NetRole::kHost && beacon_socket_.is_valid() && net_beacon_timer_ >= 1.0) {
        net_beacon_timer_ = 0.0;
        uint8_t count = static_cast<uint8_t>(1 + ((net_host_include_ai_ && net_host_human_slots_ < 4) ? 1 : 0));
        for (const auto &p : remote_peers_) if (p.active) ++count;
        uint8_t max_players = static_cast<uint8_t>(std::min(4, net_host_human_slots_ + ((net_host_include_ai_ && net_host_human_slots_ < 4) ? 1 : 0)));
        auto beacon = tank_trouble::net_wire::make_beacon_packet("坦克动荡房间", net_game_port_, count, max_players, net_host_include_ai_);
        PackedByteArray pkt; pkt.resize(static_cast<int64_t>(beacon.size()));
        for (size_t i = 0; i < beacon.size(); ++i) pkt.set(static_cast<int64_t>(i), beacon[i]);
        beacon_socket_->set_dest_address("255.255.255.255", tank_trouble::kDefaultBeaconPort);
        beacon_socket_->put_packet(pkt);
    }
    if (net_role_ == NetRole::kClient && !client_connected_ && net_socket_.is_valid() && net_join_retry_timer_ >= 1.0) {
        net_join_retry_timer_ = 0.0;
        auto req = tank_trouble::net_wire::make_join_request("玩家");
        PackedByteArray pkt; pkt.resize(static_cast<int64_t>(req.size()));
        for (size_t i = 0; i < req.size(); ++i) pkt.set(static_cast<int64_t>(i), req[i]);
        net_socket_->put_packet(pkt);
    }
    if (net_role_ == NetRole::kClient && client_connected_ && net_socket_.is_valid()) {
        auto bytes = tank_trouble::net_wire::make_client_input_packet(client_assigned_slot_, net_tx_seq_++, now_ms, local_p1_in);
        PackedByteArray pkt; pkt.resize(static_cast<int64_t>(bytes.size()));
        for (size_t i = 0; i < bytes.size(); ++i) pkt.set(static_cast<int64_t>(i), bytes[i]);
        net_socket_->put_packet(pkt);
    }
    if (net_role_ == NetRole::kHost && net_socket_.is_valid()) {
        for (auto &peer : remote_peers_) {
            if (peer.active && ui_pulse_time_ - peer.last_recv_time > 10.0) peer = RemoteClientPeer{};
        }
    }
    if (net_role_ == NetRole::kClient && client_connected_ && ui_pulse_time_ - net_last_snapshot_time_ > 8.0) {
        client_connected_ = false;
        net_status_msg_ = "连接中断，正在重新连接…";
        net_join_retry_timer_ = 1.0;
    }
    if (net_role_ == NetRole::kHost && net_socket_.is_valid() && net_snapshot_timer_ >= (1.0 / 30.0)) {
        net_snapshot_timer_ = 0.0;
        for (auto &peer : remote_peers_) {
            if (!peer.active) continue;
            auto raw = world_.serialize_net_snapshot(net_tx_seq_++);
            auto bytes = tank_trouble::net_wire::wrap_world_snapshot_packet(peer.last_client_ms, raw);
            PackedByteArray pkt; pkt.resize(static_cast<int64_t>(bytes.size()));
            for (size_t i = 0; i < bytes.size(); ++i) pkt.set(static_cast<int64_t>(i), bytes[i]);
            net_socket_->set_dest_address(String(peer.ip.c_str()), peer.port);
            net_socket_->put_packet(pkt);
        }
    }

    if (net_socket_.is_valid()) {
        while (net_socket_->get_available_packet_count() > 0) {
            PackedByteArray pkt = net_socket_->get_packet();
            if (pkt.size() < 5) continue;
            const uint8_t *data = pkt.ptr(); size_t len = static_cast<size_t>(pkt.size());
            uint32_t magic = tank_trouble::net_wire::read_u32(data);
            if (magic != tank_trouble::kNetProtocolMagic) continue;
            auto type = static_cast<tank_trouble::NetPacketType>(data[4]);
            std::string peer_ip = net_socket_->get_packet_ip().utf8().get_data();
            uint16_t peer_port = static_cast<uint16_t>(net_socket_->get_packet_port());
            if (net_role_ == NetRole::kHost && type == tank_trouble::NetPacketType::kJoinRequest) {
                int slot = -1;
                int max_remote = std::max(1, net_host_human_slots_ - 1);
                for (size_t i = 0; i < remote_peers_.size() && static_cast<int>(i) < max_remote; ++i) if (!remote_peers_[i].active) { slot = static_cast<int>(i) + 1; break; }
                if (slot < 0) continue;
                auto &peer = remote_peers_[static_cast<size_t>(slot - 1)];
                peer.active = true; peer.ip = peer_ip; peer.port = peer_port; peer.slot = static_cast<uint8_t>(slot); peer.last_recv_time = ui_pulse_time_;
                auto response = tank_trouble::net_wire::make_join_accept(static_cast<uint8_t>(slot));
                PackedByteArray out; out.resize(static_cast<int64_t>(response.size()));
                for (size_t i = 0; i < response.size(); ++i) out.set(static_cast<int64_t>(i), response[i]);
                net_socket_->set_dest_address(String(peer_ip.c_str()), peer_port); net_socket_->put_packet(out);
                net_status_msg_ = "玩家加入：" + peer_ip;
            } else if (net_role_ == NetRole::kHost && type == tank_trouble::NetPacketType::kClientInput) {
                uint8_t slot; uint32_t seq, client_ms; PlayerInput input;
                if (!tank_trouble::net_wire::parse_client_input_packet(data, len, slot, seq, client_ms, input) || slot < 1 || slot > 3) continue;
                auto &peer = remote_peers_[slot - 1];
                if (!peer.active || peer.ip != peer_ip || peer.port != peer_port || seq <= peer.last_seq) continue;
                peer.last_seq = seq; peer.last_client_ms = client_ms; peer.last_recv_time = ui_pulse_time_;
                peer.latest_input = input; peer.pending_fire_press = input.fire_pressed;
            } else if (net_role_ == NetRole::kClient && type == tank_trouble::NetPacketType::kJoinAccept && len >= 6) {
                client_assigned_slot_ = data[5]; client_connected_ = true; net_last_snapshot_time_ = ui_pulse_time_; net_status_msg_ = "已连接房间 · 玩家槽位 " + std::to_string(client_assigned_slot_);
            } else if (net_role_ == NetRole::kClient && type == tank_trouble::NetPacketType::kWorldSnapshot) {
                uint32_t echoed; const uint8_t *snap; size_t snap_len;
                if (tank_trouble::net_wire::unwrap_world_snapshot_packet(data, len, echoed, snap, snap_len)) {
                    uint32_t seq = 0;
                    if (world_.apply_net_snapshot(snap, snap_len, seq)) {
                        net_rx_snapshot_seq_ = seq;
                        net_last_snapshot_time_ = ui_pulse_time_;
                        net_ping_ms_ = static_cast<int>(now_ms - echoed);
                    }
                }
            }
        }
    }
    if (beacon_socket_.is_valid()) {
        while (beacon_socket_->get_available_packet_count() > 0) {
            PackedByteArray pkt = beacon_socket_->get_packet();
            tank_trouble::LanRoomBeacon room;
            if (!tank_trouble::net_wire::parse_beacon_packet(pkt.ptr(), static_cast<size_t>(pkt.size()), room)) continue;
            room.host_ip = beacon_socket_->get_packet_ip().utf8().get_data();
            room.last_seen_sec = ui_pulse_time_;
            bool found = false;
            for (auto &old : discovered_rooms_) if (old.host_ip == room.host_ip && old.game_port == room.game_port) { old = room; found = true; break; }
            if (!found) discovered_rooms_.push_back(room);
        }
    }
    discovered_rooms_.erase(std::remove_if(discovered_rooms_.begin(), discovered_rooms_.end(), [&](const auto &r) { return ui_pulse_time_ - r.last_seen_sec > 4.0; }), discovered_rooms_.end());
}

void TankTroubleGame::submit_assist_password() {
    if (pwd_line_edit_) assist_pwd_buffer_ = pwd_line_edit_->get_text().utf8().get_data();
    if (world_.try_unlock_assist(assist_pwd_buffer_)) {
        assist_feedback_msg_ = "解锁成功：全部辅助功能与自动战斗机器人已开放";
        assist_feedback_err_ = false;
        assist_pwd_buffer_.clear();
        if (pwd_line_edit_) pwd_line_edit_->clear();
    } else {
        assist_feedback_msg_ = "密码不正确，请重试";
        assist_feedback_err_ = true;
    }
}

bool TankTroubleGame::handle_assist_menu_tap(Vec2 dp) {
    if (!assist_menu_open_) return false;
    if (dp.x >= 920 && dp.x <= 1050 && dp.y <= 130) { assist_menu_open_ = false; update_native_line_edits(); return true; }
    if (!world_.assist().unlocked) {
        if (dp.x > 820 && dp.x < 990 && dp.y > 345 && dp.y < 405) {
            String clip = DisplayServer::get_singleton()->clipboard_get();
            if (pwd_line_edit_) pwd_line_edit_->set_text(clip);
            assist_pwd_buffer_ = clip.utf8().get_data(); return true;
        }
        if (dp.x > 820 && dp.x < 990 && dp.y > 410 && dp.y < 470) { submit_assist_password(); return true; }
        static const char *keys[] = {"小", "凯", "很", "简", "单", "k", "s", "坦", "克", "x", "清空"};
        for (int i = 0; i < 11; ++i) {
            float x = 294.0f + (i % 6) * 116.0f, y = 492.0f + (i / 6) * 58.0f;
            if (dp.x >= x && dp.x <= x + 100 && dp.y >= y && dp.y <= y + 46) {
                if (i == 10) assist_pwd_buffer_.clear(); else assist_pwd_buffer_ += keys[i];
                if (pwd_line_edit_) pwd_line_edit_->set_text(String(assist_pwd_buffer_.c_str()));
                return true;
            }
        }
        return true;
    }
    if (dp.y >= 620 && dp.x >= 290 && dp.x <= 990) {
        int tier = std::max(0, std::min(2, static_cast<int>((dp.x - 290.0f) / 230.0f)));
        world_.assist_mut().bot_tier = static_cast<tank_trouble::BotComputeTier>(tier);
        return true;
    }
    if (dp.y >= 550 && dp.y < 590 && dp.x >= 285 && dp.x <= 1005) {
        int kind = std::max(0, std::min(9, static_cast<int>((dp.x - 285.0f) / 72.0f)));
        world_.assist_grant_powerup(0, static_cast<PowerupKind>(kind)); return true;
    }
    if (dp.y >= 590 && dp.y < 615 && dp.x >= 770) { world_.assist_clear_hazards_except(0); return true; }
    if (dp.y >= 590 && dp.y < 615 && dp.x >= 600) { world_.assist_spawn_crate_rain(8); return true; }
    struct Toggle { const char *name; bool tank_trouble::AssistConfig::*field; };
    static const Toggle toggles[] = {
        {"弹道预览", &tank_trouble::AssistConfig::trajectory_sightline}, {"子弹威胁ESP", &tank_trouble::AssistConfig::bullet_threat_esp},
        {"地雷透视", &tank_trouble::AssistConfig::stealth_mine_esp}, {"无敌", &tank_trouble::AssistConfig::god_mode},
        {"无限弹药", &tank_trouble::AssistConfig::infinite_ammo}, {"极速连射", &tank_trouble::AssistConfig::rapid_fire},
        {"超级跳弹", &tank_trouble::AssistConfig::super_ricochet}, {"子弹磁吸", &tank_trouble::AssistConfig::bullet_magnet},
        {"道具磁吸", &tank_trouble::AssistConfig::crate_magnet}, {"极速移动", &tank_trouble::AssistConfig::speed_hack},
        {"子弹时间", &tank_trouble::AssistConfig::matrix_bullet_time}, {"自动近防", &tank_trouble::AssistConfig::auto_point_defense},
        {"自动战斗机器人", &tank_trouble::AssistConfig::auto_battle_bot}
    };
    for (int i = 0; i < 13; ++i) {
        float x = 290.0f + (i % 3) * 245.0f, y = 220.0f + (i / 3) * 58.0f;
        if (dp.x >= x && dp.x <= x + 220 && dp.y >= y && dp.y <= y + 44) {
            bool &v = world_.assist_mut().*(toggles[i].field); v = !v; return true;
        }
    }
    return true;
}

bool TankTroubleGame::handle_net_lobby_tap(Vec2 dp) {
    if (!net_lobby_open_) return false;
    if (dp.x >= 900 && dp.x <= 1000 && dp.y >= 130 && dp.y <= 178) { assist_menu_open_ = true; update_native_line_edits(); return true; }
    if (dp.x >= 990 && dp.x <= 1080 && dp.y <= 120) { net_lobby_open_ = false; update_native_line_edits(); return true; }
    if (dp.y >= 420 && dp.y <= 480 && dp.x >= 900 && dp.x <= 1000) {
        String clip = DisplayServer::get_singleton()->clipboard_get();
        if (ip_line_edit_) ip_line_edit_->set_text(clip);
        join_ip_input_ = clip.utf8().get_data(); return true;
    }
    if (dp.y >= 480 && dp.y <= 525 && dp.x >= 400 && dp.x <= 880) {
        std::string text = join_ip_input_;
        auto colon = text.find(':');
        std::string host = colon == std::string::npos ? text : text.substr(0, colon);
        int port = tank_trouble::kDefaultGamePort;
        if (colon != std::string::npos) {
            port = 0;
            const std::string port_text = text.substr(colon + 1);
            for (char ch : port_text) {
                if (ch < '0' || ch > '9') { port = 0; break; }
                port = std::min(65535, port * 10 + static_cast<int>(ch - '0'));
            }
            if (port <= 0) port = tank_trouble::kDefaultGamePort;
        }
        return start_joining_room(host, static_cast<uint16_t>(std::max(1, std::min(65535, port))));
    }
    if (dp.y >= 530 && dp.y <= 575 && dp.x >= 400 && dp.x <= 625) { net_host_human_slots_ = (net_host_human_slots_ % 4) + 1; if (net_host_human_slots_ < 2) net_host_human_slots_ = 2; return true; }
    if (dp.y >= 530 && dp.y <= 575 && dp.x >= 640 && dp.x <= 880) { net_host_include_ai_ = !net_host_include_ai_; return true; }
    if (dp.y >= 580 && dp.y <= 640 && dp.x >= 430 && dp.x <= 850) return start_hosting_room();
    if (dp.y >= 185 && dp.y <= 410 && dp.x >= 330 && dp.x <= 950) {
        int index = static_cast<int>((dp.y - 185.0f) / 58.0f);
        if (index >= 0 && index < 3 && static_cast<size_t>(index) < discovered_rooms_.size()) {
            const auto &r = discovered_rooms_[static_cast<size_t>(index)];
            return start_joining_room(r.host_ip, r.game_port);
        }
    }
    return true;
}

void TankTroubleGame::draw_net_lobby_overlay(const Ref<Font> &font) {
    draw_rect(Rect2(0, 0, 1280, 760), Color(0.02f, 0.03f, 0.05f, 0.88f), true);
    Rect2 panel(220, 70, 840, 620); draw_rect(panel, Color(0.09f,0.12f,0.17f,0.98f), true); draw_rect(panel, Color(0.35f,0.55f,0.75f,1), false, 2);
    if (!font.is_valid()) return;
    draw_string(font, Vector2(220,125), String::utf8("在线 / 局域网对战"), HORIZONTAL_ALIGNMENT_CENTER, 840, 32, Color(0.95f,0.8f,0.25f));
    draw_string(font, Vector2(250,160), String::utf8(("本机地址：" + local_lan_ip_ + " · UDP 27182 · 自动发现").c_str()), HORIZONTAL_ALIGNMENT_LEFT, 630, 16, Color(0.7f,0.82f,0.94f));
    draw_rect(Rect2(900,132,100,42),Color(0.22f,0.18f,0.32f,1),true);draw_string(font,Vector2(900,160),String::utf8("辅助"),HORIZONTAL_ALIGNMENT_CENTER,100,16,Color(0.96f,0.9f,1));
    draw_string(font, Vector2(300,190), String::utf8("可加入房间（点击即加入）"), HORIZONTAL_ALIGNMENT_LEFT, 650, 18, Color(0.9f,0.92f,0.96f));
    for (size_t i=0; i<discovered_rooms_.size() && i<3; ++i) {
        float y=205.0f+58.0f*static_cast<float>(i); Rect2 row(300,y,680,48); draw_rect(row,Color(0.14f,0.2f,0.28f,1),true); draw_rect(row,Color(0.3f,0.43f,0.58f,1),false,1);
        const auto &r=discovered_rooms_[i]; std::string label=r.room_name+"  ·  "+r.host_ip+":"+std::to_string(r.game_port)+"  ·  "+std::to_string(r.cur_players)+"/"+std::to_string(r.max_players);
        draw_string(font,Vector2(320,y+30),String::utf8(label.c_str()),HORIZONTAL_ALIGNMENT_LEFT,640,16,Color(0.9f,0.95f,1));
    }
    draw_string(font,Vector2(300,450),String::utf8("手动输入 IP:端口（支持粘贴）"),HORIZONTAL_ALIGNMENT_LEFT,650,18,Color(0.9f,0.92f,0.96f));
    draw_rect(Rect2(390,420,500,48),Color(0.12f,0.16f,0.22f,1),true); draw_rect(Rect2(390,420,500,48),Color(0.42f,0.55f,0.7f,1),false,1.5);
    draw_rect(Rect2(900,420,100,48),Color(0.2f,0.28f,0.36f,1),true);draw_string(font,Vector2(900,449),String::utf8("粘贴"),HORIZONTAL_ALIGNMENT_CENTER,100,15,Color(1,1,1));
    draw_rect(Rect2(400,480,480,45),Color(0.18f,0.32f,0.45f,1),true);
    draw_string(font,Vector2(400,510),String::utf8("连接此地址"),HORIZONTAL_ALIGNMENT_CENTER,480,17,Color(1,1,1));
    draw_rect(Rect2(400,530,220,42),Color(0.16f,0.2f,0.26f,1),true);
    draw_string(font,Vector2(400,557),String::utf8(("玩家人数："+std::to_string(net_host_human_slots_)+"（点按调整）").c_str()),HORIZONTAL_ALIGNMENT_CENTER,220,15,Color(0.9f,0.94f,1));
    draw_rect(Rect2(640,530,240,42),Color(0.16f,0.2f,0.26f,1),true);
    draw_string(font,Vector2(640,557),String::utf8((std::string("补充莱卡 AI：")+(net_host_include_ai_?"开启":"关闭")).c_str()),HORIZONTAL_ALIGNMENT_CENTER,240,15,Color(0.95f,0.88f,0.55f));
    draw_rect(Rect2(400,580,480,52),Color(0.22f,0.36f,0.27f,1),true); draw_string(font,Vector2(400,614),String::utf8("创建房间（最多 4 位玩家）"),HORIZONTAL_ALIGNMENT_CENTER,480,18,Color(0.85f,1,0.86f));
    draw_string(font,Vector2(270,665),String::utf8(net_status_msg_.c_str()),HORIZONTAL_ALIGNMENT_LEFT,740,16,Color(0.76f,0.86f,0.95f));
    draw_string(font,Vector2(1000,100),String::utf8("关闭"),HORIZONTAL_ALIGNMENT_CENTER,70,20,Color(1,0.8f,0.4f));
}

void TankTroubleGame::draw_assist_esp_overlays(const Ref<Font> &) {
    const auto &cfg=world_.assist();
    if (cfg.trajectory_sightline) for (const Tank &t : world_.tanks()) if (t.alive && t.id==0) {
        auto path=world_.compute_ballistic_preview(t,7);
        for(size_t i=1;i<path.points.size();++i) draw_dashed_line(to_gd_vec(path.points[i-1]),to_gd_vec(path.points[i]),Color(0.25f,1.0f,0.55f,0.8f),2.2f,6.0f,true,true);
    }
    if (cfg.bullet_threat_esp) for (const Projectile &p:world_.projectiles()) if(p.alive) {
        auto path=world_.trace_projectile_future(p,4,520.0f);
        for(size_t i=1;i<path.points.size();++i) draw_dashed_line(to_gd_vec(path.points[i-1]),to_gd_vec(path.points[i]),Color(1.0f,0.16f,0.12f,0.72f),2.0f,5.0f,true,true);
    }
    if (cfg.stealth_mine_esp) for(const Mine &m:world_.mines()) if(m.alive) {
        draw_circle(to_gd_vec(m.pos),m.blast_radius,Color(1.0f,0.15f,0.15f,0.10f)); draw_arc(to_gd_vec(m.pos),m.blast_radius,0,tank_trouble::kTwoPi,32,Color(1.0f,0.25f,0.2f,0.75f),2,true);
    }
    if (cfg.auto_battle_bot) {
        const auto &tele=world_.bot_telemetry();
        for(size_t i=1;i<tele.planned_shot_path.size();++i) draw_line(to_gd_vec(tele.planned_shot_path[i-1]),to_gd_vec(tele.planned_shot_path[i]),Color(0.95f,0.82f,0.18f,0.9f),2.4f,true);
        for(size_t i=1;i<tele.planned_dodge_path.size();++i) draw_dashed_line(to_gd_vec(tele.planned_dodge_path[i-1]),to_gd_vec(tele.planned_dodge_path[i]),Color(0.2f,0.85f,1.0f,0.8f),2.0f,5.0f,true,true);
    }
}

void TankTroubleGame::draw_assist_menu_overlay(const Ref<Font> &font) {
    draw_rect(Rect2(0,0,1280,760),Color(0.015f,0.02f,0.04f,0.93f),true);
    Rect2 panel(220,70,840,620); draw_rect(panel,Color(0.08f,0.12f,0.17f,0.99f),true); draw_rect(panel,Color(0.48f,0.68f,0.82f,1),false,2);
    if(!font.is_valid())return;
    draw_string(font,Vector2(220,120),String::utf8("辅助控制中心"),HORIZONTAL_ALIGNMENT_CENTER,840,30,Color(0.98f,0.8f,0.26f));
    draw_string(font,Vector2(950,103),String::utf8("关闭"),HORIZONTAL_ALIGNMENT_CENTER,80,18,Color(0.9f,0.92f,0.96f));
    if(!world_.assist().unlocked){
        draw_string(font,Vector2(250,190),String::utf8("密码锁定 · 使用系统输入法、剪贴板或下方字符键盘"),HORIZONTAL_ALIGNMENT_CENTER,780,18,Color(0.84f,0.89f,0.96f));
        draw_rect(Rect2(820,345,170,60),Color(0.16f,0.32f,0.45f,1),true); draw_string(font,Vector2(820,383),String::utf8("粘贴剪贴板"),HORIZONTAL_ALIGNMENT_CENTER,170,17,Color(1,1,1));
        draw_rect(Rect2(820,410,170,60),Color(0.26f,0.42f,0.25f,1),true); draw_string(font,Vector2(820,448),String::utf8("解锁"),HORIZONTAL_ALIGNMENT_CENTER,170,18,Color(1,1,1));
        draw_string(font,Vector2(300,455),String::utf8(assist_feedback_msg_.c_str()),HORIZONTAL_ALIGNMENT_LEFT,500,16,assist_feedback_err_?Color(1,0.35f,0.3f):Color(0.56f,0.88f,0.68f));
        const char *keys[]={"小","凯","很","简","单","k","s","坦","克","x","清空"};
        for(int i=0;i<11;++i){float x=294+(i%6)*116,y=492+(i/6)*58;Rect2 b(x,y,100,46);draw_rect(b,Color(0.17f,0.21f,0.28f,1),true);draw_rect(b,Color(0.34f,0.42f,0.52f,1),false,1);draw_string(font,Vector2(x,y+30),String::utf8(keys[i]),HORIZONTAL_ALIGNMENT_CENTER,100,17,Color(0.94f,0.96f,1));}
        if(!assist_pwd_buffer_.empty())draw_string(font,Vector2(300,335),String::utf8(("已输入："+assist_pwd_buffer_).c_str()),HORIZONTAL_ALIGNMENT_LEFT,480,17,Color(0.9f,0.94f,1));
        return;
    }
    const char *labels[]={"弹道预览","子弹威胁ESP","地雷透视","无敌","无限弹药","极速连射","超级跳弹","子弹磁吸","道具磁吸","极速移动","子弹时间","自动近防","自动战斗机器人"};
    const bool values[]={world_.assist().trajectory_sightline,world_.assist().bullet_threat_esp,world_.assist().stealth_mine_esp,world_.assist().god_mode,world_.assist().infinite_ammo,world_.assist().rapid_fire,world_.assist().super_ricochet,world_.assist().bullet_magnet,world_.assist().crate_magnet,world_.assist().speed_hack,world_.assist().matrix_bullet_time,world_.assist().auto_point_defense,world_.assist().auto_battle_bot};
    for(int i=0;i<13;++i){float x=290+(i%3)*245,y=220+(i/3)*58;Rect2 b(x,y,220,44);draw_rect(b,values[i]?Color(0.13f,0.36f,0.28f,1):Color(0.15f,0.18f,0.23f,1),true);draw_rect(b,Color(0.35f,0.47f,0.56f,1),false,1);draw_string(font,Vector2(x,y+29),String::utf8((std::string(values[i]?"✓ ":"○ ")+labels[i]).c_str()),HORIZONTAL_ALIGNMENT_CENTER,220,16,Color(0.95f,0.97f,1));}
    static const char *weapons[]={"机枪","散弹","激光","炸弹","追踪","遥控","地雷","死光","护盾","涡轮"};
    for(int i=0;i<10;++i){float x=285+i*72;Rect2 b(x,550,68,34);draw_rect(b,Color(0.23f,0.25f,0.30f,1),true);draw_rect(b,Color(0.42f,0.46f,0.52f,1),false,1);draw_string(font,Vector2(x,573),String::utf8(weapons[i]),HORIZONTAL_ALIGNMENT_CENTER,68,13,Color(0.96f,0.95f,0.91f));}
    draw_rect(Rect2(600,590,160,24),Color(0.2f,0.34f,0.22f,1),true);draw_string(font,Vector2(600,608),String::utf8("空投补给"),HORIZONTAL_ALIGNMENT_CENTER,160,13,Color(0.9f,1,0.9f));
    draw_rect(Rect2(770,590,230,24),Color(0.4f,0.19f,0.16f,1),true);draw_string(font,Vector2(770,608),String::utf8("清除危险（保留安全区）"),HORIZONTAL_ALIGNMENT_CENTER,230,13,Color(1,0.9f,0.85f));
    const char *tiers[]={"省电轻算档","均衡高帧档","旗舰神算档"};
    for(int i=0;i<3;++i){float x=290+i*235;bool sel=static_cast<int>(world_.assist().bot_tier)==i;draw_rect(Rect2(x,620,220,42),sel?Color(0.26f,0.42f,0.61f,1):Color(0.15f,0.18f,0.24f,1),true);draw_string(font,Vector2(x,647),String::utf8(tiers[i]),HORIZONTAL_ALIGNMENT_CENTER,220,15,Color(1,1,1));}
    const auto &tele=world_.bot_telemetry(); std::string info="机器人遥测：扫描 "+std::to_string(tele.rays_scanned)+" 射线 · 威胁 "+std::to_string(tele.dodge_trajectories)+" · 命中解锁 "+(tele.lethal_solution_locked?"是":"否");
    draw_string(font,Vector2(290,680),String::utf8(info.c_str()),HORIZONTAL_ALIGNMENT_LEFT,740,14,Color(0.72f,0.84f,0.94f));
}

} // namespace godot
