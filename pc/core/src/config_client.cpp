#include "treadmill/config_client.hpp"

#include <cstring>

namespace treadmill::config {

bool StreamAssembler::feed(const std::uint8_t* data, std::size_t size) noexcept {
    if (size > sizeof buf_ - len_) return false;
    std::memcpy(buf_ + len_, data, size);
    len_ += size;
    return true;
}

StreamAssembler::Result StreamAssembler::next(std::uint64_t& session, GameProfile& out) noexcept {
    Header h;
    const DecodeStatus hs = decode_header(buf_, len_, h);
    if (hs == DecodeStatus::Incomplete) return Result::NeedMore;
    if (hs != DecodeStatus::Ok || h.type != kTypeProf) return Result::Fatal;
    const std::size_t total = kHeaderBytes + h.length;
    if (len_ < total) return Result::NeedMore;
    const DecodeStatus ps = decode_prof(buf_, total, session, out);
    if (ps != DecodeStatus::Ok) return Result::Fatal;
    std::memmove(buf_, buf_ + total, len_ - total);
    len_ -= total;
    return Result::Profile;
}

} // namespace treadmill::config
