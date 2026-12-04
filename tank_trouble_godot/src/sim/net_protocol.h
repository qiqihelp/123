#pragma once

#include "sim/types.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace tank_trouble {

// Pure C++ UDP Multiplayer Wire Protocol (works across Android ARM64 & Linux x86_64)
constexpr uint16_t kDefaultGamePort = 27182;
constexpr uint16_t kDefaultBeaconPort = 27183;
constexpr uint32_t kNetProtocolMagic = 0x54544E54U; // "TTNT"

enum class NetPacketType : uint8_t {
    kBeacon = 1,       // Host -> 255.255.255.255:27183 LAN room discovery broadcast
    kJoinRequest = 2,  // Client -> Host:27182 request player slot
    kJoinAccept = 3,   // Host -> Client assigned slot (1..3)
    kClientInput = 4,  // Client -> Host 60Hz PlayerInput + ping timestamp
    kWorldSnapshot = 5,// Host -> Client 30Hz authoritative BattleWorld snapshot + pong echo
    kDisconnect = 6
};

struct LanRoomBeacon {
    std::string room_name;
    std::string host_ip;
    uint16_t game_port = kDefaultGamePort;
    uint8_t cur_players = 1;
    uint8_t max_players = 4;
    bool include_ai = false;
    double last_seen_sec = 0.0;
};

namespace net_wire {

inline void push_u32(std::vector<uint8_t> &b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFU));
}

inline void push_u16(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFU));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFFU));
}

inline void push_f32(std::vector<uint8_t> &b, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(float));
    push_u32(b, bits);
}

inline uint32_t read_u32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint16_t read_u16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline float read_f32(const uint8_t *p) {
    uint32_t bits = read_u32(p);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(float));
    return v;
}

inline std::vector<uint8_t> make_beacon_packet(const std::string &room_name, uint16_t game_port,
                                               uint8_t cur_p, uint8_t max_p, bool has_ai) {
    std::vector<uint8_t> b;
    b.reserve(64);
    push_u32(b, kNetProtocolMagic);
    b.push_back(static_cast<uint8_t>(NetPacketType::kBeacon));
    push_u16(b, game_port);
    b.push_back(cur_p);
    b.push_back(max_p);
    b.push_back(has_ai ? 1 : 0);
    uint8_t n = static_cast<uint8_t>(room_name.size() > 48 ? 48 : room_name.size());
    b.push_back(n);
    b.insert(b.end(), room_name.data(), room_name.data() + n);
    return b;
}

inline bool parse_beacon_packet(const uint8_t *data, size_t len, LanRoomBeacon &out) {
    if (len < 11 || read_u32(data) != kNetProtocolMagic) return false;
    if (data[4] != static_cast<uint8_t>(NetPacketType::kBeacon)) return false;
    out.game_port = read_u16(data + 5);
    out.cur_players = data[7];
    out.max_players = data[8];
    out.include_ai = (data[9] != 0);
    uint8_t n = data[10];
    if (11 + static_cast<size_t>(n) > len) return false;
    out.room_name.assign(reinterpret_cast<const char *>(data + 11), n);
    return true;
}

inline std::vector<uint8_t> make_join_request(const std::string &player_name) {
    std::vector<uint8_t> b;
    push_u32(b, kNetProtocolMagic);
    b.push_back(static_cast<uint8_t>(NetPacketType::kJoinRequest));
    uint8_t n = static_cast<uint8_t>(player_name.size() > 32 ? 32 : player_name.size());
    b.push_back(n);
    b.insert(b.end(), player_name.data(), player_name.data() + n);
    return b;
}

inline std::vector<uint8_t> make_join_accept(uint8_t assigned_slot) {
    std::vector<uint8_t> b;
    push_u32(b, kNetProtocolMagic);
    b.push_back(static_cast<uint8_t>(NetPacketType::kJoinAccept));
    b.push_back(assigned_slot);
    return b;
}

inline std::vector<uint8_t> make_client_input_packet(uint8_t slot, uint32_t seq, uint32_t client_ms,
                                                     const PlayerInput &in) {
    std::vector<uint8_t> b;
    b.reserve(24);
    push_u32(b, kNetProtocolMagic);
    b.push_back(static_cast<uint8_t>(NetPacketType::kClientInput));
    b.push_back(slot);
    push_u32(b, seq);
    push_u32(b, client_ms);
    push_f32(b, in.throttle);
    push_f32(b, in.turn);
    uint8_t flags = (in.fire_pressed ? 1 : 0) | (in.fire_held ? 2 : 0);
    b.push_back(flags);
    return b;
}

inline bool parse_client_input_packet(const uint8_t *data, size_t len, uint8_t &out_slot,
                                      uint32_t &out_seq, uint32_t &out_client_ms, PlayerInput &out_in) {
    if (len < 23 || read_u32(data) != kNetProtocolMagic) return false;
    if (data[4] != static_cast<uint8_t>(NetPacketType::kClientInput)) return false;
    out_slot = data[5];
    out_seq = read_u32(data + 6);
    out_client_ms = read_u32(data + 10);
    out_in = PlayerInput{};
    out_in.throttle = read_f32(data + 14);
    out_in.turn = read_f32(data + 18);
    uint8_t flags = data[22];
    out_in.fire_pressed = (flags & 1) != 0;
    out_in.fire_held = (flags & 2) != 0;
    return true;
}

inline std::vector<uint8_t> wrap_world_snapshot_packet(uint32_t echo_client_ms,
                                                       const std::vector<uint8_t> &raw_snapshot) {
    std::vector<uint8_t> b;
    b.reserve(9 + raw_snapshot.size());
    push_u32(b, kNetProtocolMagic);
    b.push_back(static_cast<uint8_t>(NetPacketType::kWorldSnapshot));
    push_u32(b, echo_client_ms);
    b.insert(b.end(), raw_snapshot.begin(), raw_snapshot.end());
    return b;
}

inline bool unwrap_world_snapshot_packet(const uint8_t *data, size_t len,
                                         uint32_t &out_echo_ms,
                                         const uint8_t *&out_snap_ptr,
                                         size_t &out_snap_len) {
    if (len < 13 || read_u32(data) != kNetProtocolMagic) return false;
    if (data[4] != static_cast<uint8_t>(NetPacketType::kWorldSnapshot)) return false;
    out_echo_ms = read_u32(data + 5);
    out_snap_ptr = data + 9;
    out_snap_len = len - 9;
    return true;
}

} // namespace net_wire
} // namespace tank_trouble
