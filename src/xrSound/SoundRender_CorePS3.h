#pragma once

#include "SoundRender_Core.h"
#include "ps3_audio.h"
#include "ps3_pcm.h"

class CSoundRender_TargetPS3;

class CSoundRender_CorePS3 : public CSoundRender_Core
{
    using inherited = CSoundRender_Core;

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
    u32 m_pumped_blocks = 0;
    u32 m_empty_pumps = 0;
    u32 m_max_pump_blocks = 0;
    // Mix into normal cacheable RAM first, then copy once into libaudio's
    // ring block. Doing fill_silence + read-modify-write (+=) directly on
    // libaudio's hardware-shared buffer intermittently lost prefix writes.
    xr_vector<float> m_mix_scratch;

    static bool mix_filler(float* block, const ps3audio::PcmLayout& layout, void* user);
    void pump_audio();
    void close_audio();

protected:
    void update_listener(const Fvector& P, const Fvector& D, const Fvector& N, const Fvector& R, float dt) override;

public:
    CSoundRender_CorePS3(CSoundManager& p);

    void _initialize_devices_list() override;
    void _initialize() override;
    void _clear() override;
    void _restart() override;

    void render() override;
    void set_master_volume(float f) override;
};
