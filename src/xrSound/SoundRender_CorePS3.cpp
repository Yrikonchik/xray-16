#include "stdafx.h"

#include <cstring>

#include "SoundRender_CorePS3.h"
#include "SoundRender_TargetPS3.h"

CSoundRender_CorePS3::CSoundRender_CorePS3(CSoundManager& p)
    : CSoundRender_Core(p)
{
}

CSoundRender_CorePS3::~CSoundRender_CorePS3()
{
    stop_feeder();
}

void CSoundRender_CorePS3::_initialize_devices_list()
{
    bPresent = true;
}

void CSoundRender_CorePS3::stop_feeder()
{
    m_feeder_stop.store(true, std::memory_order_release);
    if (m_feeder.joinable())
        m_feeder.join();
}

void CSoundRender_CorePS3::start_feeder()
{
    if (m_feeder.joinable())
        return;
    m_feeder_stop.store(false, std::memory_order_release);
    m_feeder = std::thread(&CSoundRender_CorePS3::feeder_loop, this);
    if (!m_feeder.joinable())
        Msg("! SOUND: PS3 audio feeder thread failed to start; falling back to main-thread pump");
}

void CSoundRender_CorePS3::close_audio()
{
    stop_feeder();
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

    // 32 blocks = 170.7 ms: enough headroom for the ~60 Hz main-thread pump
    // (8 blocks / 42.7 ms was marginal when a frame ran long).
    s32 rc = ps3audio::open_port(m_port, AUDIO_PORT_2CH, AUDIO_BLOCK_32, 1.0f);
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
    const size_t block_samples = static_cast<size_t>(m_layout.block_frames) * m_layout.channels;
    m_mix_scratch.resize(block_samples);
    m_mix_queue.resize(static_cast<size_t>(kMixQueueBlocks) * block_samples);
    m_feeder_scratch.resize(block_samples);
    m_queue_head = 0;
    m_queue_tail = 0;
    m_queue_count = 0;
    m_max_queue_count = 0;
    m_render_calls = 0;
    m_mixed_blocks = 0;
    m_feeder_blocks = 0;
    m_feeder_timeouts = 0;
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

    Msg("* SOUND: PS3 libaudio: port %u, %lu ch, %lu blocks, %u targets, %s PCM (feeder thread, starts on first voice)",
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
    stop_feeder();
    if (m_render_calls != 0)
        Msg("[ps3] sound core: renders %u, mixed blocks %u, feeder blocks %u, feeder timeouts %u, "
            "max queue %u, ring underruns %u",
            (unsigned)m_render_calls, (unsigned)m_mixed_blocks, (unsigned)m_feeder_blocks,
            (unsigned)m_feeder_timeouts, (unsigned)m_max_queue_count,
            m_ring ? (unsigned)m_ring->underrun_blocks() : 0u);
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
    const size_t block_samples = static_cast<size_t>(layout.block_frames) * layout.channels;
    if (self->m_mix_scratch.size() < block_samples)
    {
        self->m_mix_scratch.resize(block_samples);
    }
    float* const mix = self->m_mix_scratch.data();
    ps3audio::fill_silence(mix, layout.block_frames, layout.channels);
    for (CSoundRender_TargetPS3* target : self->m_ps3_targets)
    {
        if (target->get_emitter() && target->get_Rendering())
            target->mix(mix, layout.block_frames);
    }
    if (self->m_master_volume != 1.0f)
        ps3audio::scale_block(mix, layout.block_frames, layout.channels, self->m_master_volume);
    std::memcpy(block, mix, block_samples * sizeof(float));
    return true;
}

bool CSoundRender_CorePS3::copy_filler(float* block, const ps3audio::PcmLayout& layout, void* user)
{
    const FeederCopy* const copy = static_cast<const FeederCopy*>(user);
    if (copy == nullptr || !copy->valid || copy->data == nullptr)
        return false;
    std::memcpy(block, copy->data, ps3audio::pcm_block_bytes(layout));
    return true;
}

void CSoundRender_CorePS3::fill_mix_queue()
{
    const size_t block_samples = static_cast<size_t>(m_layout.block_frames) * m_layout.channels;
    if (m_mix_queue.size() < static_cast<size_t>(kMixQueueBlocks) * block_samples)
        return;
    for (;;)
    {
        u32 tail = 0;
        {
            std::lock_guard<std::mutex> lock(m_queue_mutex);
            if (m_queue_count >= kMixQueueBlocks)
                break;
            tail = m_queue_tail;
        }
        float* const destination = m_mix_queue.data() + static_cast<size_t>(tail) * block_samples;
        mix_filler(destination, m_layout, this);
        ++m_mixed_blocks;
        {
            std::lock_guard<std::mutex> lock(m_queue_mutex);
            m_queue_tail = (tail + 1u) % kMixQueueBlocks;
            ++m_queue_count;
            if (m_queue_count > m_max_queue_count)
                m_max_queue_count = m_queue_count;
        }
    }
}

bool CSoundRender_CorePS3::write_next_queued_block()
{
    const size_t block_samples = static_cast<size_t>(m_layout.block_frames) * m_layout.channels;
    bool have_block = false;
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        if (m_queue_count != 0 && m_feeder_scratch.size() >= block_samples)
        {
            const float* const source =
                m_mix_queue.data() + static_cast<size_t>(m_queue_head) * block_samples;
            std::memcpy(m_feeder_scratch.data(), source, block_samples * sizeof(float));
            m_queue_head = (m_queue_head + 1u) % kMixQueueBlocks;
            --m_queue_count;
            have_block = true;
        }
    }
    FeederCopy copy;
    copy.data = m_feeder_scratch.data();
    copy.valid = have_block;
    if (m_ring == nullptr || m_ring->write_next(copy_filler, &copy) == nullptr)
        return false;
    ++m_feeder_blocks;
    return true;
}

void CSoundRender_CorePS3::feeder_loop()
{
    while (!m_feeder_stop.load(std::memory_order_acquire))
    {
        bool received = false;
        const s32 rc = ps3audio::wait_event(m_port, 10 * 1000, received);
        if (rc != 0 || !received)
        {
            if (!m_feeder_stop.load(std::memory_order_acquire))
                ++m_feeder_timeouts;
            continue;
        }
        if (!write_next_queued_block())
            break;
    }
}

void CSoundRender_CorePS3::pump_audio_main_fallback()
{
    for (u32 i = 0; i < 64; ++i)
    {
        bool received = false;
        if (ps3audio::wait_event(m_port, 1, received) != 0 || !received)
            break;
        if (!write_next_queued_block())
            break;
    }
}

void CSoundRender_CorePS3::render()
{
    inherited::render();
    if (m_ring == nullptr)
        return;
    ++m_render_calls;
    if (!m_port_started)
    {
        bool any_active = false;
        for (CSoundRender_TargetPS3* target : m_ps3_targets)
        {
            if (target->get_emitter() && target->get_Rendering())
            {
                any_active = true;
                break;
            }
        }
        if (!any_active)
            return;

        {
            std::lock_guard<std::mutex> lock(m_queue_mutex);
            m_queue_head = 0;
            m_queue_tail = 0;
            m_queue_count = 0;
        }
        // Fill the hardware ring with real mixed blocks before starting the
        // port, then queue another 64 blocks ahead so a slow render frame
        // cannot starve the audio feeder thread.
        for (u32 i = 0; i < m_layout.block_count; ++i)
        {
            if (m_ring->write_next(mix_filler, this) == nullptr)
                break;
            ++m_mixed_blocks;
        }
        fill_mix_queue();
        if (ps3audio::start_port(m_port) != 0)
        {
            Msg("! SOUND: PS3 audioPortStart failed");
            return;
        }
        m_port_started = true;
        start_feeder();
        return;
    }
    fill_mix_queue();
    if (!m_feeder.joinable())
        pump_audio_main_fallback();
}
