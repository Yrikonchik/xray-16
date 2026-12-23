#include "stdafx.h"

#include <cstring>

#include "SoundRender_TargetPS3.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Source.h"

CSoundRender_TargetPS3::CSoundRender_TargetPS3() = default;

bool CSoundRender_TargetPS3::configure_voice()
{
    if (!m_pEmitter)
        return false;
    const CSoundRender_Source* const source = m_pEmitter->source();
    if (!source)
        return false;
    const SoundDataInfo& info = source->data_info();
    ps3audio::VoiceFormat format;
    format.format = info.format == SoundFormat::Float32 ? ps3audio::SampleFormat::float32
                                                        : ps3audio::SampleFormat::pcm16_le;
    format.channels = info.channels;
    format.sample_rate = info.samplesPerSec;
    if (!m_voice.configure(format, 1.0f, 1.0f, ps3audio::kSinkSampleRate))
    {
        Msg("! sound: PS3 unsupported source format (%u ch, %u Hz, %u bits)",
            (unsigned)info.channels, (unsigned)info.samplesPerSec, (unsigned)info.bitsPerSample);
        return false;
    }
    Msg("[ps3] sound target: voice format=%u ch=%u rate=%u bits=%u block=%u",
        (unsigned)info.format, (unsigned)info.channels, (unsigned)info.samplesPerSec,
        (unsigned)info.bitsPerSample, (unsigned)info.bytesPerBuffer);
    return true;
}

bool CSoundRender_TargetPS3::_initialize()
{
    return true;
}

void CSoundRender_TargetPS3::_destroy()
{
    if (m_blocks_obtained != 0 || m_obtain_failures != 0)
        Msg("[ps3] sound target: obtained %u blocks, failures %u", (unsigned)m_blocks_obtained,
            (unsigned)m_obtain_failures);
    m_voice = ps3audio::PcmVoice();
    m_block[0].clear();
    m_block[1].clear();
    m_block_index = 0;
    m_blocks_obtained = 0;
    m_obtain_failures = 0;
}

void CSoundRender_TargetPS3::_restart()
{
    _destroy();
    _initialize();
}

void CSoundRender_TargetPS3::start(CSoundRender_Emitter* E)
{
    inherited::start(E);
    m_voice = ps3audio::PcmVoice();
    configure_voice();
    fill_parameters();
}

void CSoundRender_TargetPS3::render()
{
    inherited::render();
}

void CSoundRender_TargetPS3::rewind()
{
    inherited::rewind();
    configure_voice();
    fill_parameters();
}

void CSoundRender_TargetPS3::stop()
{
    inherited::stop();
    m_voice = ps3audio::PcmVoice();
}

void CSoundRender_TargetPS3::update()
{
    inherited::update();
}

void CSoundRender_TargetPS3::fill_parameters()
{
    R_ASSERT1_CURE(m_pEmitter, { return; });
    inherited::fill_parameters();

    const auto& src = m_pEmitter->p_source;
    float gain = m_pEmitter->smooth_volume;
    clamp(gain, EPS_S, 1.f);
    m_voice.set_gain(gain);

    float pitch = src.freq;
    if (!m_pEmitter->bIgnoringTimeFactor)
        pitch *= psSoundTimeFactor;
    clamp(pitch, EPS_L, 100.f);
    m_voice.set_pitch(pitch);
    if (m_parameter_logs < 5)
    {
        Msg("[ps3] sound target: gain=%.4f pitch=%.4f (freq %.4f time %.4f)",
            (double)gain, (double)pitch, (double)src.freq, (double)psSoundTimeFactor);
        ++m_parameter_logs;
    }
}

u32 CSoundRender_TargetPS3::mix(float* output, u32 output_frames)
{
    if (!output || output_frames == 0 || !m_pEmitter)
        return 0;

    u32 produced = 0;
    while (produced < output_frames)
    {
        if (m_voice.needs_input())
        {
            const std::pair<u8*, size_t> block = m_pEmitter->obtain_block();
            if (!block.first || block.second == 0)
            {
                ++m_obtain_failures;
                Msg("[ps3] sound target: obtain_block empty/failed");
                break;
            }
            const SoundDataInfo& info = m_pEmitter->source()->data_info();
            const size_t bytes_per_frame = static_cast<size_t>(info.bitsPerSample / 8) * info.channels;
            if (bytes_per_frame == 0)
                break;
            const size_t frames = block.second / bytes_per_frame;
            if (frames == 0)
                break;
            const u32 next = m_block_index ^ 1u;
            m_block[next].resize(block.second);
            std::memcpy(m_block[next].data(), block.first, block.second);
            const u32 block_number = m_blocks_obtained;
            if (!m_voice.set_block(m_block[next].data(), frames))
            {
                ++m_obtain_failures;
                Msg("[ps3] sound target: set_block failed (%u frames)", (unsigned)frames);
                break;
            }
            m_block_index = next;
            ++m_blocks_obtained;
            if (block_number < 3 || (block_number % 5) == 0)
            {
                float first = 0.0f;
                float second = 0.0f;
                if (info.format == SoundFormat::Float32 && block.second >= 8)
                {
                    std::memcpy(&first, m_block[next].data(), sizeof(float));
                    std::memcpy(&second, m_block[next].data() + sizeof(float), sizeof(float));
                }
                else if (block.second >= 4)
                {
                    const u8* const p = m_block[next].data();
                    const s16 a = static_cast<s16>(p[0] | (p[1] << 8));
                    const s16 b = static_cast<s16>(p[2] | (p[3] << 8));
                    first = static_cast<float>(a) / 32768.0f;
                    second = static_cast<float>(b) / 32768.0f;
                }
                Msg("[ps3] sound target: block %u frames=%u bytes=%u first %.5f %.5f",
                    (unsigned)block_number, (unsigned)frames, (unsigned)block.second,
                    (double)first, (double)second);
            }
        }

        const size_t mixed = m_voice.mix(output + produced * ps3audio::kSinkChannels,
            output_frames - produced);
        if (mixed == 0)
            break;
        produced += static_cast<u32>(mixed);
    }
    return produced;
}
