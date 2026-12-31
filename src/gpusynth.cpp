#include "gpusynth.h"

#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>

#include <math.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <thread>

namespace studio
{
    const char* const kClouds[] = { "warm", "strings", "choir", "glass", "air", "metal" };
    const u32 kCloudCount = sizeof(kClouds) / sizeof(kClouds[0]);

    namespace
    {
        constexpr double kPi = 3.14159265358979323846;

        // What a cloud is made of: its harmonics, how wide each is smeared, and into how many lines.
        struct Shape
        {
            const char* name;
            int harmonics, lines;
            float cents;            // the smear of the first harmonic
            float widen;            // how the smear grows up the harmonics: 1 in proportion
            float tilt;             // loudness falls as 1 / h^tilt
            float stretch;          // harmonics pulled sharp, a bell's
            float attack, release;
        };

        const Shape kShapes[] = {
            { "warm",    40, 64,  40, 1.0f, 1.6f, 0.0f,    0.35f, 0.9f },
            { "strings", 64, 48,  28, 1.0f, 1.0f, 0.0f,    0.22f, 0.6f },
            { "choir",   48, 64,  55, 0.9f, 1.0f, 0.0f,    0.30f, 0.8f },
            { "glass",   24, 96,  12, 1.0f, 0.9f, 0.004f,  0.02f, 1.6f },
            { "air",     32, 128, 260, 1.0f, 0.7f, 0.0f,   0.60f, 1.4f },
            { "metal",   36, 80,  18, 0.7f, 0.5f, 0.019f,  0.01f, 1.2f },
        };

        u32 mixed(u32 v)
        {
            v ^= v >> 16;
            v *= 0x7feb352du;
            v ^= v >> 15;
            v *= 0x846ca68bu;
            return v ^ (v >> 16);
        }
        double chance(u32 v) { return (mixed(v) + 0.5) / 4294967296.0; }

        std::vector<Partial> partialsOf(const Shape& shape, double f0, u32 seed)
        {
            std::vector<Partial> out;
            const double bin = static_cast<double>(kRate) / kCloudTable;
            for (int h = 1; h <= shape.harmonics; h++)
            {
                const double f = f0 * h * (1 + shape.stretch * h * h / 4.0);
                if (f > 15000) break;
                double loud = 1.0 / pow(static_cast<double>(h), shape.tilt);
                // A choir's mouth: its resonances where a sung "ah" has them.
                if (strcmp(shape.name, "choir") == 0)
                {
                    auto bump = [&](double at, double wide) { return exp(-(f - at) * (f - at) / (wide * wide)); };
                    loud *= 0.08 + bump(750, 260) * 1.8 + bump(1150, 220) * 1.2 + bump(2850, 420) * 0.7;
                }
                if (strcmp(shape.name, "metal") == 0) loud *= 0.4 + chance(seed + h * 977u);
                const double wide = (pow(2.0, shape.cents / 1200.0) - 1) * f0 * pow(static_cast<double>(h), shape.widen);
                for (int l = 0; l < shape.lines; l++)
                {
                    const u32 id = seed + static_cast<u32>(h) * 131071u + static_cast<u32>(l) * 8191u;
                    // A bell curve about the harmonic.
                    const double bend = sqrt(-2 * log(chance(id))) * cos(2 * kPi * chance(id + 1));
                    const double at = f + bend * wide * 0.5;
                    if (at < 20 || at > 18000) continue;
                    out.push_back({ static_cast<u32>(at / bin + 0.5), mixed(id + 2) & (kCloudTable - 1), static_cast<float>(loud / sqrt(static_cast<double>(shape.lines))), 0 });
                }
            }
            return out;
        }

        const char* const kShader = R"(
struct Partial { uint cycles; uint phase; float amplitude; uint unused; };
StructuredBuffer<Partial> partials : register(t0);
RWStructuredBuffer<float> table : register(u0);
cbuffer Range : register(b0) { uint first; uint count; uint2 pad; };
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    float sum = 0;
    for (uint i = first; i < first + count; i++)
    {
        Partial p = partials[i];
        // Whole cycles of a table that is a power of two: the phase is exact, however far in.
        uint at = (p.cycles * id.x + p.phase) & 262143u;
        sum += p.amplitude * sin(at * (6.283185307179586 / 262144.0));
    }
    table[id.x] += sum;
}
)";

        const char* const kGrainShader = R"(
struct Grain { float phase; float w0; float w1; float loud0; float loud1; float left; float right; float unused; };
StructuredBuffer<Grain> grains : register(t0);
RWStructuredBuffer<float2> frames : register(u0);
cbuffer Range : register(b0) { uint voices; uint hop; uint2 pad; };
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint block = id.x / hop;
    float n = float(id.x % hop), length = float(hop);
    float2 sum = 0;
    for (uint i = 0; i < voices; i++)
    {
        Grain g = grains[block * voices + i];
        float loud = g.loud0 + (g.loud1 - g.loud0) * (n / length);
        if (loud < 1e-6) continue;
        float s = loud * sin(g.phase + g.w0 * n + (g.w1 - g.w0) * n * n / (2 * length));
        sum += float2(s * g.left, s * g.right);
    }
    frames[id.x] = sum;
}
)";

        template <class T> void drop(T*& p)
        {
            if (p) p->Release();
            p = nullptr;
        }

        // The studio's own device, apart from the one the window is drawn with: asked from whichever thread needs a table.
        struct Card
        {
            ID3D11Device* device = nullptr;
            ID3D11DeviceContext* context = nullptr;
            ID3D11ComputeShader* shader = nullptr;
            ID3D11ComputeShader* grainShader = nullptr;
            std::string name;
            bool tried = false;

            ~Card()
            {
                drop(shader);
                drop(grainShader);
                drop(context);
                drop(device);
            }

            bool ready()
            {
                if (tried) return shader != nullptr;
                tried = true;
                const D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
                if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context))) return false;
                ID3DBlob* code = nullptr;
                ID3DBlob* errors = nullptr;
                const HRESULT made = D3DCompile(kShader, strlen(kShader), "cloud", nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
                if (SUCCEEDED(made)) device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &shader);
                drop(code);
                drop(errors);
                if (SUCCEEDED(D3DCompile(kGrainShader, strlen(kGrainShader), "flock", nullptr, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors)))
                    device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &grainShader);
                drop(code);
                drop(errors);
                IDXGIDevice* dxgi = nullptr;
                IDXGIAdapter* adapter = nullptr;
                if (shader && SUCCEEDED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)))
                {
                    DXGI_ADAPTER_DESC d = {};
                    adapter->GetDesc(&d);
                    char text[256] = {};
                    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, text, 255, nullptr, nullptr);
                    name = text;
                }
                drop(adapter);
                drop(dxgi);
                return shader != nullptr;
            }

            // The data in, the shader dispatched as often as each says with its own numbers, the result read back.
            bool run(ID3D11ComputeShader* with, const void* data, UINT items, UINT stride, UINT outItems, UINT outStride, UINT threads,
                     const std::vector<std::array<u32, 4>>& passes, void* result)
            {
                ID3D11Buffer *in = nullptr, *out = nullptr, *back = nullptr, *range = nullptr;
                ID3D11ShaderResourceView* reads = nullptr;
                ID3D11UnorderedAccessView* writes = nullptr;
                auto buffer = [&](UINT bytes, UINT each, D3D11_USAGE usage, UINT bind, UINT access, const void* from, ID3D11Buffer** made) {
                    D3D11_BUFFER_DESC d = {};
                    d.ByteWidth = bytes;
                    d.Usage = usage;
                    d.BindFlags = bind;
                    d.CPUAccessFlags = access;
                    d.StructureByteStride = each;
                    d.MiscFlags = each ? D3D11_RESOURCE_MISC_BUFFER_STRUCTURED : 0;
                    const D3D11_SUBRESOURCE_DATA s = { from, 0, 0 };
                    return SUCCEEDED(device->CreateBuffer(&d, from ? &s : nullptr, made));
                };
                const UINT bytes = outItems * outStride;
                bool ok = buffer(items * stride, stride, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, data, &in)
                    && buffer(bytes, outStride, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, nullptr, &out)
                    && buffer(bytes, 0, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, nullptr, &back)
                    && buffer(16, 0, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, nullptr, &range)
                    && SUCCEEDED(device->CreateShaderResourceView(in, nullptr, &reads))
                    && SUCCEEDED(device->CreateUnorderedAccessView(out, nullptr, &writes));
                if (ok)
                {
                    const UINT zero[4] = {};
                    context->ClearUnorderedAccessViewUint(writes, zero);
                    context->CSSetShader(with, nullptr, 0);
                    context->CSSetShaderResources(0, 1, &reads);
                    context->CSSetUnorderedAccessViews(0, 1, &writes, nullptr);
                    context->CSSetConstantBuffers(0, 1, &range);
                    // In slices: the system stops a card that is busy with one thing too long.
                    for (const auto& pass : passes)
                    {
                        context->UpdateSubresource(range, 0, nullptr, pass.data(), 0, 0);
                        context->Dispatch(threads, 1, 1);
                        context->Flush();
                    }
                    context->CopyResource(back, out);
                    D3D11_MAPPED_SUBRESOURCE map = {};
                    ok = SUCCEEDED(context->Map(back, 0, D3D11_MAP_READ, 0, &map));
                    if (ok)
                    {
                        memcpy(result, map.pData, bytes);
                        context->Unmap(back, 0);
                    }
                    context->ClearState();
                }
                drop(writes);
                drop(reads);
                drop(range);
                drop(back);
                drop(out);
                drop(in);
                return ok;
            }
        };

        std::mutex lock;
        Card card;
        std::mutex streamLock;
        Card streamCard;
        bool usedCard = false;

        void onProcessor(const std::vector<Partial>& partials, std::vector<float>& into)
        {
            std::vector<float> sine(kCloudTable);
            for (u32 i = 0; i < kCloudTable; i++) sine[i] = static_cast<float>(sin(2 * kPi * i / kCloudTable));
            into.assign(kCloudTable, 0.0f);
            const u32 threads = std::max(1u, std::thread::hardware_concurrency()), share = (kCloudTable + threads - 1) / threads;
            std::vector<std::thread> all;
            for (u32 t = 0; t < threads; t++)
                all.emplace_back([&, t] {
                    const u32 from = t * share, to = std::min(kCloudTable, from + share);
                    for (const Partial& p : partials)
                        for (u32 i = from; i < to; i++) into[i] += p.amplitude * sine[(p.cycles * i + p.phase) & (kCloudTable - 1)];
                });
            for (std::thread& t : all) t.join();
        }
    }

    bool sumPartials(const std::vector<Partial>& partials, std::vector<float>& into, bool onCard)
    {
        std::lock_guard<std::mutex> held(lock);
        if (!onCard)
        {
            onProcessor(partials, into);
            return true;
        }
        if (!card.ready() || partials.empty()) return false;
        std::vector<std::array<u32, 4>> passes;
        const u32 total = static_cast<u32>(partials.size());
        for (u32 first = 0; first < total; first += 192) passes.push_back({ first, std::min(192u, total - first), 0, 0 });
        into.resize(kCloudTable);
        if (!card.run(card.shader, partials.data(), total, sizeof(Partial), kCloudTable, sizeof(float), kCloudTable / 64, passes, into.data())) return false;
        usedCard = true;
        return true;
    }

    bool sumGrains(const std::vector<Grain>& grains, u32 voices, u32 blocks, u32 hop, float* stereo, bool onCard, bool streaming)
    {
        std::lock_guard<std::mutex> held(streaming ? streamLock : lock);
        Card& on = streaming ? streamCard : card;
        const u32 frames = blocks * hop;
        if (onCard)
        {
            if (!on.ready() || !on.grainShader || grains.empty()) return false;
            std::vector<float> out(static_cast<size_t>((frames + 63) / 64 * 64) * 2);
            const std::vector<std::array<u32, 4>> passes{ { voices, hop, 0, 0 } };
            if (!on.run(on.grainShader, grains.data(), static_cast<UINT>(grains.size()), sizeof(Grain), static_cast<UINT>(out.size() / 2), sizeof(float) * 2,
                          (frames + 63) / 64, passes, out.data()))
                return false;
            for (size_t i = 0; i < static_cast<size_t>(frames) * 2; i++) stereo[i] += out[i];
            if (!streaming) usedCard = true;
            return true;
        }
        const u32 threads = std::max(1u, std::thread::hardware_concurrency());
        std::vector<std::thread> all;
        for (u32 t = 0; t < threads; t++)
            all.emplace_back([&, t] {
                for (u32 b = t; b < blocks; b += threads)
                    for (u32 i = 0; i < voices; i++)
                    {
                        const Grain& g = grains[static_cast<size_t>(b) * voices + i];
                        if (g.loud0 < 1e-6f && g.loud1 < 1e-6f) continue;
                        float* into = stereo + static_cast<size_t>(b) * hop * 2;
                        for (u32 n = 0; n < hop; n++)
                        {
                            const float along = static_cast<float>(n) / hop;
                            const float v = (g.loud0 + (g.loud1 - g.loud0) * along) * std::sin(g.phase + g.w0 * n + (g.w1 - g.w0) * n * along * 0.5f);
                            into[n * 2] += v * g.left;
                            into[n * 2 + 1] += v * g.right;
                        }
                    }
            });
        for (std::thread& t : all) t.join();
        return true;
    }

    std::string cloudCard()
    {
        std::lock_guard<std::mutex> held(lock);
        return usedCard ? card.name : std::string();
    }

    void makeCloud(Instrument& in)
    {
        static std::mutex cacheLock;
        static std::map<std::string, std::vector<Sample>> cache;
        std::lock_guard<std::mutex> held(cacheLock);
        const Shape* shape = &kShapes[0];
        for (const Shape& s : kShapes)
            if (in.preset == s.name) shape = &s;
        std::vector<Sample>& made = cache[shape->name];
        // A table every six semitones, so none is stretched far from its own pitch.
        constexpr int kFirst = 36, kEvery = 6, kTables = 9;
        for (int k = static_cast<int>(made.size()); k < kTables; k++)
        {
            const int key = kFirst + k * kEvery;
            const std::vector<Partial> partials = partialsOf(*shape, 440.0 * pow(2.0, (key - 69) / 12.0), static_cast<u32>(shape - kShapes + 1) * 7919u + static_cast<u32>(k));
            std::vector<float> sum;
            if (!sumPartials(partials, sum, true)) sumPartials(partials, sum, false);
            double power = 0;
            float peak = 1e-9f;
            for (float v : sum)
            {
                power += static_cast<double>(v) * v;
                peak = std::max(peak, std::fabs(v));
            }
            // All as loud as each other, and none over the top.
            const float scale = std::min(0.95f / peak, static_cast<float>(0.22 / std::sqrt(power / kCloudTable + 1e-12)));
            auto data = std::make_shared<std::vector<short>>(kCloudTable);
            for (u32 i = 0; i < kCloudTable; i++) (*data)[i] = static_cast<short>(sum[i] * scale * 32767);
            Sample s;
            s.data = data;
            s.loopLength = kCloudTable;
            s.rate = kRate * pow(2.0, (60 - key) / 12.0);
            made.push_back(s);
        }
        in.samples = made;
        for (int k = 0; k < 128; k++) in.map[k] = static_cast<u8>(std::max(0, std::min(kTables - 1, (k - kFirst + kEvery / 2) / kEvery)));
        in.attack = shape->attack;
        in.decay = 0.1f;
        in.sustain = 1;
        in.release = shape->release;
        in.gain = 1;
    }
}
