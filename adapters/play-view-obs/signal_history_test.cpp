// SPDX-License-Identifier: GPL-3.0-or-later
#include "signal_history.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

static bool near(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

int main() {
    using namespace appbridge::play;

    // 1. Parser checks
    assert(parse_signal_state("live") == SignalState::Live);
    assert(parse_signal_state("idle") == SignalState::Idle);
    assert(parse_signal_state("waiting") == SignalState::Waiting);
    assert(parse_signal_state("retired") == SignalState::Retired);
    assert(parse_signal_state("failed") == SignalState::Failed);
    assert(parse_signal_state("bogus") == SignalState::Unavailable);

    assert(parse_fence_kind("native") == FenceKind::Native);
    assert(parse_fence_kind("polling") == FenceKind::Polling);
    assert(parse_fence_kind("native-pending") == FenceKind::NativePending);
    assert(parse_fence_kind("polling-fallback") == FenceKind::PollingFallback);
    assert(parse_fence_kind("none") == FenceKind::None);
    assert(parse_fence_kind("unknown") == FenceKind::None);

    assert(parse_audio_kind("receiving") == AudioKind::Receiving);
    assert(parse_audio_kind("waiting") == AudioKind::Waiting);
    assert(parse_audio_kind("provider-unavailable") == AudioKind::ProviderUnavailable);
    assert(parse_audio_kind("idle") == AudioKind::Idle);
    assert(parse_audio_kind("not-configured") == AudioKind::NotConfigured);

    // 2. Empty tooltip
    {
        SignalHistory h;
        assert(h.empty());
        assert(h.size() == 0);
        assert(h.tooltip_summary() == "No telemetry samples yet.");
    }

    // 3. Baseline clamping & 500ms rates
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 4200, 4200, 3, 1, 0, 900});
        assert(h.size() == 1);
        assert(h.latest().d_published == 0);
        assert(h.latest().d_received == 0);
        assert(h.latest().d_dropped == 0);
        assert(near(h.latest().pub_rate_hz, 0.0));
        assert(h.latest().cap == CapGlyph::SolidNative);
        assert(!h.latest().epoch_splice);
        assert(!h.latest().source_switch);

        h.push_sample({"uuid-a", 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 4235, 4230, 5, 1, 0, 925});
        assert(h.latest().d_received == 35);
        assert(h.latest().d_published == 30);
        assert(h.latest().d_dropped == 2);
        assert(h.latest().d_audio_blocks == 25);
        assert(near(h.latest().pub_rate_hz, 60.0));
        assert(near(h.latest().audio_rate_hz, 50.0));
        assert(h.tooltip_summary().find("Epoch 1") != std::string::npos);
        assert(h.tooltip_summary().find("60.0 pub/s") != std::string::npos);
    }

    // 4. Epoch rollover splice (no underflow)
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 100, 100, 0, 0, 0, 50});
        h.push_sample({"uuid-a", 2, 1500, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 5, 5, 0, 0, 0, 2});
        assert(h.latest().epoch_splice);
        assert(!h.latest().source_switch);
        assert(h.latest().d_published == 0);
        assert(h.latest().d_received == 0);
        assert(near(h.latest().pub_rate_hz, 0.0));
        assert(h.epoch_splices() == 1);
    }

    // 5. Counter regression splice within same epoch
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 3, 1000, SignalState::Live, FenceKind::Polling, AudioKind::Idle, 50, 50, 0, 0, 0, 0});
        h.push_sample({"uuid-a", 3, 1500, SignalState::Live, FenceKind::Polling, AudioKind::Idle, 49, 50, 0, 0, 0, 0});
        assert(h.latest().epoch_splice);
        assert(h.latest().d_published == 0);
        assert(h.latest().cap == CapGlyph::OutlinePolling);
        assert(h.epoch_splices() == 1);
    }

    // 6. Fallback triangle cap (via delta or fence kind)
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Idle, 10, 10, 0, 0, 0, 0});
        h.push_sample({"uuid-a", 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Idle, 20, 20, 0, 0, 1, 0});
        assert(h.latest().d_fallbacks == 1);
        assert(h.latest().cap == CapGlyph::TriangleFallback);
        h.push_sample({"uuid-a", 1, 2000, SignalState::Live, FenceKind::PollingFallback, AudioKind::Idle, 30, 30, 0, 0, 1, 0});
        assert(h.latest().cap == CapGlyph::TriangleFallback);
    }

    // 7. UUID source switch
    {
        SignalHistory h;
        h.push_sample({"uuid-one", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 50, 50, 0, 0, 0, 10});
        h.push_sample({"uuid-two", 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 10, 10, 0, 0, 0, 2});
        assert(h.latest().source_switch);
        assert(!h.latest().epoch_splice);
        assert(h.latest().d_published == 0);
        assert(h.source_switches() == 1);
    }

    // 8. >2500ms gap pause
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 100, 100, 0, 0, 0, 50});
        h.push_sample({"uuid-a", 1, 4000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 280, 280, 0, 0, 0, 200});
        assert(h.latest().gap_pause);
        assert(h.latest().d_published == 0);
        assert(near(h.latest().pub_rate_hz, 0.0));
    }

    // 9. Negative counter clamp
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Idle, -5, -10, -2, -1, -1, -9});
        h.push_sample({"uuid-a", 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Idle, 5, 10, 0, 0, 0, 0});
        assert(h.latest().d_received == 5);
        assert(h.latest().d_published == 10);
        assert(h.latest().d_dropped == 0);
        assert(near(h.latest().pub_rate_hz, 20.0));
    }

    // 10. Status-gap clear
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 100, 100, 0, 0, 0, 50});
        h.push_status(SignalState::NoSource);
        assert(h.latest_state() == SignalState::NoSource);
        h.push_sample({"uuid-a", 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 110, 110, 0, 0, 0, 55});
        assert(!h.latest().source_switch);
        assert(!h.latest().epoch_splice);
        assert(h.latest().d_published == 0);
    }

    // 11. 48-slot FIFO wraparound
    {
        SignalHistory h;
        for (int i = 0; i < 60; ++i) {
            h.push_sample({"uuid-a", 1, 1000 + i * 500, SignalState::Live, FenceKind::Native, AudioKind::Idle, i * 10, i * 10, 0, 0, 0, 0});
        }
        assert(h.size() == SignalHistory::kCapacity);
        assert(h.latest().d_published == 10);
        assert(near(h.latest().pub_rate_hz, 20.0));
        assert(h.at(0).d_published == 10);
    }

    // 12. >64-byte UUID truncation non-aliasing
    {
        const std::string long_a(70, 'a');
        std::string long_b(70, 'a');
        long_b[69] = 'b';
        SignalHistory h;
        h.push_sample({long_a, 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Idle, 100, 100, 0, 0, 0, 0});
        h.push_sample({long_b, 1, 1500, SignalState::Live, FenceKind::Native, AudioKind::Idle, 110, 110, 0, 0, 0, 0});
        assert(h.latest().source_switch);
        assert(h.latest().d_published == 0);
    }

    // 13. Same-ms dt=0 zero-div guard
    {
        SignalHistory h;
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 10, 10, 0, 0, 0, 5});
        h.push_sample({"uuid-a", 1, 1000, SignalState::Live, FenceKind::Native, AudioKind::Receiving, 15, 15, 0, 0, 0, 8});
        assert(std::isfinite(h.latest().pub_rate_hz));
        assert(std::isfinite(h.latest().audio_rate_hz));
        assert(near(h.latest().pub_rate_hz, 0.0));
        assert(h.latest().d_published == 5);
        assert(h.latest().d_audio_blocks == 3);
    }

    std::printf("SIGNAL_HISTORY_TEST PASS (sizeof=%zu)\n", sizeof(SignalHistory));
    return 0;
}
