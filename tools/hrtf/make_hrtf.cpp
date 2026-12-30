// Makes audio/hrtf_kemar.inc (audio/binaural.h): the left ear's filter for each direction of a grid, from MIT's KEMAR
// measurements (Bill Gardner and Keith Martin, MIT Media Lab, 1994; free to use, the authors to be cited) as the SOFA file of
// libmysofa's package. Run by hand, only to make the table again:
//   g++ -O2 -std=c++20 make_hrtf.cpp -lmysofa -o make_hrtf && make_hrtf <MIT_KEMAR_normal_pinna.sofa> > hrtf_kemar.inc
// Each response is divided by the average over all directions (the measuring speaker and the ear canal go, the average is
// flat), made minimum phase (the time between the ears is added while playing) and cut to kTaps samples at 48 kHz.
#include <mysofa.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>
#include <vector>

using C = std::complex<double>;
constexpr int kFft = 1024, kTaps = 64;
constexpr double kRate = 48000.0, kPi = std::numbers::pi;

static void fft(std::vector<C> &a, bool inverse)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const C w = std::polar(1.0, (inverse ? 2.0 : -2.0) * kPi / static_cast<double>(len));
        for (size_t i = 0; i < n; i += len)
        {
            C k = 1.0;
            for (size_t j = 0; j < len / 2; ++j, k *= w)
            {
                const C u = a[i + j], v = a[i + j + len / 2] * k;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
            }
        }
    }
    if (inverse)
        for (C &x : a)
            x /= static_cast<double>(n);
}

int main(int argc, char **argv)
{
    int err = 0;
    MYSOFA_HRTF *h = argc > 1 ? mysofa_load(argv[1], &err) : nullptr;
    if (!h)
        return std::fprintf(stderr, "no SOFA file (%d)\n", err), 1;
    mysofa_tospherical(h);
    const double rate = h->DataSamplingRate.values[0];
    const int n = static_cast<int>(h->N);
    std::fprintf(stderr, "%u directions, %u ears, %d samples at %.0f Hz\n", h->M, h->R, n, rate);
    // Magnitudes at the grid's 48 kHz bins (those above the file's half rate keep the last), by a plain transform.
    const auto magnitudes = [&](unsigned m)
    {
        const float *ir = h->DataIR.values + static_cast<size_t>(m) * h->R * h->N; // receiver 0: the left ear
        std::vector<double> mag(kFft / 2 + 1);
        for (int b = 0; b <= kFft / 2; ++b)
        {
            const double f = std::min(b * kRate / kFft, 0.48 * rate);
            C s = 0.0;
            for (int i = 0; i < n; ++i)
                s += static_cast<double>(ir[i]) * std::polar(1.0, -2.0 * kPi * f * i / rate);
            mag[static_cast<size_t>(b)] = std::abs(s);
        }
        return mag;
    };
    std::vector<std::vector<double>> all(h->M);
    std::vector<double> diffuse(kFft / 2 + 1, 0.0);
    double weight = 0.0;
    // Each measured ring has its own count of directions: a ring's share is its height's, split among them.
    const auto elevation = [&](unsigned m) { return static_cast<int>(std::lround(h->SourcePosition.values[m * 3 + 1])); };
    for (unsigned m = 0; m < h->M; ++m)
    {
        all[m] = magnitudes(m);
        int ring = 0;
        for (unsigned k = 0; k < h->M; ++k)
            ring += elevation(k) == elevation(m);
        const double w = std::max(0.02, std::cos(elevation(m) * kPi / 180.0)) / ring;
        weight += w;
        for (size_t b = 0; b < diffuse.size(); ++b)
            diffuse[b] += w * all[m][b] * all[m][b];
    }
    for (double &d : diffuse)
        d = std::sqrt(d / weight);

    std::printf("// Made by tools/hrtf/make_hrtf.cpp from MIT's KEMAR measurements (Bill Gardner and Keith Martin, MIT Media Lab, 1994).\n"
                "// The left ear: elevations -40 to 90 by 10 degrees, then azimuths 0 to 355 by 5 (clockwise from ahead), 64 taps, 8192 = 1.\n");
    int peak = 0;
    for (int el = -40; el <= 90; el += 10)
        for (int az = 0; az < 360; az += 5)
        {
            // The measured directions around this one, by nearness.
            const auto unit = [](double a, double e, double *v) { v[0] = std::cos(e) * std::sin(a), v[1] = std::sin(e), v[2] = std::cos(e) * std::cos(a); };
            double want[3];
            unit(az * kPi / 180.0, el * kPi / 180.0, want);
            std::vector<std::pair<double, unsigned>> near;
            for (unsigned m = 0; m < h->M; ++m)
            {
                double v[3];
                unit(-h->SourcePosition.values[m * 3] * kPi / 180.0, h->SourcePosition.values[m * 3 + 1] * kPi / 180.0, v); // SOFA turns left
                near.push_back({std::acos(std::clamp(v[0] * want[0] + v[1] * want[1] + v[2] * want[2], -1.0, 1.0)), m});
            }
            std::sort(near.begin(), near.end());
            std::vector<double> mag(kFft / 2 + 1, 0.0);
            double sum = 0.0;
            for (int k = 0; k < 2; ++k)
            {
                const double w = 1.0 / (near[static_cast<size_t>(k)].first + 0.002);
                sum += w;
                for (size_t b = 0; b < mag.size(); ++b)
                    mag[b] += w * std::log(std::max(1e-9, all[near[static_cast<size_t>(k)].second][b] / diffuse[b]));
            }
            // Below 150 Hz the measurements are noise: the head is no obstacle there.
            for (size_t b = 0; b < mag.size(); ++b)
                mag[b] = std::clamp(mag[b] / sum, -4.6, 2.3);
            const size_t low = 4; // 188 Hz
            for (size_t b = 0; b < low; ++b)
                mag[b] = mag[low];
            // Minimum phase: the log magnitude's cepstrum folded onto the positive times.
            std::vector<C> c(kFft);
            for (int b = 0; b < kFft; ++b)
                c[static_cast<size_t>(b)] = mag[static_cast<size_t>(b <= kFft / 2 ? b : kFft - b)];
            fft(c, true);
            for (int i = 1; i < kFft / 2; ++i)
            {
                c[static_cast<size_t>(i)] *= 2.0;
                c[static_cast<size_t>(kFft - i)] = 0.0;
            }
            fft(c, false);
            for (C &x : c)
                x = std::exp(x);
            fft(c, true);
            for (int i = 0; i < kTaps; ++i)
            {
                const double fade = i < kTaps - 16 ? 1.0 : 0.5 + 0.5 * std::cos(kPi * (i - (kTaps - 16) + 0.5) / 16.0);
                const int v = static_cast<int>(std::lround(c[static_cast<size_t>(i)].real() * fade * 8192.0));
                peak = std::max(peak, std::abs(v));
                std::printf("%d,", v);
            }
            std::printf("\n");
        }
    std::fprintf(stderr, "largest %d\n", peak);
    mysofa_free(h);
}
