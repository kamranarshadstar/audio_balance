// Minimal iterative radix-2 complex FFT. Allocation happens only in prepare().
#pragma once

#include <cmath>
#include <complex>
#include <vector>

namespace vgr {

using cfloat = std::complex<float>;

class Fft {
public:
    // n must be a power of two. Allocates; call from a non-real-time thread.
    void prepare(int n)
    {
        n_ = n;
        rev_.assign(n, 0);
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev_[i] = r;
        }
        tw_.resize(n / 2);
        const double pi = 3.14159265358979323846;
        for (int k = 0; k < n / 2; ++k) {
            const double a = -2.0 * pi * k / n;
            tw_[k] = cfloat(static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
        }
    }

    int size() const { return n_; }

    // In-place forward transform (e^{-i...}).
    void forward(cfloat* d) const { transform(d, false); }
    // In-place inverse transform, NOT scaled by 1/n.
    void inverse(cfloat* d) const { transform(d, true); }

private:
    void transform(cfloat* d, bool inv) const
    {
        const int n = n_;
        for (int i = 0; i < n; ++i) {
            const int r = rev_[i];
            if (r > i) std::swap(d[i], d[r]);
        }
        for (int len = 2; len <= n; len <<= 1) {
            const int half = len >> 1;
            const int step = n / len;
            for (int i = 0; i < n; i += len) {
                for (int j = 0; j < half; ++j) {
                    const cfloat w = tw_[j * step];
                    const float wr = w.real();
                    const float wi = inv ? -w.imag() : w.imag();
                    const cfloat u = d[i + j];
                    const cfloat x = d[i + j + half];
                    // Manual complex multiply: avoids the slow NaN-checking path of operator*.
                    const cfloat v(x.real() * wr - x.imag() * wi, x.real() * wi + x.imag() * wr);
                    d[i + j] = cfloat(u.real() + v.real(), u.imag() + v.imag());
                    d[i + j + half] = cfloat(u.real() - v.real(), u.imag() - v.imag());
                }
            }
        }
    }

    int n_ = 0;
    std::vector<int> rev_;
    std::vector<cfloat> tw_;
};

} // namespace vgr
