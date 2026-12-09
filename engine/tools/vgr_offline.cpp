// vgr_offline - run the VocalRider DSP chain over a WAV file.
// Useful for tuning presets and for regression listening without any audio hardware.
//
//   vgr_offline in.wav out.wav [--mode static|relative] [--target -18] [--offset 3]
//               [--boost 6] [--cut 9] [--speed 6] [--window 400] [--gate -50]
//               [--tolerance 0.5] [--separation 0.5] [--lookahead 10] [--ceiling -1]
//               [--no-limiter] [--trace gain.csv]
//
// Reads 16/24/32-bit PCM or 32-bit float WAV (mono or stereo); writes 32-bit float stereo.
#include "../src/dsp/Processor.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace vgr;

namespace {

struct Wav {
    int channels = 0;
    int rate = 0;
    std::vector<float> stereo; // interleaved L/R
};

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

bool readWav(const char* path, Wav& w, std::string& err)
{
    FILE* f = std::fopen(path, "rb");
    if (!f) { err = "cannot open input"; return false; }
    std::vector<uint8_t> d;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) d.insert(d.end(), buf, buf + n);
    std::fclose(f);
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) {
        err = "not a RIFF/WAVE file";
        return false;
    }
    int fmtTag = 0, bits = 0;
    size_t pos = 12;
    const uint8_t* data = nullptr;
    size_t dataLen = 0;
    while (pos + 8 <= d.size()) {
        const uint32_t len = rd32(&d[pos + 4]);
        const uint8_t* body = &d[pos + 8];
        if (pos + 8 + len > d.size()) break;
        if (!std::memcmp(&d[pos], "fmt ", 4) && len >= 16) {
            fmtTag = rd16(body);
            w.channels = rd16(body + 2);
            w.rate = (int)rd32(body + 4);
            bits = rd16(body + 14);
            if (fmtTag == 0xFFFE && len >= 26) fmtTag = rd16(body + 24); // extensible sub-format
        } else if (!std::memcmp(&d[pos], "data", 4)) {
            data = body;
            dataLen = len;
        }
        pos += 8 + len + (len & 1);
    }
    if (!data || w.channels < 1 || w.rate <= 0) { err = "missing fmt/data chunk"; return false; }
    const int bps = bits / 8;
    const size_t frames = dataLen / (bps * w.channels);
    w.stereo.resize(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        float ch[2] = {0, 0};
        for (int c = 0; c < std::min(w.channels, 2); ++c) {
            const uint8_t* s = data + (i * w.channels + c) * bps;
            float v = 0;
            if (fmtTag == 3 && bits == 32) { std::memcpy(&v, s, 4); }
            else if (fmtTag == 1 && bits == 16) v = (int16_t)rd16(s) / 32768.0f;
            else if (fmtTag == 1 && bits == 24) v = (int32_t)((s[0] << 8) | (s[1] << 16) | ((uint32_t)s[2] << 24)) / 2147483648.0f;
            else if (fmtTag == 1 && bits == 32) v = (int32_t)rd32(s) / 2147483648.0f;
            else { err = "unsupported sample format"; return false; }
            ch[c] = v;
        }
        if (w.channels == 1) ch[1] = ch[0];
        w.stereo[2 * i] = ch[0];
        w.stereo[2 * i + 1] = ch[1];
    }
    return true;
}

void wr32(FILE* f, uint32_t v) { uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; std::fwrite(b, 1, 4, f); }
void wr16(FILE* f, uint16_t v) { uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; std::fwrite(b, 1, 2, f); }

bool writeWav(const char* path, int rate, const std::vector<float>& stereo)
{
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const uint32_t dataLen = (uint32_t)(stereo.size() * 4);
    std::fwrite("RIFF", 1, 4, f); wr32(f, 36 + dataLen); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); wr32(f, 16); wr16(f, 3); wr16(f, 2); wr32(f, rate);
    wr32(f, rate * 8); wr16(f, 8); wr16(f, 32);
    std::fwrite("data", 1, 4, f); wr32(f, dataLen);
    std::fwrite(stereo.data(), 4, stereo.size(), f);
    std::fclose(f);
    return true;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s in.wav out.wav [options]  (see source header)\n", argv[0]);
        return 2;
    }
    std::array<float, VGR_PARAM_COUNT> p{};
    for (int i = 0; i < VGR_PARAM_COUNT; ++i) p[i] = paramInfo(i).defaultValue;
    const char* trace = nullptr;
    for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](int id) { if (i + 1 < argc) p[id] = std::strtof(argv[++i], nullptr); };
        if (a == "--mode" && i + 1 < argc) p[VGR_P_MODE] = std::string(argv[++i]) == "relative" ? 1.0f : 0.0f;
        else if (a == "--target") next(VGR_P_TARGET_LUFS);
        else if (a == "--offset") next(VGR_P_REL_OFFSET_DB);
        else if (a == "--boost") next(VGR_P_MAX_BOOST_DB);
        else if (a == "--cut") next(VGR_P_MAX_CUT_DB);
        else if (a == "--speed") next(VGR_P_SPEED_DB_S);
        else if (a == "--window") next(VGR_P_WINDOW_MS);
        else if (a == "--gate") next(VGR_P_GATE_LUFS);
        else if (a == "--tolerance") next(VGR_P_TOLERANCE_DB);
        else if (a == "--separation") next(VGR_P_SEPARATION);
        else if (a == "--lookahead") next(VGR_P_LOOKAHEAD_MS);
        else if (a == "--ceiling") next(VGR_P_LIMITER_CEIL_DB);
        else if (a == "--no-limiter") p[VGR_P_LIMITER_ON] = 0;
        else if (a == "--trace" && i + 1 < argc) trace = argv[++i];
        else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }

    Wav w;
    std::string err;
    if (!readWav(argv[1], w, err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }

    Processor pr;
    pr.prepare(w.rate);
    const int lat = pr.latencyFrames(p[VGR_P_LOOKAHEAD_MS]);
    const size_t frames = w.stereo.size() / 2;
    // Pad with latency worth of silence so the tail is flushed, then trim the head.
    std::vector<float> io(w.stereo);
    io.resize((frames + lat) * 2, 0.0f);
    FILE* tf = trace ? std::fopen(trace, "w") : nullptr;
    if (tf) std::fprintf(tf, "time_s,gain_db,vocal_lufs,backing_lufs,out_lufs,vocal_active\n");
    const int block = std::max(1, w.rate / 100);
    for (size_t pos = 0; pos < frames + lat; pos += block) {
        const int n = (int)std::min<size_t>(block, frames + lat - pos);
        pr.process(&io[pos * 2], &io[pos * 2], n, p);
        if (tf) {
            Meters& m = pr.meters();
            std::fprintf(tf, "%.2f,%.2f,%.1f,%.1f,%.1f,%d\n", (double)pos / w.rate, m.gainDb.load(), m.vocalLufs.load(),
                         m.backingLufs.load(), m.outLufs.load(), m.vocalActive.load());
        }
    }
    if (tf) std::fclose(tf);
    std::vector<float> out(io.begin() + lat * 2, io.begin() + (lat + frames) * 2);
    if (!writeWav(argv[2], w.rate, out)) { std::fprintf(stderr, "error: cannot write output\n"); return 1; }
    std::printf("processed %zu frames @ %d Hz, latency %d frames (%.1f ms), final gain %+.1f dB\n", frames, w.rate, lat,
                1000.0 * lat / w.rate, pr.meters().gainDb.load());
    return 0;
}
