// Build with -std=c++20 -Isynth-plugin-sdk/engines from the repository root.
#include "chillamang/chill_dsp.h"
#include "monkeep/monkeep_dsp.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

int main()
{
    double worst = 0;
    for (int i = -65536; i < 65536; ++i)
    {
        float p = i / 32768.0f;
        double e = std::abs(chill::oscillator(p) - std::sin(6.283185307179586 * p));
        if (e > worst)
            worst = e;
    }
    printf("Tine sine maximum error %.9f\n", worst);
    assert(worst < 0.000006);

    // Check both oscillator paths across shape boundaries and short buffers.
    for (float dt : {0.0f, 0.007f, 0.125f, 0.2f, 0.45f})
        for (float shape : {0.0f, 0.8f, 1.0f, 1.56f, 2.0f, 2.25f, 2.97f, 3.0f})
        {
            morph::MorphOsc scalar, block;
            for (int len = 1; len <= 16; ++len)
            {
                float out[16]{};
                block.renderAdd(dt, shape, 0.53f, 0.004f, out, len);
                for (int i = 0; i < len; ++i)
                {
                    float ref = scalar.process(dt, shape) * (0.53f + i * 0.004f);
                    assert(std::abs(out[i] - ref) < 0.000005f);
                }
            }
        }

    monk::ModFx fx;
    monk::Params p;
    std::vector<float> memory(monk::ModFx::kMemoryBytes / sizeof(float));
    fx.attach(memory.data());
    for (int i = 0; i < 600; ++i)
    {
        p.ensemble = i % 3 == 0 ? 0 : 0.8f;
        p.tape = i % 5 == 0 ? 0 : 0.8f;
        float l[128]{0.6f}, r[128]{-0.4f};
        int n = 1 + i % 128;
        fx.process(p, l, r, n);
        for (int k = 0; k < n; ++k)
            assert(morph::finiteBits(l[k]) && morph::finiteBits(r[k]));
    }
    puts("Audio quality regression checks passed");
}
