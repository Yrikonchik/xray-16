#include "stdafx.h"

#include "SoundRender_CorePS3.h"
#include "SoundRender_TargetPS3.h"

CSoundRender_CorePS3::CSoundRender_CorePS3(CSoundManager& p)
    : CSoundRender_Core(p)
{
}

void CSoundRender_CorePS3::_initialize_devices_list()
{
    bPresent = true;
}

void CSoundRender_CorePS3::close_audio()
{
    if (m_ring)
    {
        xr_delete(m_ring);
        m_ring = nullptr;
    }
    if (m_port_started)
    {
        ps3audio::stop_port(m_port);
        m_port_started = false;
    }
    if (m_port_open)
    {
        if (m_queue_created)
            ps3audio::detach_event_queue(m_port);
        ps3audio::close_port(m_port);
        m_port_open = false;
    }
    if (m_queue_created)
    {
        ps3audio::destroy_event_queue(m_port);
        m_queue_created = false;
    }
    if (m_audio_initialized)
    {
        ps3audio::quit();
        m_audio_initialized = false;
    }
    m_port = ps3audio::Port();
}

void CSoundRender_CorePS3::_initialize()
{
    ZoneScoped;

    const s32 init_rc = ps3audio::init();
    if (init_rc != 0)
    {
        Msg("! SOUND: PS3 audioInit failed (%d)", (int)init_rc);
        bPresent = false;
        return;
    }
    m_audio_initialized = true;

    s32 rc = ps3audio::open_port(m_port, AUDIO_PORT_2CH, AUDIO_BLOCK_8, 1.0f);
    if (rc == 0)
    {
        m_port_open = true;
        rc = ps3audio::read_config(m_port);
    }
    if (rc == 0)
    {
        rc = ps3audio::create_event_queue(m_port);
        if (rc == 0)
            m_queue_created = true;
    }
    if (rc == 0)
        rc = ps3audio::attach_event_queue(m_port);
    if (rc == 0)
        rc = ps3audio::drain_events(m_port);
    if (rc != 0 || m_port.data == nullptr)
    {
        Msg("! SOUND: PS3 libaudio setup failed (%d)", (int)rc);
        close_audio();
        bPresent = false;
        return;
    }

    m_layout.channels = static_cast<u32>(m_port.config.channelCount);
    m_layout.block_count = static_cast<u32>(m_port.config.numBlocks);
    m_layout.block_frames = ps3audio::kPcmBlockFrames;
    m_ring = xr_new<ps3audio::PcmRing>(m_port.data, m_layout);
    if (!m_ring->valid() || !m_ring->start())
    {
        Msg("! SOUND: PS3 libaudio invalid ring layout");
        close_audio();
        bPresent = false;
        return;
    }

    supports_float_pcm = psSoundFlags.test(ss_UseFloat32);
    m_dump = std::fopen("/dev_hdd0/tmp/ps3_sound_mix.raw", "wb");
    m_dump_blocks = 0;
    inherited::_initialize();

    for (u32 tit = 0; tit < u32(psSoundTargets); ++tit)
    {
        CSoundRender_TargetPS3* const target = xr_new<CSoundRender_TargetPS3>();
        if (target->_initialize())
        {
            m_ps3_targets.emplace_back(target);
            s_targets.emplace_back(target);
        }
        else
        {
            target->_destroy();
            xr_delete(target);
            break;
        }
    }

    for (u32 i = 0; i < m_layout.block_count; ++i)
        m_ring->write_next(mix_filler, this);
    if (ps3audio::start_port(m_port) != 0)
    {
        Msg("! SOUND: PS3 audioPortStart failed");
        close_audio();
        bPresent = false;
        return;
    }
    m_port_started = true;

    Msg("* SOUND: PS3 libaudio: port %u, %lu ch, %lu blocks, %u targets, %s PCM",
        (unsigned)m_port.number, (unsigned long)m_port.config.channelCount,
        (unsigned long)m_port.config.numBlocks, (unsigned)m_ps3_targets.size(),
        supports_float_pcm ? "float32" : "pcm16");
}

void CSoundRender_CorePS3::_restart()
{
    inherited::_restart();
}

void CSoundRender_CorePS3::_clear()
{
    if (m_dump != nullptr)
    {
        std::fclose(m_dump);
        m_dump = nullptr;
        Msg("[ps3] sound core: dumped %u mixed blocks to /dev_hdd0/tmp/ps3_sound_mix.raw",
            (unsigned)m_dump_blocks);
    }
    if (m_render_calls != 0)
        Msg("[ps3] sound core: renders %u, emptied blocks %u, empty renders %u, max blocks/render %u, "
            "ring underruns %u",
            (unsigned)m_render_calls, (unsigned)m_pumped_blocks, (unsigned)m_empty_pumps,
            (unsigned)m_max_pump_blocks, m_ring ? (unsigned)m_ring->underrun_blocks() : 0u);
    for (auto* target : m_ps3_targets)
    {
        target->_destroy();
        xr_delete(target);
    }
    m_ps3_targets.clear();
    s_targets.clear();
    close_audio();
    inherited::_clear();
}

void CSoundRender_CorePS3::update_listener(const Fvector& P, const Fvector& D, const Fvector& N, const Fvector& R,
    float dt)
{
    inherited::update_listener(P, D, N, R, dt);
}

void CSoundRender_CorePS3::set_master_volume(float f)
{
    clamp(f, 0.0f, 1.0f);
    m_master_volume = f;
}

bool CSoundRender_CorePS3::mix_filler(float* block, const ps3audio::PcmLayout& layout, void* user)
{
    CSoundRender_CorePS3* const self = static_cast<CSoundRender_CorePS3*>(user);
    ps3audio::fill_silence(block, layout.block_frames, layout.channels);
    for (CSoundRender_TargetPS3* target : self->m_ps3_targets)
    {
        if (target->get_emitter() && target->get_Rendering())
            target->mix(block, layout.block_frames);
    }
    if (self->m_master_volume != 1.0f)
        ps3audio::scale_block(block, layout.block_frames, layout.channels, self->m_master_volume);
    if (self->m_dump != nullptr && self->m_dump_blocks < 320)
    {
        std::fwrite(block, sizeof(float), static_cast<size_t>(layout.block_frames) * layout.channels,
            self->m_dump);
        std::fflush(self->m_dump);
        ++self->m_dump_blocks;
    }
    return true;
}

void CSoundRender_CorePS3::pump_audio()
{
    if (!m_ring)
        return;
    ++m_render_calls;
    u32 pumped = 0;
    for (u32 i = 0; i < 64; ++i)
    {
        bool received = false;
        // A nonzero timeout is required for polling; 0 means "no timeout" in LV2.
        if (ps3audio::wait_event(m_port, 1, received) != 0 || !received)
            break;
        if (m_ring->write_next(mix_filler, this) == nullptr)
            break;
        ++pumped;
    }
    m_pumped_blocks += pumped;
    if (pumped == 0)
        ++m_empty_pumps;
    if (pumped > m_max_pump_blocks)
        m_max_pump_blocks = pumped;
}

void CSoundRender_CorePS3::render()
{
    inherited::render();
    pump_audio();
}
