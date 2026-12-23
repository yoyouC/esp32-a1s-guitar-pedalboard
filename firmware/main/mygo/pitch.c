#include "ui.h"
#include <math.h>

// YIN on 80 ms of dry 8 kHz audio. Refuse noisy or silent windows.
float pitch(const float samples[640])
{
    float diff[148], sum = 0, power = 0, mean = 0;
    for (int i = 0; i < 480; i++) {
        power += samples[i] * samples[i];
        mean += samples[i];
    }
    if (power - mean * mean / 480 < .00048f) {
        return 0;
    }
    diff[0] = 1;
    for (int lag = 1; lag < 148; lag++) {
        float energy = 0;
        for (int i = 0; i < 480; i++) {
            float d = samples[i] - samples[i + lag];
            energy += d * d;
        }
        sum += energy;
        diff[lag] = sum > 0 ? energy * lag / sum : 1;
        if (lag < 7 || diff[lag - 1] > .15f || diff[lag] < diff[lag - 1]) {
            continue;
        }
        float a = diff[lag - 2], b = diff[lag - 1], c = diff[lag];
        float curve = a + c - 2 * b;
        float period = lag - 1 + (curve > 0 ? .5f * (a - c) / curve : 0);
        return 8000.f / period;
    }
    return 0;
}
