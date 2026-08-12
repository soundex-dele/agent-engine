#include "agent_engine/runtime/agent_id_generator.h"

#include <array>
#include <random>
#include <sstream>
#include <iomanip>

namespace agent_engine {

namespace {

// Format a single byte as two lowercase hex digits into the stream.
void appendHexByte(std::ostringstream& ss, unsigned char byte) {
    ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(byte);
}

}  // namespace

std::string AgentIdGenerator::generate() {
    // A v4 UUID is 16 random bytes with two nibbles fixed (version + variant).
    std::array<unsigned char, 16> bytes;

    // Use std::random_device to obtain a non-deterministic seed, then drive a
    // fast Mersenne Twister for the 16 bytes. random_device may be slow on
    // some platforms; we seed mt19937 once per call from it (acceptable for
    // agent-id generation which happens rarely).
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<unsigned int> dist(0, 255);

    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<unsigned char>(dist(gen));
    }

    // RFC 4122 v4:
    //   - byte[6] high nibble -> 4 (version)
    //   - byte[8] high nibble -> one of 8/9/a/b (variant)
    bytes[6] = (bytes[6] & 0x0F) | 0x40;  // version 4
    bytes[8] = (bytes[8] & 0x3F) | 0x80;  // variant 10xxxxxx

    // Render as 8-4-4-4-12 lowercase hex.
    std::ostringstream ss;
    appendHexByte(ss, bytes[0]);
    appendHexByte(ss, bytes[1]);
    appendHexByte(ss, bytes[2]);
    appendHexByte(ss, bytes[3]);
    ss << '-';
    appendHexByte(ss, bytes[4]);
    appendHexByte(ss, bytes[5]);
    ss << '-';
    appendHexByte(ss, bytes[6]);
    appendHexByte(ss, bytes[7]);
    ss << '-';
    appendHexByte(ss, bytes[8]);
    appendHexByte(ss, bytes[9]);
    ss << '-';
    appendHexByte(ss, bytes[10]);
    appendHexByte(ss, bytes[11]);
    appendHexByte(ss, bytes[12]);
    appendHexByte(ss, bytes[13]);
    appendHexByte(ss, bytes[14]);
    appendHexByte(ss, bytes[15]);

    return ss.str();
}

}  // namespace agent_engine
