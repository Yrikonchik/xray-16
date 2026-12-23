#pragma once

#include "SoundRender_Target.h"
#include "ps3_mix.h"

class CSoundRender_Source;

class CSoundRender_TargetPS3 : public CSoundRender_Target
{
    using inherited = CSoundRender_Target;

    ps3audio::PcmVoice m_voice;
    // Copy the emitter's block before handing it to PcmVoice: the emitter's
    // prefill task reuses its temp_buf ring as soon as obtain_block() returns.
    // Two buffers keep the previous block valid until set_block() returns.
    xr_vector<u8> m_block[2];
    u32 m_block_index = 0;
    u32 m_blocks_obtained = 0;
    u32 m_obtain_failures = 0;
    u32 m_parameter_logs = 0;

    bool configure_voice();

public:
    CSoundRender_TargetPS3();

    bool _initialize() override;
    void _destroy() override;
    void _restart() override;

    void start(CSoundRender_Emitter* E) override;
    void render() override;
    void rewind() override;
    void stop() override;
    void update() override;
    void fill_parameters() override;

    // Mix this target's current emitter into an interleaved stereo block.
    // Returns the number of output frames produced (the caller zeroes the block).
    u32 mix(float* output, u32 output_frames);
};
