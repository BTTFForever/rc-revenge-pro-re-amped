#include "stereo.h"

#include "gs2d_vk.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rc::rd
{
    void stereoConstants(uint32_t *words, const EyeView &eye, uint32_t lines)
    {
        float q[8][4];
        std::memcpy(q, words, sizeof(q));
        // The viewer's place in the block's space (the facing test compares with it): the point the eye's matrix takes to
        // its zero, i.e. the game's viewer moved by the block's rotation turned back on -m^T t.
        float back[3];
        for (int i = 0; i < 3; ++i)
            back[i] = -(eye.m[0][i] * eye.t[0] + eye.m[1][i] * eye.t[1] + eye.m[2][i] * eye.t[2]);
        for (int k = 0; k < 3; ++k)
        {
            // (a block's matrix can carry a scale: divided out twice, once for the direction and once for the length)
            const float n = q[k][0] * q[k][0] + q[k][1] * q[k][1] + q[k][2] * q[k][2];
            if (n > 0.0f)
                q[4][k] += (q[k][0] * back[0] + q[k][1] * back[1] + q[k][2] * back[2]) / n;
        }
        for (int k = 0; k < 4; ++k)
        {
            const float x = q[k][0], y = q[k][1], z = q[k][2], w = q[k][3];
            for (int i = 0; i < 3; ++i)
                q[k][i] = eye.m[i][0] * x + eye.m[i][1] * y + eye.m[i][2] * z + eye.t[i] * w;
        }
        const float sx = 640.0f / (eye.right - eye.left), sy = static_cast<float>(lines) / (eye.up - eye.down);
        q[6][0] += -320.0f - eye.left * sx;
        q[6][1] += static_cast<float>(lines) * -0.5f + eye.up * sy;
        q[7][0] = sx;
        q[7][1] = -sy;
        std::memcpy(words, q, sizeof(q));
    }

    void stereoPanel(Gs2dPrim &r, const Stereo &s, const EyeView &eye)
    {
        float x[3], y[3];
        const bool floats = (r.flags & kPrimFloatPos) != 0u;
        for (int k = 0; k < 3; ++k)
        {
            if (floats)
            {
                std::memcpy(&x[k], &r.px[k], 4);
                std::memcpy(&y[k], &r.py[k], 4);
            }
            else
            {
                x[k] = static_cast<float>(r.px[k]) / 16.0f;
                y[k] = static_cast<float>(r.py[k]) / 16.0f;
            }
        }
        const float lines = static_cast<float>(s.lines);
        const auto span = [](const float *v) { return std::max({v[0], v[1], v[2]}) - std::min({v[0], v[1], v[2]}); };
        if (span(x) >= 0.95f * 640.0f && span(y) >= 0.9f * lines)
            return;
        const float d = s.panelDistance;
        float nx[3], ny[3], q[3];
        for (int k = 0; k < 3; ++k)
        {
            const float p[3] = {(x[k] / 320.0f - 1.0f) * s.panelHalfWidth * d, ((1.0f - 2.0f * y[k] / lines) * s.panelHalfHeight + s.panelUp) * d, d};
            float v[3];
            for (int i = 0; i < 3; ++i)
                v[i] = eye.m[i][0] * p[0] + eye.m[i][1] * p[1] + eye.m[i][2] * p[2] + eye.t[i];
            if (v[2] <= 0.05f * d)
            {
                std::memset(r.px, 0, sizeof(r.px));
                std::memset(r.py, 0, sizeof(r.py));
                return;
            }
            nx[k] = (v[0] / v[2] - eye.left) / (eye.right - eye.left) * 640.0f;
            ny[k] = (eye.up - v[1] / v[2]) / (eye.up - eye.down) * lines;
            q[k] = d / v[2];
        }
        std::memcpy(r.px, nx, sizeof(nx));
        std::memcpy(r.py, ny, sizeof(ny));
        r.flags |= kPrimFloatPos;
        if (!(r.flags & (kPrimFst | kPrimFlat)))
            for (int k = 0; k < 3; ++k)
            {
                r.s[k] *= q[k];
                r.t[k] *= q[k];
                r.q[k] *= q[k];
            }
    }
}
