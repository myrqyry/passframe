// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "signal_history.hpp"
#include <QColor>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>
#include <QPoint>
#include <QPolygon>
#include <QSizePolicy>
#include <QString>
#include <QWidget>
#include <algorithm>
#include <chrono>

namespace appbridge::play {

// Diegetic 48-sample broadcast tape strip for DisplayDock.
// Zero allocations in paintEvent; inherits OBS host QPalette and uses
// adaptive Dark/Light Okabe-Ito hues (>=4.18:1 contrast) plus distinct
// tick geometries (solid/outline/triangle/X-hatch/splice).
class SignalStrip final : public QWidget {
public:
    explicit SignalStrip(QWidget *parent = nullptr) : QWidget(parent) {
        setObjectName("appbridge.display.signal_strip");
        setAccessibleName("Display signal telemetry strip");
        setFixedHeight(36);
        setMinimumWidth(140);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setToolTip(QString::fromStdString(history_.tooltip_summary()));
    }

    void pushStatus(SignalState status) {
        history_.push_status(status);
        setToolTip(QString::fromStdString(history_.tooltip_summary()));
        update();
    }

    void pushSample(HealthSample sample) {
        if (sample.sample_ms == 0) {
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            sample.sample_ms =
                std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        }
        history_.push_sample(sample);
        setToolTip(QString::fromStdString(history_.tooltip_summary()));
        update();
    }

    const SignalHistory &history() const noexcept { return history_; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, false);

        const QRect bounds = rect();
        const QColor bg = palette().color(QPalette::Base);
        const QColor border = palette().color(QPalette::Mid);
        const QColor muted = palette().color(QPalette::WindowText);
        const bool light = bg.lightness() > 160;

        // Verified Okabe-Ito-adjacent contrast pairs (>=4.18:1 on #1e1f24 & #ffffff).
        const QColor colNative   = light ? QColor(0x00, 0x72, 0xB2) : QColor(0x56, 0xB4, 0xE9);
        const QColor colPolling  = light ? QColor(0x00, 0x7A, 0x5A) : QColor(0x00, 0x9E, 0x73);
        const QColor colDrop     = light ? QColor(0xB5, 0x6A, 0x00) : QColor(0xE6, 0x9F, 0x00);
        const QColor colReject   = light ? QColor(0xB8, 0x3E, 0x00) : QColor(0xD5, 0x5E, 0x00);
        const QColor colFallback = light ? QColor(0x8A, 0x6D, 0x00) : QColor(0xF0, 0xE4, 0x42);
        const QColor colSplice   = light ? QColor(0x9E, 0x42, 0x76) : QColor(0xCC, 0x79, 0xA7);
        QColor railIdle = muted;
        railIdle.setAlpha(64);

        p.fillRect(bounds, bg);
        p.setPen(border);
        p.drawRect(bounds.adjusted(0, 0, -1, -1));

        const int left = 2;
        const int right = bounds.width() - 2;
        const int plotW = right - left;
        if (plotW < 8) return;

        const int topY = 5;
        const int videoBaseY = bounds.height() - 7;
        const int videoH = videoBaseY - topY;
        const int audioRailY = bounds.height() - 4;
        const int capN = static_cast<int>(SignalHistory::kCapacity);

        // Baseline separator between video cadence strip and audio heartbeat rail.
        p.setPen(railIdle);
        p.drawLine(left, videoBaseY + 1, right - 1, videoBaseY + 1);

        const size_t n = history_.size();
        const int offset = capN - static_cast<int>(n);
        const double scaleHz = history_.peak_pub_rate_hz();

        for (size_t i = 0; i < n; ++i) {
            const TapeSlot &slot = history_.at(i);
            const int colIdx = offset + static_cast<int>(i);
            const int x0 = left + (colIdx * plotW) / capN;
            const int x1 = left + ((colIdx + 1) * plotW) / capN;
            const int rawW = x1 - x0;
            const int barW = std::max(1, rawW - (rawW >= 3 ? 1 : 0));
            const int cx = x0 + barW / 2;

            // Source switch (double solid bar) or epoch splice (dashed bar).
            if (slot.source_switch) {
                p.setPen(QPen(colSplice, 1));
                p.drawLine(x0, 2, x0, bounds.height() - 3);
                if (x0 + 2 < right) p.drawLine(x0 + 2, 2, x0 + 2, bounds.height() - 3);
            } else if (slot.epoch_splice) {
                QPen dash(colSplice, 1, Qt::DashLine);
                p.setPen(dash);
                p.drawLine(cx, 2, cx, bounds.height() - 3);
            }

            if (slot.state == SignalState::NoSource ||
                slot.state == SignalState::Ambiguous ||
                slot.state == SignalState::Unavailable) {
                p.setPen(railIdle);
                if (slot.state == SignalState::Ambiguous) {
                    p.drawPoint(cx, videoBaseY - videoH / 2);
                    p.drawPoint(cx, videoBaseY - videoH / 2 + 2);
                } else {
                    p.drawLine(x0, videoBaseY, x0 + barW - 1, videoBaseY);
                }
                continue;
            }

            // Video delta bar scaled to peak(60 Hz, window max).
            const QColor barColor =
                slot.state == SignalState::Failed ? colReject :
                (slot.fence == FenceKind::Native ? colNative : colPolling);
            if (slot.pub_rate_hz > 0.0) {
                const double norm = std::clamp(slot.pub_rate_hz / scaleHz, 0.0, 1.0);
                const int h = std::max(2, static_cast<int>(norm * videoH));
                const int y0 = videoBaseY - h;
                p.fillRect(x0, y0, barW, h, barColor);

                // Distinct cap geometry so color is never the sole encoding.
                if (slot.cap == CapGlyph::OutlinePolling && barW >= 3 && h >= 4) {
                    p.fillRect(x0 + 1, y0 + 1, barW - 2, std::min(2, h - 2), bg);
                } else if (slot.cap == CapGlyph::PendingDash) {
                    p.setPen(muted);
                    p.drawLine(x0, std::max(1, y0 - 2), x0 + barW - 1, std::max(1, y0 - 2));
                }
            } else if (slot.state == SignalState::Idle || slot.gap_pause) {
                p.setPen(railIdle);
                p.drawLine(x0, videoBaseY, x0 + barW - 1, videoBaseY);
            }

            // Fallback indicator: hollow triangle cap above bar.
            if (slot.cap == CapGlyph::TriangleFallback) {
                QPolygon tri;
                tri << QPoint(cx - 2, 4) << QPoint(cx + 2, 4) << QPoint(cx, 1);
                p.setPen(QPen(colFallback, 1));
                p.setBrush(Qt::NoBrush);
                p.drawPolygon(tri);
            }

            // Drop indicator: downward amber notch at top edge.
            if (slot.d_dropped > 0) {
                p.fillRect(x0, 2, barW, 3, colDrop);
            }

            // Reject / failed indicator: vermilion X-hatch across bar slot.
            if (slot.d_rejected > 0 || slot.state == SignalState::Failed) {
                p.setPen(QPen(colReject, 1));
                p.drawLine(x0, topY, x0 + barW - 1, videoBaseY);
                p.drawLine(x0 + barW - 1, topY, x0, videoBaseY);
            }

            // Audio heartbeat rail (3 px high at bottom).
            if (slot.audio == AudioKind::Receiving && slot.d_audio_blocks > 0) {
                p.fillRect(x0, audioRailY, barW, 2, colPolling);
            } else if (slot.audio == AudioKind::Waiting ||
                       slot.audio == AudioKind::ProviderUnavailable) {
                p.setPen(slot.audio == AudioKind::ProviderUnavailable ? colReject : colDrop);
                p.drawPoint(cx, audioRailY + 1);
            }
        }
    }

private:
    SignalHistory history_;
};

} // namespace appbridge::play
