#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Call open/close outside the realtime callback. One producer thread per handle.
int appbridge_pcm_open(const char *bus);
void appbridge_pcm_close(int fd);
// Returns 1 on delivery to kernel queue, 0 on drop/error. Never waits for OBS.
int appbridge_pcm_send(int fd,const float *interleaved_stereo,uint32_t frames,uint64_t first_sample_monotonic_ns);
// Native-rate variant (44100 or 48000 Hz); existing v1 callers remain compatible.
int appbridge_pcm_send_rate(int fd,const float *interleaved_stereo,uint32_t frames,uint64_t first_sample_monotonic_ns,uint32_t hz);
// Isolated diagnostic only; receiver must explicitly enable the ATT1 suffix.
// callback_ns is observed CLOCK_MONOTONIC callback entry, not sample presentation.
int appbridge_pcm_send_rate_traced(int fd,const float *interleaved_stereo,uint32_t frames,uint64_t first_sample_monotonic_ns,uint32_t hz,uint64_t callback_ns);
// Optional single-producer frame telemetry; same close function as PCM.
int appbridge_frame_open(void);
int appbridge_frame_send(int fd,uint64_t sequence,uint64_t draw_ns,uint64_t swap_ns,uint64_t done_ns);
#ifdef __cplusplus
}
#endif
