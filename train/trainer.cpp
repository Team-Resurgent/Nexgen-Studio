// Our own singing voice: sounds and pitch in, a mel spectrum out, which a vocoder turns into sound.
//
//   voice-trainer train data.bin model.pt [steps [start.pt]]
//   voice-trainer sharpen data.bin model.pt sharp.pt [steps]
//   voice-trainer sing  model.pt features.bin mel.bin [sharp.pt]
//   voice-trainer curve data.bin model.pt [steps]        (make_curves.py's pitch or timing)
//   voice-trainer draw  model.pt features.bin curve.bin
//   voice-trainer check
//
// The model trained on the plain difference gives the average of the ways a sound could come out, which is muffled.
// The sharpener is trained after it: it starts from that answer with noise mixed in, and finds its way to one
// spectrum such as the singer might really have made (a shallow rectified flow).
//
// The data is make_data.py's. A frame is 512 samples at 44.1 kHz.
#include <torch/torch.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace
{
    constexpr int kChannels = 256, kCrop = 256, kBatch = 24, kInputs = 4;

    struct Block : torch::nn::Module
    {
        torch::nn::Conv1d wide{ nullptr }, mix{ nullptr };
        torch::nn::LayerNorm norm{ nullptr };
        Block(int dilation, int channels = kChannels)
        {
            wide = register_module("wide", torch::nn::Conv1d(torch::nn::Conv1dOptions(channels, channels, 5).padding(2 * dilation).dilation(dilation)));
            mix = register_module("mix", torch::nn::Conv1d(torch::nn::Conv1dOptions(channels, channels, 1)));
            norm = register_module("norm", torch::nn::LayerNorm(torch::nn::LayerNormOptions({ channels })));
        }
        torch::Tensor forward(torch::Tensor x)
        {
            auto y = norm(x.transpose(1, 2)).transpose(1, 2);
            return x + mix(torch::gelu(wide(y)));
        }
    };

    // Which sound each frame is, and its pitch and place in the sound; a stack of convolutions that look ever wider.
    struct Model : torch::nn::Module
    {
        torch::nn::Embedding sound{ nullptr };
        torch::nn::Conv1d in{ nullptr }, out{ nullptr };
        std::vector<std::shared_ptr<Block>> blocks;
        torch::Tensor mean, spread;     // of the mel, a band at a time
        Model(int phones, int bins)
        {
            sound = register_module("sound", torch::nn::Embedding(phones, kChannels));
            in = register_module("numbers", torch::nn::Conv1d(torch::nn::Conv1dOptions(kInputs, kChannels, 1)));
            for (int i = 0; i < 10; i++) blocks.push_back(register_module("block" + std::to_string(i), std::make_shared<Block>(1 << (i % 5))));
            out = register_module("out", torch::nn::Conv1d(torch::nn::Conv1dOptions(kChannels, bins, 1)));
            mean = register_buffer("mean", torch::zeros({ bins }));
            spread = register_buffer("spread", torch::ones({ bins }));
        }
        // phones [batch, frames], numbers [batch, kInputs, frames] -> [batch, bins, frames], in the mel's own spread
        torch::Tensor forward(torch::Tensor phones, torch::Tensor numbers)
        {
            auto x = sound(phones).transpose(1, 2) + in(numbers);
            for (auto& b : blocks) x = b->forward(x);
            return out(x);
        }
    };

    // How much of the first model's answer the sharpener starts from, the rest being noise; and its steps from there.
    constexpr float kStart = 0.4f;
    constexpr int kSteps = 24;

    // Given a part-noisy mel, the first model's mel and what is being sung: which way, and how far, to the clean one.
    struct Sharpener : torch::nn::Module
    {
        torch::nn::Embedding sound{ nullptr };
        torch::nn::Conv1d numbers{ nullptr }, noisy{ nullptr }, coarse{ nullptr }, out{ nullptr };
        torch::nn::Linear when{ nullptr }, when2{ nullptr };
        std::vector<std::shared_ptr<Block>> blocks;
        Sharpener(int phones, int bins)
        {
            sound = register_module("sound", torch::nn::Embedding(phones, kChannels));
            numbers = register_module("numbers", torch::nn::Conv1d(torch::nn::Conv1dOptions(kInputs, kChannels, 1)));
            noisy = register_module("noisy", torch::nn::Conv1d(torch::nn::Conv1dOptions(bins, kChannels, 1)));
            coarse = register_module("coarse", torch::nn::Conv1d(torch::nn::Conv1dOptions(bins, kChannels, 1)));
            when = register_module("when", torch::nn::Linear(64, kChannels));
            when2 = register_module("when2", torch::nn::Linear(kChannels, kChannels));
            for (int i = 0; i < 12; i++) blocks.push_back(register_module("block" + std::to_string(i), std::make_shared<Block>(1 << (i % 4))));
            out = register_module("out", torch::nn::Conv1d(torch::nn::Conv1dOptions(kChannels, bins, 1)));
        }
        // t [batch]: 0 all noise, 1 clean
        torch::Tensor forward(torch::Tensor x, torch::Tensor first, torch::Tensor phones, torch::Tensor n, torch::Tensor t)
        {
            const auto rates = torch::exp(torch::arange(32, x.options().dtype(torch::kFloat32)) * (-std::log(1000.0f) / 32));
            const auto turn = t.unsqueeze(1) * 1000.0f * rates.unsqueeze(0);
            const auto told = when2(torch::gelu(when(torch::cat({ turn.sin(), turn.cos() }, 1)))).unsqueeze(2);
            auto y = noisy(x) + coarse(first) + sound(phones).transpose(1, 2) + numbers(n) + told;
            for (auto& b : blocks) y = b->forward(y + told);
            return out(y);
        }
    };

    struct Phrase
    {
        torch::Tensor phones, numbers, mel;     // [frames], [kInputs, frames], [bins, frames]
    };

    // The pitch as two numbers (how high, and whether there is one), the place in the sound, the sound's length.
    torch::Tensor numbersOf(const std::vector<float>& f0, const std::vector<float>& where, const std::vector<float>& length)
    {
        const int64_t n = static_cast<int64_t>(f0.size());
        auto t = torch::zeros({ kInputs, n });
        auto a = t.accessor<float, 2>();
        for (int64_t i = 0; i < n; i++)
        {
            a[0][i] = f0[i] > 0 ? std::log2(f0[i] / 261.63f) : 0.0f;
            a[1][i] = f0[i] > 0 ? 1.0f : 0.0f;
            a[2][i] = where[i];
            a[3][i] = std::log(length[i]) / 3.0f;
        }
        return t;
    }

    bool load(const std::string& path, std::vector<Phrase>& all, int& phones, int& bins, bool withMel)
    {
        std::ifstream f(path, std::ios::binary);
        char magic[4];
        int32_t p = 0, b = 0, n = 0;
        if (!f.read(magic, 4) || std::memcmp(magic, "NXVD", 4) || !f.read(reinterpret_cast<char*>(&p), 4) || !f.read(reinterpret_cast<char*>(&b), 4)) return false;
        phones = p;
        bins = b;
        while (f.read(reinterpret_cast<char*>(&n), 4) && n > 0 && n < 1000000)
        {
            std::vector<int32_t> ids(n);
            std::vector<float> f0(n), where(n), length(n), mel(static_cast<size_t>(n) * (withMel ? bins : 0));
            f.read(reinterpret_cast<char*>(ids.data()), n * 4);
            f.read(reinterpret_cast<char*>(f0.data()), n * 4);
            f.read(reinterpret_cast<char*>(where.data()), n * 4);
            f.read(reinterpret_cast<char*>(length.data()), n * 4);
            if (withMel) f.read(reinterpret_cast<char*>(mel.data()), mel.size() * 4);
            if (!f) break;      // a file still being written ends part way
            Phrase x;
            x.phones = torch::from_blob(ids.data(), { n }, torch::kInt32).to(torch::kInt64);
            x.numbers = numbersOf(f0, where, length);
            if (withMel) x.mel = torch::from_blob(mel.data(), { n, bins }, torch::kFloat32).clone().t();
            all.push_back(std::move(x));
        }
        return !all.empty();
    }

    torch::Device best() { return torch::cuda::is_available() ? torch::Device(torch::kCUDA) : torch::Device(torch::kCPU); }

    std::shared_ptr<Model> loadModel(const std::string& saved, int& phones, int& bins)
    {
        torch::serialize::InputArchive a;
        a.load_from(saved);
        torch::Tensor p, b;
        a.read("phones", p);
        a.read("bins", b);
        phones = static_cast<int>(p.item<int64_t>());
        bins = static_cast<int>(b.item<int64_t>());
        auto model = std::make_shared<Model>(phones, bins);
        model->load(a);
        return model;
    }

    // Random stretches of the phrases, side by side.
    void crops(const std::vector<Phrase>& learn, std::mt19937& random, int bins, torch::Device device,
               torch::Tensor& p, torch::Tensor& n, torch::Tensor& m, torch::Tensor& mask)
    {
        p = torch::zeros({ kBatch, kCrop }, torch::kInt64);
        n = torch::zeros({ kBatch, kInputs, kCrop });
        m = torch::zeros({ kBatch, bins, kCrop });
        mask = torch::zeros({ kBatch, 1, kCrop });
        for (int i = 0; i < kBatch; i++)
        {
            const Phrase& x = learn[random() % learn.size()];
            const int64_t have = x.phones.size(0), take = std::min<int64_t>(kCrop, have);
            const int64_t from = have > kCrop ? static_cast<int64_t>(random() % (have - kCrop)) : 0;
            p[i].slice(0, 0, take).copy_(x.phones.slice(0, from, from + take));
            n[i].slice(1, 0, take).copy_(x.numbers.slice(1, from, from + take));
            m[i].slice(1, 0, take).copy_(x.mel.slice(1, from, from + take));
            mask[i].slice(1, 0, take).fill_(1);
        }
        p = p.to(device); n = n.to(device); m = m.to(device); mask = mask.to(device);
    }

    // Up to speed gently, then down along a cosine.
    void pace(torch::optim::AdamW& adam, double rate, int step, int steps)
    {
        const double at = std::min(1.0, step / 500.0) * (0.05 + 0.95 * 0.5 * (1 + std::cos(3.14159265 * step / steps)));
        for (auto& g : adam.param_groups()) static_cast<torch::optim::AdamWOptions&>(g.options()).lr(rate * at);
    }

    int sharpen(const std::string& data, const std::string& first, const std::string& save, int steps)
    {
        std::vector<Phrase> all, learn;
        int phones = 0, bins = 0;
        if (!load(data, all, phones, bins, true)) { std::fprintf(stderr, "cannot read %s\n", data.c_str()); return 1; }
        for (size_t i = 0; i < all.size(); i++) if (i % 25 != 24) learn.push_back(all[i]);

        torch::manual_seed(2);
        const auto device = best();
        int p0 = 0, b0 = 0;
        auto model = loadModel(first, p0, b0);
        if (p0 != phones || b0 != bins) { std::fprintf(stderr, "the model does not fit the data\n"); return 1; }
        model->to(device);
        model->eval();
        // A running average of the weights is what is kept: steadier than any one step's.
        auto sharp = std::make_shared<Sharpener>(phones, bins), kept = std::make_shared<Sharpener>(phones, bins);
        sharp->to(device);
        kept->to(device);
        {
            torch::NoGradGuard off;
            for (size_t i = 0; i < sharp->parameters().size(); i++) kept->parameters()[i].copy_(sharp->parameters()[i]);
        }

        const double rate = 4e-4;
        torch::optim::AdamW adam(sharp->parameters(), torch::optim::AdamWOptions(rate).weight_decay(0.01));
        std::mt19937 random(2);
        const auto began = std::chrono::steady_clock::now();
        double sum = 0;
        int since = 0;
        for (int step = 1; step <= steps; step++)
        {
            pace(adam, rate, step, steps);
            torch::Tensor p, n, m, mask, coarse;
            crops(learn, random, bins, device, p, n, m, mask);
            const auto want = (m - model->mean.view({ 1, -1, 1 })) / model->spread.view({ 1, -1, 1 });
            {
                torch::NoGradGuard off;
                coarse = model->forward(p, n);
            }
            const auto t = kStart + (1 - kStart) * torch::rand({ kBatch }, want.options());
            const auto noise = torch::randn_like(want);
            const auto x = noise + t.view({ -1, 1, 1 }) * (want - noise);
            const auto off = sharp->forward(x, coarse, p, n, t) - (want - noise);
            const auto loss = (off.square() * mask).sum() / (mask.sum() * bins);
            adam.zero_grad();
            loss.backward();
            torch::nn::utils::clip_grad_norm_(sharp->parameters(), 1.0);
            adam.step();
            {
                torch::NoGradGuard none;
                const double keep = std::min(0.999, step / (step + 10.0));
                const auto from = sharp->parameters();
                auto to = kept->parameters();
                for (size_t i = 0; i < to.size(); i++) to[i].mul_(keep).add_(from[i], 1 - keep);
            }
            sum += loss.item<double>();
            since++;
            if (step == 1 || step % 500 == 0 || step == steps)
            {
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
                std::printf("step %d of %d: loss %.4f, %.0f s\n", step, steps, sum / since, seconds);
                std::fflush(stdout);
                sum = 0;
                since = 0;
                torch::serialize::OutputArchive a;
                kept->save(a);
                a.save_to(save);
            }
        }
        return 0;
    }

    int train(const std::string& data, const std::string& save, int steps, const std::string& start)
    {
        std::vector<Phrase> all;
        int phones = 0, bins = 0;
        if (!load(data, all, phones, bins, true)) { std::fprintf(stderr, "cannot read %s\n", data.c_str()); return 1; }
        // One in twenty-five is never trained on, to see that it learns the voice and not the phrases.
        std::vector<Phrase> learn, held;
        for (size_t i = 0; i < all.size(); i++) (i % 25 == 24 ? held : learn).push_back(all[i]);
        if (held.empty()) { std::fprintf(stderr, "too little data\n"); return 1; }

        torch::manual_seed(1);
        const auto device = best();
        // Going on from a model already trained keeps its idea of the mel's middle and spread, and goes more gently.
        auto model = std::make_shared<Model>(phones, bins);
        if (!start.empty())
        {
            int p0 = 0, b0 = 0;
            model = loadModel(start, p0, b0);
            if (p0 != phones || b0 != bins) { std::fprintf(stderr, "the model does not fit the data\n"); return 1; }
        }
        else
        {
            std::vector<torch::Tensor> mels;
            for (auto& x : learn) mels.push_back(x.mel);
            const auto every = torch::cat(mels, 1);
            torch::NoGradGuard off;
            model->mean.copy_(every.mean(1));
            model->spread.copy_(every.std(1).clamp_min(0.1));
        }
        model->to(device);
        int64_t frames = 0, weights = 0;
        for (auto& x : learn) frames += x.phones.size(0);
        for (auto& p : model->parameters()) weights += p.numel();
        std::printf("%zu phrases (%.1f minutes), %zu held back; %.2f million weights, on the %s\n", learn.size(), frames * 512.0 / 44100 / 60, held.size(),
                    weights / 1e6, device.is_cuda() ? "graphics card" : "processor");

        const double rate = start.empty() ? 6e-4 : 2e-4;
        torch::optim::AdamW adam(model->parameters(), torch::optim::AdamWOptions(rate).weight_decay(0.01));
        std::mt19937 random(1);
        auto judge = [&]() {
            torch::NoGradGuard off;
            model->eval();
            double sum = 0, count = 0;
            for (auto& x : held)
            {
                const auto want = x.mel.to(device).unsqueeze(0);
                const auto got = model->forward(x.phones.to(device).unsqueeze(0), x.numbers.to(device).unsqueeze(0));
                const auto made = got * model->spread.view({ 1, -1, 1 }) + model->mean.view({ 1, -1, 1 });
                sum += (made - want).abs().sum().item<double>();
                count += static_cast<double>(want.numel());
            }
            model->train();
            return sum / count;
        };

        const auto began = std::chrono::steady_clock::now();
        for (int step = 1; step <= steps; step++)
        {
            pace(adam, rate, step, steps);
            torch::Tensor p, n, m, mask;
            crops(learn, random, bins, device, p, n, m, mask);
            const auto want = (m - model->mean.view({ 1, -1, 1 })) / model->spread.view({ 1, -1, 1 });
            const auto got = model->forward(p, n);
            const auto loss = ((got - want).abs() * mask).sum() / (mask.sum() * bins);
            adam.zero_grad();
            loss.backward();
            torch::nn::utils::clip_grad_norm_(model->parameters(), 1.0);
            adam.step();
            if (step == 1 || step % 500 == 0 || step == steps)
            {
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
                std::printf("step %d of %d: loss %.4f, held-back error %.4f, %.0f s\n", step, steps, loss.item<float>(), judge(), seconds);
                std::fflush(stdout);
                torch::serialize::OutputArchive a;
                model->save(a);
                a.write("phones", torch::tensor(static_cast<int64_t>(phones)));
                a.write("bins", torch::tensor(static_cast<int64_t>(bins)));
                a.save_to(save);
            }
        }
        return 0;
    }

    int sing(const std::string& saved, const std::string& features, const std::string& out, const std::string& sharpened)
    {
        int phones = 0, bins = 0;
        auto model = loadModel(saved, phones, bins);
        const auto device = best();
        model->to(device);
        model->eval();
        std::shared_ptr<Sharpener> sharp;
        if (!sharpened.empty())
        {
            torch::serialize::InputArchive a;
            a.load_from(sharpened);
            sharp = std::make_shared<Sharpener>(phones, bins);
            sharp->load(a);
            sharp->to(device);
            sharp->eval();
        }
        torch::manual_seed(3);          // the same song comes out the same every time
        std::vector<Phrase> all;
        int p = 0, b = 0;
        if (!load(features, all, p, b, false)) { std::fprintf(stderr, "cannot read %s\n", features.c_str()); return 1; }
        std::ofstream f(out, std::ios::binary);
        torch::NoGradGuard off;
        for (auto& x : all)
        {
            const auto ids = x.phones.to(device).unsqueeze(0);
            const auto n0 = x.numbers.to(device).unsqueeze(0);
            auto mel = model->forward(ids, n0);
            if (sharp)
            {
                const auto coarse = mel;
                mel = kStart * coarse + (1 - kStart) * torch::randn_like(coarse);
                for (int i = 0; i < kSteps; i++)
                {
                    const float dt = (1 - kStart) / kSteps;
                    const auto t = torch::full({ 1 }, kStart + i * dt, coarse.options());
                    mel = mel + dt * sharp->forward(mel, coarse, ids, n0, t);
                }
            }
            mel = mel * model->spread.view({ 1, -1, 1 }) + model->mean.view({ 1, -1, 1 });
            const auto flat = mel[0].t().contiguous().to(torch::kCPU);
            const int32_t n = static_cast<int32_t>(flat.size(0));
            f.write(reinterpret_cast<const char*>(&n), 4);
            f.write(reinterpret_cast<const char*>(flat.data_ptr<float>()), flat.numel() * 4);
        }
        return 0;
    }

    // A curve drawn over a sequence: the pitch, frame by frame, or how long each sound lasts, sound by sound. A singer
    // doesn't do it the same way twice, so it is learned as a rectified flow from noise, not as an average.
    constexpr int kThin = 160, kDraws = 32;

    struct Drawer : torch::nn::Module
    {
        torch::nn::Embedding sound{ nullptr };
        torch::nn::Conv1d told{ nullptr }, noisy{ nullptr }, out{ nullptr };
        torch::nn::Linear when{ nullptr }, when2{ nullptr };
        std::vector<std::shared_ptr<Block>> blocks;
        torch::Tensor mean, spread;     // of the curve
        Drawer(int phones, int inputs)
        {
            sound = register_module("sound", torch::nn::Embedding(phones, kThin));
            told = register_module("told", torch::nn::Conv1d(torch::nn::Conv1dOptions(inputs, kThin, 1)));
            noisy = register_module("noisy", torch::nn::Conv1d(torch::nn::Conv1dOptions(1, kThin, 1)));
            when = register_module("when", torch::nn::Linear(64, kThin));
            when2 = register_module("when2", torch::nn::Linear(kThin, kThin));
            for (int i = 0; i < 8; i++) blocks.push_back(register_module("block" + std::to_string(i), std::make_shared<Block>(1 << (i % 4), kThin)));
            out = register_module("out", torch::nn::Conv1d(torch::nn::Conv1dOptions(kThin, 1, 1)));
            mean = register_buffer("mean", torch::zeros({ 1 }));
            spread = register_buffer("spread", torch::ones({ 1 }));
        }
        torch::Tensor forward(torch::Tensor x, torch::Tensor phones, torch::Tensor n, torch::Tensor t)
        {
            const auto rates = torch::exp(torch::arange(32, x.options().dtype(torch::kFloat32)) * (-std::log(1000.0f) / 32));
            const auto turn = t.unsqueeze(1) * 1000.0f * rates.unsqueeze(0);
            const auto time = when2(torch::gelu(when(torch::cat({ turn.sin(), turn.cos() }, 1)))).unsqueeze(2);
            auto y = noisy(x) + sound(phones).transpose(1, 2) + told(n) + time;
            for (auto& b : blocks) y = b->forward(y + time);
            return out(y);
        }
    };

    struct Line
    {
        torch::Tensor phones, inputs, curve, counts;    // [n], [inputs, n], [1, n], [1, n]
    };

    bool loadLines(const std::string& path, std::vector<Line>& all, int& phones, int& inputs, bool withCurve)
    {
        std::ifstream f(path, std::ios::binary);
        char magic[4];
        int32_t p = 0, k = 0, n = 0;
        if (!f.read(magic, 4) || std::memcmp(magic, "NXCV", 4) || !f.read(reinterpret_cast<char*>(&p), 4) || !f.read(reinterpret_cast<char*>(&k), 4)) return false;
        phones = p;
        inputs = k;
        while (f.read(reinterpret_cast<char*>(&n), 4) && n > 0 && n < 1000000)
        {
            std::vector<int32_t> ids(n);
            std::vector<float> in(static_cast<size_t>(n) * k), curve(n), counts(n);
            f.read(reinterpret_cast<char*>(ids.data()), n * 4);
            f.read(reinterpret_cast<char*>(in.data()), in.size() * 4);
            if (withCurve)
            {
                f.read(reinterpret_cast<char*>(curve.data()), n * 4);
                f.read(reinterpret_cast<char*>(counts.data()), n * 4);
            }
            if (!f) break;
            Line x;
            x.phones = torch::from_blob(ids.data(), { n }, torch::kInt32).to(torch::kInt64);
            x.inputs = torch::from_blob(in.data(), { k, n }, torch::kFloat32).clone();
            x.curve = torch::from_blob(curve.data(), { 1, n }, torch::kFloat32).clone();
            x.counts = torch::from_blob(counts.data(), { 1, n }, torch::kFloat32).clone();
            all.push_back(std::move(x));
        }
        return !all.empty();
    }

    int curve(const std::string& data, const std::string& save, int steps)
    {
        std::vector<Line> all;
        int phones = 0, inputs = 0;
        if (!loadLines(data, all, phones, inputs, true)) { std::fprintf(stderr, "cannot read %s\n", data.c_str()); return 1; }
        torch::manual_seed(4);
        const auto device = best();
        auto model = std::make_shared<Drawer>(phones, inputs), kept = std::make_shared<Drawer>(phones, inputs);
        {
            std::vector<torch::Tensor> counted;
            for (auto& x : all) counted.push_back(x.curve.masked_select(x.counts > 0));
            const auto every = torch::cat(counted);
            torch::NoGradGuard off;
            model->mean.copy_(every.mean());
            model->spread.copy_(every.std().clamp_min(0.05));
            for (size_t i = 0; i < model->parameters().size(); i++) kept->parameters()[i].copy_(model->parameters()[i]);
            kept->mean.copy_(model->mean);
            kept->spread.copy_(model->spread);
        }
        model->to(device);
        kept->to(device);
        std::printf("%zu lines, on the %s\n", all.size(), device.is_cuda() ? "graphics card" : "processor");

        const double rate = 1e-3;
        torch::optim::AdamW adam(model->parameters(), torch::optim::AdamWOptions(rate).weight_decay(0.01));
        std::mt19937 random(4);
        const auto began = std::chrono::steady_clock::now();
        double sum = 0;
        int since = 0;
        constexpr int kMany = 48;
        for (int step = 1; step <= steps; step++)
        {
            pace(adam, rate, step, steps);
            auto p = torch::zeros({ kMany, kCrop }, torch::kInt64);
            auto n = torch::zeros({ kMany, inputs, kCrop });
            auto c = torch::zeros({ kMany, 1, kCrop }), mask = torch::zeros({ kMany, 1, kCrop });
            for (int i = 0; i < kMany; i++)
            {
                const Line& x = all[random() % all.size()];
                const int64_t have = x.phones.size(0), take = std::min<int64_t>(kCrop, have);
                const int64_t from = have > kCrop ? static_cast<int64_t>(random() % (have - kCrop)) : 0;
                p[i].slice(0, 0, take).copy_(x.phones.slice(0, from, from + take));
                n[i].slice(1, 0, take).copy_(x.inputs.slice(1, from, from + take));
                c[i].slice(1, 0, take).copy_(x.curve.slice(1, from, from + take));
                mask[i].slice(1, 0, take).copy_(x.counts.slice(1, from, from + take));
            }
            p = p.to(device); n = n.to(device); c = c.to(device); mask = mask.to(device);
            const auto want = (c - model->mean.view({ 1, 1, 1 })) / model->spread.view({ 1, 1, 1 });
            const auto t = torch::rand({ kMany }, want.options());
            const auto noise = torch::randn_like(want);
            const auto x = noise + t.view({ -1, 1, 1 }) * (want - noise);
            const auto off = model->forward(x, p, n, t) - (want - noise);
            const auto loss = (off.square() * mask).sum() / mask.sum();
            adam.zero_grad();
            loss.backward();
            torch::nn::utils::clip_grad_norm_(model->parameters(), 1.0);
            adam.step();
            {
                torch::NoGradGuard none;
                const double keep = std::min(0.999, step / (step + 10.0));
                const auto from = model->parameters();
                auto to = kept->parameters();
                for (size_t i = 0; i < to.size(); i++) to[i].mul_(keep).add_(from[i], 1 - keep);
            }
            sum += loss.item<double>();
            since++;
            if (step == 1 || step % 500 == 0 || step == steps)
            {
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
                std::printf("step %d of %d: loss %.4f, %.0f s\n", step, steps, sum / since, seconds);
                std::fflush(stdout);
                sum = 0;
                since = 0;
                torch::serialize::OutputArchive a;
                kept->save(a);
                a.write("phones", torch::tensor(static_cast<int64_t>(phones)));
                a.write("inputs", torch::tensor(static_cast<int64_t>(inputs)));
                a.save_to(save);
            }
        }
        return 0;
    }

    int draw(const std::string& saved, const std::string& features, const std::string& out)
    {
        torch::serialize::InputArchive a;
        a.load_from(saved);
        torch::Tensor p0, k0;
        a.read("phones", p0);
        a.read("inputs", k0);
        auto model = std::make_shared<Drawer>(static_cast<int>(p0.item<int64_t>()), static_cast<int>(k0.item<int64_t>()));
        model->load(a);
        const auto device = best();
        model->to(device);
        model->eval();
        std::vector<Line> all;
        int p = 0, k = 0;
        if (!loadLines(features, all, p, k, false)) { std::fprintf(stderr, "cannot read %s\n", features.c_str()); return 1; }
        std::ofstream f(out, std::ios::binary);
        torch::NoGradGuard off;
        torch::manual_seed(5);
        for (auto& x : all)
        {
            const auto ids = x.phones.to(device).unsqueeze(0);
            const auto n = x.inputs.to(device).unsqueeze(0);
            auto y = torch::randn({ 1, 1, ids.size(1) }, n.options());
            for (int i = 0; i < kDraws; i++)
                y = y + model->forward(y, ids, n, torch::full({ 1 }, (i + 0.0f) / kDraws, n.options())) / kDraws;
            y = y * model->spread.view({ 1, 1, 1 }) + model->mean.view({ 1, 1, 1 });
            const auto flat = y.contiguous().view({ -1 }).to(torch::kCPU);
            const int32_t count = static_cast<int32_t>(flat.size(0));
            f.write(reinterpret_cast<const char*>(&count), 4);
            f.write(reinterpret_cast<const char*>(flat.data_ptr<float>()), count * 4);
        }
        return 0;
    }
}

int main(int argc, char** argv)
{
    try
    {
        const std::string what = argc > 1 ? argv[1] : "";
        if (what == "check")
        {
            std::printf("graphics card: %s\n", torch::cuda::is_available() ? "yes" : "no");
            const auto device = best();
            auto x = torch::randn({ 1024, 1024 }, device);
            std::printf("a sum on it: %.3f\n", torch::mm(x, x).abs().mean().item<float>());
            return torch::cuda::is_available() ? 0 : 2;
        }
        if (what == "train" && argc >= 4) return train(argv[2], argv[3], argc > 4 ? std::stoi(argv[4]) : 30000, argc > 5 ? argv[5] : "");
        if (what == "sharpen" && argc >= 5) return sharpen(argv[2], argv[3], argv[4], argc > 5 ? std::stoi(argv[5]) : 30000);
        if (what == "sing" && (argc == 5 || argc == 6)) return sing(argv[2], argv[3], argv[4], argc == 6 ? argv[5] : "");
        if (what == "curve" && argc >= 4) return curve(argv[2], argv[3], argc > 4 ? std::stoi(argv[4]) : 20000);
        if (what == "draw" && argc == 5) return draw(argv[2], argv[3], argv[4]);
        std::fprintf(stderr, "voice-trainer train data.bin model.pt [steps [start.pt]] | sharpen data.bin model.pt sharp.pt [steps] | sing model.pt features.bin mel.bin [sharp.pt] | curve data.bin model.pt [steps] | draw model.pt features.bin curve.bin | check\n");
        return 1;
    }
    catch (const std::exception& e)
    {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
