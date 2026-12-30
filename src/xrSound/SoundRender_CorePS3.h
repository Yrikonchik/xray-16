#pragma once

#include <atomic>
#include <mutex>
#include <thread>

#include "SoundRender_Core.h"
#include "ps3_audio.h"
#include "ps3_pcm.h"

class CSoundRender_TargetPS3;

class CSoundRender_CorePS3 : public CSoundRender_Core
{
    using inherited = CSoundRender_Core;

    // A dedicated feeder thread waits on libaudio block events and copies
    // pre-mixed blocks into the hardware ring. The main render thread mixes
    // ahead into this RAM queue (128 blocks = 682.7 ms, 256 KiB), so a slow
    // game frame cannot starve the 32-block (170.7 ms) hardware ring.
    static constexpr u32 kMixQueueBlocks = 128;

    struct FeederCopy
    {
        const float* data = nullptr;
        bool valid = false;
    };

    ps3audio::Port m_port;
    ps3audio::PcmLayout m_layout = {};
    ps3audio::PcmRing* m_ring = nullptr;
    xr_vector<CSoundRender_TargetPS3*> m_ps3_targets;
    float m_master_volume = 1.0f;
    bool m_audio_initialized = false;
    bool m_port_open = false;
    bool m_port_started = false;
    bool m_queue_created = false;
    u32 m_render_calls = 0;
    u32 m_mixed_blocks = 0;
    u32 m_feeder_blocks = 0;
    u32 m_feeder_timeouts = 0;
    u32 m_max_queue_count = 0;
    // Mix into normal cacheable RAM first, then copy once into libaudio's
    // ring block. Doing fill_silence + read-modify-write (+=) directly on
    // libaudio's hardware-shared buffer intermittently lost prefix writes.
    xr_vector<float> m_mix_scratch;

    xr_vector<float> m_mix_queue;
    xr_vector<float> m_feeder_scratch;
    std::mutex m_queue_mutex;
    std::thread m_feeder;
    std::atomic<bool> m_feeder_stop{ false };
    u32 m_queue_head = 0;
    u32 m_queue_tail = 0;
    u32 m_queue_count = 0;

    static bool mix_filler(float* block, const ps3audio::PcmLayout& layout, void* user);
    static bool copy_filler(float* block, const ps3audio::PcmLayout& layout, void* user);
    void close_audio();
    void fill_mix_queue();
    bool write_next_queued_block();
    void feeder_loop();
    void start_feeder();
    void stop_feeder();
    void pump_audio_main_fallback();

protected:
    void update_listener(const Fvector& P, const Fvector& D, const Fvector& N, const Fvector& R, float dt) override;

public:
    CSoundRender_CorePS3(CSoundManager& p);
    ~CSoundRender_CorePS3() override;

    void _initialize_devices_list() override;
    void _initialize() override;
    void _clear() override;
    void _restart() override;

    void render() override;
    void set_master_volume(float f) override;
};
