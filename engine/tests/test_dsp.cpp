// Portable unit tests for the DSP core. Runs on Windows (ctest) and Linux/macOS.
#include "../src/dsp/AdaptiveResampler.h"
#include "../src/dsp/Fft.h"
#include "../src/dsp/GainRider.h"
#include "../src/dsp/Limiter.h"
#include "../src/dsp/Loudness.h"
#include "../src/dsp/Processor.h"
#include "../src/dsp/RingBuffer.h"
#include "../src/dsp/VocalSeparator.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace vgr;

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond, ...)                                                        \
    do {                                                                        \
        ++g_checks;                                                             \
        if (!(cond)) {                                                          \
            ++g_failures;                                                       \
            std::printf("  FAIL %s:%d: %s -- ", __FILE__, __LINE__, #cond);    \
            std::printf(__VA_ARGS__);                                           \
            std::printf("\n");                                                  \
        }                                                                       \
    } while (0)

static const double kPi = 3.14159265358979323846;

static std::array<float, VGR_PARAM_COUNT> defaults()
{
    std::array<float, VGR_PARAM_COUNT> p{};
    for (int i = 0; i < VGR_PARAM_COUNT; ++i) p[i] = paramInfo(i).defaultValue;
    return p;
}

// ---------------------------------------------------------------------------------------------
static void testFftRoundTrip()
{
    Fft f;
    f.prepare(512);
    std::vector<cfloat> d(512), orig(512);
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> u(-1, 1);
    for (auto& c : d) c = cfloat(u(rng), u(rng));
    orig = d;
    f.forward(d.data());
    // Bin of a pure tone
    f.inverse(d.data());
    double err = 0;
    for (int i = 0; i < 512; ++i) err = std::max(err, (double)std::abs(d[i] / 512.0f - orig[i]));
    CHECK(err < 1e-5, "round trip error %g", err);

    std::vector<cfloat> t(512);
    for (int i = 0; i < 512; ++i) t[i] = cfloat((float)std::cos(2 * kPi * 8 * i / 512), 0);
    f.forward(t.data());
    CHECK(std::abs(t[8]) > 255 && std::abs(t[8]) < 257, "tone bin magnitude %g", std::abs(t[8]));
    CHECK(std::abs(t[9]) < 1e-2, "leakage %g", std::abs(t[9]));
}

// ---------------------------------------------------------------------------------------------
static void testSeparatorReconstruction()
{
    VocalSeparator s;
    s.prepare(48000);
    s.setForceUnityMask(true);
    const int lat = s.latency();
    std::mt19937 rng(2);
    std::uniform_real_distribution<float> u(-0.5f, 0.5f);
    std::vector<float> L(20000), R(20000);
    for (size_t i = 0; i < L.size(); ++i) { L[i] = u(rng); R[i] = u(rng); }
    double maxDry = 0, maxVoc = 0;
    for (size_t i = 0; i < L.size(); ++i) {
        float dl, dr, vl, vr;
        s.process(L[i], R[i], dl, dr, vl, vr);
        if ((int)i >= lat) {
            maxDry = std::max(maxDry, (double)std::fabs(dl - L[i - lat]) + std::fabs(dr - R[i - lat]));
            if ((int)i >= lat + s.fftSize())
                maxVoc = std::max(maxVoc, (double)std::fabs(vl - L[i - lat]) + std::fabs(vr - R[i - lat]));
        }
    }
    CHECK(maxDry == 0.0, "dry path not an exact delay: %g", maxDry);
    CHECK(maxVoc < 1e-4, "unity-mask STFT not perfect reconstruction: %g", maxVoc);
}

static double rms(const std::vector<float>& v, size_t from)
{
    double s = 0;
    for (size_t i = from; i < v.size(); ++i) s += (double)v[i] * v[i];
    return std::sqrt(s / (v.size() - from));
}

static void testSeparatorDiscrimination()
{
    // Centred 440 Hz "vocal" + decorrelated wide noise "backing".
    const int fs = 48000, n = fs * 2;
    VocalSeparator s;
    s.prepare(fs);
    s.setStrength(0.5f);
    std::mt19937 rng(3);
    std::normal_distribution<float> g(0, 0.1f);
    std::vector<float> vOut(n), bOut(n);
    std::vector<float> voiceOnlyOut(n);

    // Pass 1: centred tone only -> should mostly land in V.
    for (int i = 0; i < n; ++i) {
        float x = 0.2f * (float)std::sin(2 * kPi * 440 * i / fs);
        float dl, dr, vl, vr;
        s.process(x, x, dl, dr, vl, vr);
        vOut[i] = vl;
        bOut[i] = dl - vl;
    }
    double vRms = rms(vOut, fs / 2), bRms = rms(bOut, fs / 2);
    CHECK(vRms > 10 * bRms, "centred tone: vocal %g backing %g", vRms, bRms);

    // Pass 2: decorrelated noise only -> should mostly land in B.
    s.reset();
    for (int i = 0; i < n; ++i) {
        float dl, dr, vl, vr;
        s.process(g(rng), g(rng), dl, dr, vl, vr);
        vOut[i] = vl;
        bOut[i] = dl - vl;
    }
    vRms = rms(vOut, fs / 2);
    bRms = rms(bOut, fs / 2);
    CHECK(bRms > 4 * vRms, "wide noise: vocal %g backing %g", vRms, bRms);

    // Pass 3: hard-panned tone (instrument on one side) -> backing.
    s.reset();
    for (int i = 0; i < n; ++i) {
        float x = 0.2f * (float)std::sin(2 * kPi * 660 * i / fs);
        float dl, dr, vl, vr;
        s.process(x, 0.0f, dl, dr, vl, vr);
        vOut[i] = vl;
        bOut[i] = dl - vl;
    }
    vRms = rms(vOut, fs / 2);
    bRms = rms(bOut, fs / 2);
    CHECK(bRms > 10 * vRms, "panned tone: vocal %g backing %g", vRms, bRms);
}

// ---------------------------------------------------------------------------------------------
static void testKWeighting()
{
    // BS.1770: a 997 Hz sine at 0 dBFS in one channel reads -3.01 LKFS.
    for (double fs : {44100.0, 48000.0, 96000.0}) {
        KWeighting k;
        k.prepare(fs);
        const int n = (int)fs * 2;
        double acc = 0;
        int cnt = 0;
        for (int i = 0; i < n; ++i) {
            double y = k.process(std::sin(2 * kPi * 997 * i / fs));
            if (i > fs / 2) { acc += y * y; ++cnt; }
        }
        float lufs = powerToLufs(acc / cnt);
        CHECK(std::fabs(lufs + 3.01f) < 0.05f, "fs=%g: %f LUFS", fs, lufs);
    }
}

// ---------------------------------------------------------------------------------------------
static void testRiderBasics()
{
    GainRider r;
    r.prepare(0.01);
    RiderSettings s;
    s.targetLufs = -18; s.maxBoostDb = 12; s.maxCutDb = 12; s.speedDbPerSec = 6; s.toleranceDb = 0.5f;

    // Quiet vocal at -26 -> +8 dB, reached within the slew limit.
    float maxStep = 0, prev = 0;
    for (int i = 0; i < 500; ++i) {
        float g = r.update(s, -26.0f, -40.0f, -26.0f);
        maxStep = std::max(maxStep, std::fabs(g - prev));
        prev = g;
    }
    CHECK(std::fabs(r.gainDb() - 8.0f) < 0.6f, "gain %f", r.gainDb());
    CHECK(maxStep <= 6.0f * 0.01f + 1e-4f, "slew violated: %f dB/block", maxStep);

    // Very quiet vocal -> clamped to max boost.
    for (int i = 0; i < 1000; ++i) r.update(s, -40.0f, -60.0f, -40.0f);
    CHECK(std::fabs(r.gainDb() - 12.0f) < 0.1f, "boost clamp %f", r.gainDb());

    // Silence (below gate) -> holds instead of drifting.
    float before = r.gainDb();
    for (int i = 0; i < 1000; ++i) r.update(s, -70.0f, -70.0f, -70.0f);
    CHECK(std::fabs(r.gainDb() - before) < 0.01f, "gate hold %f -> %f", before, r.gainDb());
    CHECK(!r.vocalActive(), "vocal should be inactive");

    // Loud vocal -> clamped to max cut.
    for (int i = 0; i < 2000; ++i) r.update(s, 0.0f, -20.0f, 0.0f);
    CHECK(std::fabs(r.gainDb() + 12.0f) < 0.1f, "cut clamp %f", r.gainDb());

    // Relative mode: vocal -30, backing -20, offset +3 -> +13 clamped to 12.
    RiderSettings rel = s;
    rel.mode = RideMode::RelativeToBacking;
    rel.maxBoostDb = 20;
    GainRider r2;
    r2.prepare(0.01);
    for (int i = 0; i < 1000; ++i) r2.update(rel, -30.0f, -20.0f, -19.6f);
    CHECK(std::fabs(r2.gainDb() - 13.0f) < 0.6f, "relative gain %f", r2.gainDb());

    // Vocal far below the mix (mask leakage) -> not considered present.
    GainRider r3;
    r3.prepare(0.01);
    for (int i = 0; i < 500; ++i) r3.update(s, -45.0f, -10.0f, -10.0f);
    CHECK(std::fabs(r3.gainDb()) < 0.01f, "presence gating %f", r3.gainDb());
}

// ---------------------------------------------------------------------------------------------
static void testLimiter()
{
    const double fs = 48000;
    LookaheadLimiter lim;
    lim.prepare(fs, 2.0f, 80.0f);
    const float ceil = dbToLin(-1.0f);
    float peak = 0;
    std::mt19937 rng(4);
    std::normal_distribution<float> g(0, 1.0f);
    for (int i = 0; i < (int)fs; ++i) {
        float l = 4.0f * (float)std::sin(2 * kPi * 100 * i / fs) + 0.5f * g(rng);
        float r = (i % 4800 == 0) ? 8.0f : 0.1f * g(rng); // transients
        lim.process(l, r, ceil, true);
        peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
    }
    CHECK(peak <= ceil + 1e-6f, "peak %f > ceiling %f", peak, ceil);

    // Below ceiling and disabled: exact delay, unity gain.
    LookaheadLimiter lim2;
    lim2.prepare(fs, 2.0f, 80.0f);
    std::vector<float> in(2000);
    for (size_t i = 0; i < in.size(); ++i) in[i] = 0.3f * (float)std::sin(0.01 * i);
    double err = 0;
    for (size_t i = 0; i < in.size(); ++i) {
        float l = in[i], r = -in[i];
        lim2.process(l, r, ceil, true);
        if ((int)i >= lim2.latency()) err = std::max(err, (double)std::fabs(l - in[i - lim2.latency()]));
    }
    CHECK(err < 1e-6, "transparent path error %g", err);
}

// ---------------------------------------------------------------------------------------------
static void testRingBufferThreaded()
{
    StereoRingBuffer rb;
    rb.prepare(1000);
    CHECK(rb.capacity() == 1024, "capacity %zu", rb.capacity());
    const int total = 500000;
    std::atomic<bool> ok{true};
    std::thread producer([&] {
        std::vector<float> buf(2 * 64);
        int next = 0;
        while (next < total) {
            int n = std::min(64, total - next);
            for (int i = 0; i < n; ++i) { buf[2 * i] = (float)(next + i); buf[2 * i + 1] = -(float)(next + i); }
            size_t w = rb.write(buf.data(), n);
            next += (int)w;
            if (w == 0) std::this_thread::yield();
        }
    });
    std::vector<float> buf(2 * 100);
    int expect = 0;
    while (expect < total) {
        size_t r = rb.read(buf.data(), 100);
        for (size_t i = 0; i < r; ++i) {
            if (buf[2 * i] != (float)expect || buf[2 * i + 1] != -(float)expect) ok = false;
            ++expect;
        }
        if (r == 0) std::this_thread::yield();
    }
    producer.join();
    CHECK(ok.load(), "ring buffer data corrupted");
}

// ---------------------------------------------------------------------------------------------
static void testResampler()
{
    for (auto rates : {std::pair<double, double>{44100, 48000}, {48000, 44100}, {48000, 16000}, {48000, 48000}}) {
        const double inRate = rates.first, outRate = rates.second;
        StereoRingBuffer rb;
        rb.prepare((size_t)inRate);
        AdaptiveResampler rs;
        rs.prepare(inRate, outRate);
        const double f = 1000.0;
        std::vector<float> outL;
        std::vector<float> block(2 * 480), outBlock(2 * 512);
        double phase = 0;
        int underruns = 0;
        const double target = inRate * 0.03;
        // Simulate 3 seconds: producer pushes 10 ms chunks with +0.05% clock drift, consumer pulls 10 ms.
        const int outChunk = (int)(outRate / 100);
        double produced = 0;
        for (int step = 0; step < 300; ++step) {
            const double want = (step + 1) * inRate / 100 * 1.0005;
            const int inChunk = (int)(want - produced);
            produced += inChunk;
            block.resize(2 * inChunk);
            for (int i = 0; i < inChunk; ++i) {
                float v = 0.5f * (float)std::sin(phase);
                phase += 2 * kPi * f / inRate;
                block[2 * i] = v; block[2 * i + 1] = -v;
            }
            rb.write(block.data(), inChunk);
            outBlock.resize(2 * outChunk);
            underruns += rs.render(rb, outBlock.data(), outChunk, target);
            for (int i = 0; i < outChunk; ++i) outL.push_back(outBlock[2 * i]);
        }
        double amp = std::sqrt(2.0) * rms(outL, outL.size() / 2);
        double fill = (double)rb.available() / inRate * 1000.0;
        CHECK(std::fabs(amp - 0.5) < 0.02, "%g->%g amplitude %g", inRate, outRate, amp);
        CHECK(fill > 10.0 && fill < 60.0, "%g->%g ring fill %g ms (target 30)", inRate, outRate, fill);
        CHECK(underruns < outChunk * 4, "%g->%g underruns %d", inRate, outRate, underruns);
    }
}

// ---------------------------------------------------------------------------------------------
// Full chain: a centred "vocal" tone burst that alternates loud/quiet over noise backing.
static void testProcessorStaticMode()
{
    const double fs = 48000;
    Processor pr;
    pr.prepare(fs);
    auto p = defaults();
    p[VGR_P_TARGET_LUFS] = -20;
    p[VGR_P_MAX_BOOST_DB] = 12;
    p[VGR_P_MAX_CUT_DB] = 12;
    p[VGR_P_SPEED_DB_S] = 20;
    p[VGR_P_LIMITER_ON] = 1;

    std::mt19937 rng(5);
    std::normal_distribution<float> g(0, 0.003f);
    const int n = (int)fs * 4;
    std::vector<float> buf(2 * 480);
    std::vector<float> gains;
    double phase = 0;
    for (int pos = 0; pos < n; pos += 480) {
        float amp = (pos < n / 2) ? 0.05f : 0.4f; // -26 dBFS-ish then -8 dBFS-ish
        for (int i = 0; i < 480; ++i) {
            float v = amp * (float)std::sin(phase);
            phase += 2 * kPi * 300 / fs;
            buf[2 * i] = v + g(rng);
            buf[2 * i + 1] = v + g(rng);
        }
        pr.process(buf.data(), buf.data(), 480, p);
        gains.push_back(pr.meters().gainDb.load());
    }
    float quietGain = gains[gains.size() / 2 - 2];
    float loudGain = gains.back();
    // Quiet section: 0.05 amp sine both channels, K-weighted ~ -26 dB + 3 dB (2ch) -0.69 -> ~-26.7 LUFS
    CHECK(quietGain > 4.0f && quietGain <= 12.0f, "quiet section gain %f", quietGain);
    CHECK(loudGain < -6.0f && loudGain >= -12.0f, "loud section gain %f", loudGain);
    CHECK(pr.meters().vocalActive.load() == 1, "vocal should be active");
    float vocal = pr.meters().vocalLufs.load();
    float out = pr.meters().outLufs.load();
    CHECK(std::fabs(out - (-20.0f)) < 2.0f, "output loudness %f (vocal in %f)", out, vocal);
}

static void testProcessorRelativeMode()
{
    const double fs = 48000;
    Processor pr;
    pr.prepare(fs);
    auto p = defaults();
    p[VGR_P_MODE] = 1;
    p[VGR_P_REL_OFFSET_DB] = 3;
    p[VGR_P_MAX_BOOST_DB] = 12;
    p[VGR_P_SPEED_DB_S] = 20;
    p[VGR_P_SEPARATION] = 0.5f;

    std::mt19937 rng(6);
    std::normal_distribution<float> g(0, 0.08f);
    const int n = (int)fs * 4;
    std::vector<float> buf(2 * 480);
    double phase = 0;
    for (int pos = 0; pos < n; pos += 480) {
        for (int i = 0; i < 480; ++i) {
            float v = 0.03f * (float)std::sin(phase); // quiet centred vocal
            phase += 2 * kPi * 500 / fs;
            buf[2 * i] = v + g(rng);                    // loud decorrelated backing
            buf[2 * i + 1] = v + g(rng);
        }
        pr.process(buf.data(), buf.data(), 480, p);
    }
    float gain = pr.meters().gainDb.load();
    float vocal = pr.meters().vocalLufs.load(), back = pr.meters().backingLufs.load();
    CHECK(gain > 3.0f, "relative mode should boost buried vocal: gain %f (vocal %f, backing %f)", gain, vocal, back);
}

static void testProcessorBypassAndSilence()
{
    const double fs = 44100;
    Processor pr;
    pr.prepare(fs);
    auto p = defaults();
    p[VGR_P_BYPASS] = 1;
    p[VGR_P_LOOKAHEAD_MS] = 10;
    const int lat = pr.latencyFrames(10);
    const int n = 20000;
    std::vector<float> in(2 * n), out(2 * n);
    for (int i = 0; i < n; ++i) { in[2 * i] = 0.5f * (float)std::sin(0.03 * i); in[2 * i + 1] = 0.25f * (float)std::cos(0.05 * i); }
    pr.process(in.data(), out.data(), n, p);
    double err = 0;
    for (int i = lat; i < n; ++i)
        err = std::max(err, (double)std::fabs(out[2 * i] - in[2 * (i - lat)]) + std::fabs(out[2 * i + 1] - in[2 * (i - lat) + 1]));
    CHECK(err < 1e-5, "bypass should be a pure delay of %d frames, err %g", lat, err);

    // Digital silence + NaN input never produces NaN / non-zero output.
    Processor pr2;
    pr2.prepare(fs);
    auto p2 = defaults();
    std::vector<float> z(2 * 4410, 0.0f);
    z[10] = std::nanf("");
    bool clean = true;
    for (int k = 0; k < 50; ++k) {
        pr2.process(z.data(), z.data(), 4410, p2);
        for (float v : z) if (!(v == v) || v != 0.0f) clean = false;
        std::fill(z.begin(), z.end(), 0.0f);
    }
    CHECK(clean, "silence path produced non-zero/NaN samples");
    CHECK(std::fabs(pr2.meters().gainDb.load()) < 1e-3f, "gain moved on silence");
}

// Regression: the fader must not creep up during pauses after a loud phrase (silence diluting
// the loudness window used to make phrase tails look quiet).
static void testProcessorHoldsInPauses()
{
    const double fs = 48000;
    Processor pr;
    pr.prepare(fs);
    auto p = defaults();
    p[VGR_P_TARGET_LUFS] = -18;
    p[VGR_P_MAX_BOOST_DB] = 6;
    p[VGR_P_MAX_CUT_DB] = 12;
    p[VGR_P_SPEED_DB_S] = 12;
    p[VGR_P_WINDOW_MS] = 300;
    std::mt19937 rng(7);
    std::normal_distribution<float> g(0, 0.003f);
    std::vector<float> buf(2 * 480);
    double phase = 0;
    float maxAimChangeInPause = 0, prevAim = 0;
    for (int blk = 0; blk < 800; ++blk) { // 8 s of 10 ms blocks
        const double t = blk * 0.01;
        const bool phrase = static_cast<int>(t) % 2 == 0 && std::fmod(t, 1.0) < 0.8;
        const float amp = phrase ? (static_cast<int>(t / 2) % 2 == 0 ? 0.03f : 0.3f) : 0.0f;
        for (int i = 0; i < 480; ++i) {
            float v = amp * (float)std::sin(phase);
            phase += 2 * kPi * 220 / fs;
            buf[2 * i] = v + g(rng);
            buf[2 * i + 1] = v + g(rng);
        }
        pr.process(buf.data(), buf.data(), 480, p);
        const float aim = pr.rider().aimDb();
        // Pause well after a phrase ended (allow 100 ms for latency + look-ahead).
        const bool deepPause = !phrase && std::fmod(t, 1.0) > 0.9;
        const bool longPause = static_cast<int>(t) % 2 == 1 && std::fmod(t, 1.0) > 0.1;
        if (deepPause || longPause) maxAimChangeInPause = std::max(maxAimChangeInPause, std::fabs(aim - prevAim));
        prevAim = aim;
    }
    CHECK(maxAimChangeInPause < 1e-6f, "rider re-aimed by %.3f dB during a pause", maxAimChangeInPause);
    CHECK(pr.meters().gainDb.load() < -5.0f, "loud phrase should have been cut: %f", pr.meters().gainDb.load());
}

int main()
{
    struct T { const char* name; std::function<void()> fn; } tests[] = {
        {"fft round trip", testFftRoundTrip},
        {"separator reconstruction", testSeparatorReconstruction},
        {"separator discrimination", testSeparatorDiscrimination},
        {"k-weighting", testKWeighting},
        {"gain rider", testRiderBasics},
        {"limiter", testLimiter},
        {"ring buffer (threaded)", testRingBufferThreaded},
        {"adaptive resampler", testResampler},
        {"processor static mode", testProcessorStaticMode},
        {"processor relative mode", testProcessorRelativeMode},
        {"processor bypass & silence", testProcessorBypassAndSilence},
        {"processor holds in pauses", testProcessorHoldsInPauses},
    };
    for (auto& t : tests) {
        int before = g_failures;
        t.fn();
        std::printf("[%s] %s\n", g_failures == before ? " OK " : "FAIL", t.name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
