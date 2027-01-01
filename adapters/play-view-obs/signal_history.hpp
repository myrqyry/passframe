// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace appbridge::play {

enum class SignalState : uint8_t {
    NoSource,
    Ambiguous,
    Unavailable,
    Idle,
    Waiting,
    Live,
    Retired,
    Failed
};

enum class FenceKind : uint8_t {
    None,
    Polling,
    NativePending,
    Native,
    PollingFallback
};

enum class AudioKind : uint8_t {
    NotConfigured,
    Idle,
    ProviderUnavailable,
    Waiting,
    Receiving
};

enum class CapGlyph : uint8_t {
    None,
    SolidNative,
    OutlinePolling,
    TriangleFallback,
    PendingDash
};

inline SignalState parse_signal_state(std::string_view s) noexcept {
    if (s == "idle") return SignalState::Idle;
    if (s == "waiting") return SignalState::Waiting;
    if (s == "live") return SignalState::Live;
    if (s == "retired") return SignalState::Retired;
    if (s == "failed") return SignalState::Failed;
    return SignalState::Unavailable;
}

inline FenceKind parse_fence_kind(std::string_view s) noexcept {
    if (s == "none") return FenceKind::None;
    if (s == "polling") return FenceKind::Polling;
    if (s == "native-pending") return FenceKind::NativePending;
    if (s == "native") return FenceKind::Native;
    if (s == "polling-fallback") return FenceKind::PollingFallback;
    return FenceKind::None;
}

inline AudioKind parse_audio_kind(std::string_view s) noexcept {
    if (s == "not-configured") return AudioKind::NotConfigured;
    if (s == "idle") return AudioKind::Idle;
    if (s == "provider-unavailable") return AudioKind::ProviderUnavailable;
    if (s == "waiting") return AudioKind::Waiting;
    if (s == "receiving") return AudioKind::Receiving;
    return AudioKind::NotConfigured;
}

inline CapGlyph cap_glyph_for(FenceKind fence, uint64_t d_fallbacks) noexcept {
    if (d_fallbacks > 0 || fence == FenceKind::PollingFallback)
        return CapGlyph::TriangleFallback;
    if (fence == FenceKind::Native) return CapGlyph::SolidNative;
    if (fence == FenceKind::Polling) return CapGlyph::OutlinePolling;
    if (fence == FenceKind::NativePending) return CapGlyph::PendingDash;
    return CapGlyph::None;
}

struct HealthSample {
    std::string_view source_id{};
    int64_t epoch = 0;
    int64_t sample_ms = 0;
    SignalState state = SignalState::Idle;
    FenceKind fence = FenceKind::None;
    AudioKind audio = AudioKind::NotConfigured;
    int64_t received = 0;
    int64_t published = 0;
    int64_t dropped = 0;
    int64_t rejected = 0;
    int64_t fallbacks = 0;
    int64_t audio_blocks = 0;
};

struct TapeSlot {
    bool valid = false;
    bool epoch_splice = false;
    bool source_switch = false;
    bool gap_pause = false;
    SignalState state = SignalState::NoSource;
    FenceKind fence = FenceKind::None;
    AudioKind audio = AudioKind::NotConfigured;
    CapGlyph cap = CapGlyph::None;
    uint64_t d_received = 0;
    uint64_t d_published = 0;
    uint64_t d_dropped = 0;
    uint64_t d_rejected = 0;
    uint64_t d_fallbacks = 0;
    uint64_t d_audio_blocks = 0;
    double pub_rate_hz = 0.0;
    double audio_rate_hz = 0.0;
    int64_t epoch = 0;
};

// Fixed-capacity, allocation-free ring engine for dock telemetry visualization.
// Detects persistent-source epoch rollovers, scene/UUID switches, and counter
// regressions so deltas never underflow or synthesize spurious drop/publish spikes.
class SignalHistory {
public:
    static constexpr size_t kCapacity = 48;
    static constexpr int64_t kMinDtMs = 50;
    static constexpr int64_t kMaxDtMs = 2500;
    static constexpr double kMinScaleHz = 60.0;

    void push_status(SignalState status) noexcept {
        TapeSlot slot{};
        slot.valid = true;
        slot.state = status;
        slot.fence = FenceKind::None;
        slot.audio = AudioKind::NotConfigured;
        clear_baseline();
        last_status_ = status;
        append(slot);
    }

    void push_sample(const HealthSample &s) noexcept {
        const auto nonneg = [](int64_t v) noexcept -> uint64_t {
            return v > 0 ? static_cast<uint64_t>(v) : 0ULL;
        };
        const uint64_t rec = nonneg(s.received);
        const uint64_t pub = nonneg(s.published);
        const uint64_t drp = nonneg(s.dropped);
        const uint64_t rej = nonneg(s.rejected);
        const uint64_t flb = nonneg(s.fallbacks);
        const uint64_t aud = nonneg(s.audio_blocks);

        TapeSlot slot{};
        slot.valid = true;
        slot.state = s.state;
        slot.fence = s.fence;
        slot.audio = s.audio;
        slot.epoch = s.epoch;

        const bool source_changed = has_source_ && !same_source(s.source_id);
        const bool epoch_changed =
            have_baseline_ && !source_changed && s.epoch != last_epoch_;
        const bool regressed =
            have_baseline_ && !source_changed && !epoch_changed &&
            (rec < last_received_ || pub < last_published_ ||
             drp < last_dropped_ || rej < last_rejected_ ||
             flb < last_fallbacks_ || aud < last_audio_blocks_);

        if (source_changed) {
            slot.source_switch = true;
            ++source_switches_;
        } else if (epoch_changed || regressed) {
            slot.epoch_splice = true;
            ++epoch_splices_;
        }

        const int64_t dt_ms =
            have_baseline_ ? (s.sample_ms - last_sample_ms_) : 0;
        const bool dt_valid = dt_ms >= kMinDtMs && dt_ms <= kMaxDtMs;
        if (have_baseline_ && !source_changed && !epoch_changed && !regressed) {
            if (dt_ms > kMaxDtMs) {
                slot.gap_pause = true;
            } else {
                slot.d_received = rec - last_received_;
                slot.d_published = pub - last_published_;
                slot.d_dropped = drp - last_dropped_;
                slot.d_rejected = rej - last_rejected_;
                slot.d_fallbacks = flb - last_fallbacks_;
                slot.d_audio_blocks = aud - last_audio_blocks_;
                if (dt_valid) {
                    const double dt_s = static_cast<double>(dt_ms) / 1000.0;
                    slot.pub_rate_hz =
                        static_cast<double>(slot.d_published) / dt_s;
                    slot.audio_rate_hz =
                        static_cast<double>(slot.d_audio_blocks) / dt_s;
                }
            }
        }

        slot.cap = cap_glyph_for(slot.fence, slot.d_fallbacks);
        store_source(s.source_id);
        last_epoch_ = s.epoch;
        last_sample_ms_ = s.sample_ms;
        last_received_ = rec;
        last_published_ = pub;
        last_dropped_ = drp;
        last_rejected_ = rej;
        last_fallbacks_ = flb;
        last_audio_blocks_ = aud;
        last_status_ = s.state;
        have_baseline_ = true;
        append(slot);
    }

    size_t size() const noexcept { return count_; }
    bool empty() const noexcept { return count_ == 0; }
    uint64_t epoch_splices() const noexcept { return epoch_splices_; }
    uint64_t source_switches() const noexcept { return source_switches_; }
    SignalState latest_state() const noexcept { return last_status_; }

    const TapeSlot &at(size_t logical_index) const noexcept {
        const size_t start = (head_ + kCapacity - count_) % kCapacity;
        return slots_[(start + logical_index) % kCapacity];
    }

    const TapeSlot &latest() const noexcept { return at(count_ - 1); }

    double peak_pub_rate_hz() const noexcept {
        double peak = kMinScaleHz;
        for (size_t i = 0; i < count_; ++i) {
            const double r = at(i).pub_rate_hz;
            if (std::isfinite(r) && r > peak) peak = r;
        }
        return peak;
    }

    std::string tooltip_summary() const {
        if (count_ == 0) return "No telemetry samples yet.";
        const TapeSlot &cur = latest();
        if (cur.state == SignalState::NoSource)
            return "No visible AppBridge display source in the active scene.";
        if (cur.state == SignalState::Ambiguous)
            return "Multiple visible AppBridge display sources. Hide one for unambiguous telemetry.";
        if (cur.state == SignalState::Unavailable)
            return "Display health unavailable for this backend or module version.";
        char buf[320];
        const char *fence_name =
            cur.fence == FenceKind::Native ? "native" :
            cur.fence == FenceKind::NativePending ? "native-pending" :
            cur.fence == FenceKind::Polling ? "polling" :
            cur.fence == FenceKind::PollingFallback ? "polling-fallback" : "none";
        const char *audio_name =
            cur.audio == AudioKind::Receiving ? "receiving" :
            cur.audio == AudioKind::Waiting ? "waiting" :
            cur.audio == AudioKind::ProviderUnavailable ? "provider-unavailable" :
            cur.audio == AudioKind::Idle ? "idle" : "not-configured";
        std::snprintf(
            buf, sizeof(buf),
            "Epoch %lld · %.1f pub/s · +%llu pub / +%llu drop / +%llu rej / +%llu fb\n"
            "Fence: %s · Audio: %s (+%llu blk) · Splices: %llu",
            static_cast<long long>(cur.epoch),
            cur.pub_rate_hz,
            static_cast<unsigned long long>(cur.d_published),
            static_cast<unsigned long long>(cur.d_dropped),
            static_cast<unsigned long long>(cur.d_rejected),
            static_cast<unsigned long long>(cur.d_fallbacks),
            fence_name,
            audio_name,
            static_cast<unsigned long long>(cur.d_audio_blocks),
            static_cast<unsigned long long>(epoch_splices_));
        return std::string(buf);
    }

private:
    static constexpr size_t kMaxSourceId = 64;
    std::array<TapeSlot, kCapacity> slots_{};
    size_t head_ = 0;
    size_t count_ = 0;

    bool have_baseline_ = false;
    bool has_source_ = false;
    std::array<char, kMaxSourceId> source_id_{};
    size_t source_id_len_ = 0;
    bool source_id_truncated_ = false;
    int64_t last_epoch_ = 0;
    int64_t last_sample_ms_ = 0;
    uint64_t last_received_ = 0;
    uint64_t last_published_ = 0;
    uint64_t last_dropped_ = 0;
    uint64_t last_rejected_ = 0;
    uint64_t last_fallbacks_ = 0;
    uint64_t last_audio_blocks_ = 0;
    uint64_t epoch_splices_ = 0;
    uint64_t source_switches_ = 0;
    SignalState last_status_ = SignalState::NoSource;

    void clear_baseline() noexcept {
        have_baseline_ = false;
        has_source_ = false;
        source_id_len_ = 0;
        source_id_truncated_ = false;
    }

    bool same_source(std::string_view id) const noexcept {
        if (source_id_truncated_ || id.size() > kMaxSourceId) return false;
        return id.size() == source_id_len_ &&
               std::equal(id.begin(), id.end(), source_id_.begin());
    }

    void store_source(std::string_view id) noexcept {
        has_source_ = true;
        if (id.size() > kMaxSourceId) {
            source_id_len_ = 0;
            source_id_truncated_ = true;
            return;
        }
        source_id_truncated_ = false;
        source_id_len_ = id.size();
        std::copy(id.begin(), id.end(), source_id_.begin());
    }

    void append(const TapeSlot &slot) noexcept {
        slots_[head_] = slot;
        head_ = (head_ + 1) % kCapacity;
        if (count_ < kCapacity) ++count_;
    }
};

} // namespace appbridge::play
