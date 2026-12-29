// SPDX-License-Identifier: GPL-3.0-or-later
// Explicit loopback-only qualification, not a production network source.
#include <ratcast/ratcast.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

namespace {
constexpr uint32_t stream_id = 1;
constexpr size_t max_bytes = 4 * 1024 * 1024;
constexpr size_t chunk = RATCAST_DATA_FRAME_SIZE;
struct Node {
    rats_t handle = nullptr;
    ~Node() { if (handle) rats_destroy(handle); }
    Node() = default;
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;
};
struct Receiver {
    ratcast_t media = nullptr;
    std::vector<unsigned char> bytes;
    std::atomic<size_t> received{0};
    std::atomic<bool> subscribed{false}, failed{false};
};
void announced(void* context, const char* peer, const ratcast_stream_t* stream) {
    auto& r = *static_cast<Receiver*>(context);
    if (stream->id != stream_id || stream->codec != RATCAST_CODEC_MPEG_TS) return;
    if (ratcast_subscribe(r.media, peer, stream_id, 30000) != RATCAST_OK)
        r.failed = true;
    else
        r.subscribed = true;
}
void frame_received(void* context, const char*, const ratcast_frame_t* frame) {
    auto& r = *static_cast<Receiver*>(context);
    const auto pos = r.received.load(std::memory_order_relaxed);
    if (r.failed || pos >= r.bytes.size() || frame->stream != stream_id ||
        frame->number != pos / chunk || !frame->data ||
        frame->size != std::min(chunk, r.bytes.size() - pos)) {
        r.failed = true;
        return;
    }
    std::memcpy(r.bytes.data() + pos, frame->data, frame->size);
    r.received.store(pos + frame->size, std::memory_order_release);
}
template <typename Predicate>
bool wait_for(Receiver& r, Predicate ready) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!r.failed && std::chrono::steady_clock::now() < end) {
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}
int run(const char* input, const char* output) {
    std::ifstream in(input, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(max_bytes) || size % 188 != 0)
        return 1;
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), size)) return 1;
    Receiver r;
    r.bytes.resize(bytes.size());
    {
        Node sender, viewer;
        rats_config_t cfg{};
        cfg.protocol = "appbridge-media-test/1";
        cfg.bind_address = "127.0.0.1";
        cfg.disable_network_monitor = 1;
        sender.handle = rats_create(&cfg);
        cfg.dial_only = 1;
        viewer.handle = rats_create(&cfg);
        if (!sender.handle || !viewer.handle) return 2;
        ratcast_t tx = nullptr;
        ratcast_handlers_t handlers{};
        handlers.user = &r;
        handlers.stream_announced = announced;
        handlers.frame_received = frame_received;
        ratcast_stream_t desc{};
        desc.id = stream_id;
        desc.codec = RATCAST_CODEC_MPEG_TS;
        desc.lifetime_us = 500000;
        desc.label = "appbridge-test";
        if (ratcast_attach(sender.handle, nullptr, nullptr, &tx) != RATCAST_OK ||
            ratcast_attach(viewer.handle, &handlers, nullptr, &r.media) != RATCAST_OK ||
            ratcast_add_stream(tx, &desc, nullptr) != RATCAST_OK ||
            rats_start(sender.handle) != RATS_OK || rats_start(viewer.handle) != RATS_OK ||
            rats_connect(viewer.handle, "127.0.0.1", rats_listen_port(sender.handle)) != RATS_OK)
            return 2;
        if (!wait_for(r, [&] { return r.subscribed.load(); })) return 3;
        if (!wait_for(r, [&] {
            ratcast_outgoing_stats_t stats{};
            return ratcast_outgoing_stats(tx, stream_id, &stats) == RATCAST_OK &&
                   stats.subscribers == 1;
        })) return 3;
        for (size_t pos = 0; pos < bytes.size(); pos += chunk) {
            if (r.failed) return 4;
            ratcast_frame_t f{};
            f.stream = stream_id;
            f.number = pos / chunk;
            f.capture_time_us = ratcast_now_us();
            f.keyframe = 1;
            f.data = bytes.data() + pos;
            f.size = std::min(chunk, bytes.size() - pos);
            if (ratcast_send_frame(tx, &f) != RATCAST_OK) return 4;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!wait_for(r, [&] { return r.received.load(std::memory_order_acquire) == bytes.size(); }))
            return 5;
    } // Destroy both nodes before examining or writing callback-owned storage.
    if (r.failed || r.bytes != bytes) return 6;
    std::ofstream out(output, std::ios::binary | std::ios::trunc);
    if (!out.write(reinterpret_cast<const char*>(r.bytes.data()), r.bytes.size())) return 7;
    out.close();
    if (!out) return 7;
    std::cout << "Ratcast loopback: " << bytes.size() << " identical MPEG-TS bytes\n";
    return 0;
}
}
int main(int argc, char** argv) {
    if (argc != 3) { std::cerr << "Usage: appbridge-ratcast-loopback input.ts output.ts\n"; return 1; }
    rats_set_log_level(RATS_LOG_WARN);
    const int status = run(argv[1], argv[2]);
    if (status) std::cerr << "Ratcast loopback failed: " << status << '\n';
    return status;
}
