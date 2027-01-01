#include "stdafx.h"

#include <condition_variable>
#include <thread>

#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include <Utils/ParallelAnimation.h>

namespace {
    enum Kind : uint8_t { Rotation, Vector, KindCount };

    typedef void(__cdecl* Sample_pt)(const void* track, uint32_t count, uint32_t time, float* out);
    Sample_pt sample_func[KindCount]{}, sample_ret[KindCount]{};

    struct Asset;

    struct AssetVTable {
        Asset*(__fastcall* Destruct)(Asset* asset, uint32_t edx, uint32_t flags);
    };

    struct Asset {
        AssetVTable* vtable;
    };

    struct AnimatedModel {
        uint32_t h0000[2];
        Asset* geometry;
        Asset* anim_data;
        uint32_t h0010[0x16];
        int32_t time;
    };
    static_assert(offsetof(AnimatedModel, time) == 0x68);

    typedef void(__fastcall* Evaluate_pt)(AnimatedModel* model, uint32_t edx, float weight);
    Evaluate_pt Evaluate_Func = nullptr, Evaluate_Ret = nullptr;

    typedef Asset*(__fastcall* Destruct_pt)(Asset* asset, uint32_t edx, uint32_t flags);
    Destruct_pt anim_destruct_func = nullptr, anim_destruct_ret = nullptr;
    Destruct_pt geometry_destruct_func = nullptr, geometry_destruct_ret = nullptr;

    struct Read {
        const void* track;
        uint32_t count;
        uint32_t time;
        Kind kind;
        bool held;
    };

    struct Job {
        Read read;
        float out[4];
        std::atomic<bool> done;
    };

    struct Segment {
        uint32_t first;
        uint32_t count;
        int32_t time;
    };

    constexpr uint32_t kMaxReads = 1 << 16;
    constexpr uint32_t kChunk = 64;
    constexpr int32_t kMaxFrameDelta = 100000;

    std::unique_ptr<Job[]> jobs;
    std::vector<Read> previous_reads, reads;
    std::unordered_map<const AnimatedModel*, Segment> previous_segments, segments;

    std::vector<std::thread> workers;
    std::mutex wake_lock;
    std::condition_variable wake;
    std::atomic<uint32_t> next_job = 0, job_count = 0, active_workers = 0, releases = 0;
    uint32_t generation = 0;
    uint16_t control_word = 0;
    bool quit = false;

    bool enabled = false, dispatched = false;
    uint32_t releases_seen = 0;
    int32_t delta_candidate = 0;
    uint32_t cursor = 0, cursor_end = 0;
    DWORD evaluating_thread = 0;

    size_t OutputBytes(const Kind kind) { return kind == Rotation ? sizeof(float[4]) : sizeof(float[3]); }

    void Work()
    {
        uint32_t seen = 0;
        for (;;) {
            uint16_t control;
            {
                std::unique_lock lock(wake_lock);
                wake.wait(lock, [&] { return quit || generation != seen; });
                if (quit) return;
                seen = generation;
                control = control_word;
                ++active_workers;
            }
            // The samplers are x87 code, so only the game thread's precision gives its results.
            asm volatile("fldcw %0" : : "m"(control));
            for (;;) {
                const auto first = next_job.fetch_add(kChunk);
                const auto count = job_count.load();
                if (first >= count) break;
                for (auto i = first; i < std::min(first + kChunk, count); ++i) {
                    auto& job = jobs[i];
                    sample_ret[job.read.kind](job.read.track, job.read.count, job.read.time, job.out);
                    job.done.store(true, std::memory_order_release);
                }
            }
            --active_workers;
        }
    }

    void WaitForWorkers()
    {
        while (active_workers.load())
            _mm_pause();
    }

    void Drain()
    {
        {
            std::lock_guard lock(wake_lock);
            next_job = job_count.load();
        }
        WaitForWorkers();
    }

    void Forget()
    {
        previous_reads.clear();
        previous_segments.clear();
        reads.clear();
        segments.clear();
    }

    void Dispatch(const int32_t delta)
    {
        {
            std::lock_guard lock(wake_lock);
            if (releases != releases_seen) return;
            const auto count = static_cast<uint32_t>(previous_reads.size());
            for (uint32_t i = 0; i < count; ++i) {
                jobs[i].read = previous_reads[i];
                if (!jobs[i].read.held) jobs[i].read.time += delta;
                jobs[i].done.store(false, std::memory_order_relaxed);
            }
            asm volatile("fnstcw %0" : "=m"(control_word));
            job_count = count;
            next_job = 0;
            ++generation;
        }
        dispatched = true;
        wake.notify_all();
    }

    // Both assets free the keyframes the workers read, and the game frees them only through these.
    Asset* Release(const Destruct_pt destruct, Asset* asset, const uint32_t edx, const uint32_t flags)
    {
        {
            std::lock_guard lock(wake_lock);
            ++releases;
            next_job = job_count.load();
        }
        WaitForWorkers();
        return destruct(asset, edx, flags);
    }

    Asset* __fastcall OnAnimDestruct(Asset* asset, const uint32_t edx, const uint32_t flags)
    {
        GW::Hook::EnterHook();
        const auto result = Release(anim_destruct_ret, asset, edx, flags);
        GW::Hook::LeaveHook();
        return result;
    }

    Asset* __fastcall OnGeometryDestruct(Asset* asset, const uint32_t edx, const uint32_t flags)
    {
        GW::Hook::EnterHook();
        const auto result = Release(geometry_destruct_ret, asset, edx, flags);
        GW::Hook::LeaveHook();
        return result;
    }

    bool HookDestructor(const Asset* asset, Destruct_pt& func, Destruct_pt& ret, const Destruct_pt detour)
    {
        if (func) return true;
        if (!(asset && asset->vtable && asset->vtable->Destruct)) return false;
        func = asset->vtable->Destruct;
        if (GW::Hook::CreateHook((void**)&func, detour, (void**)&ret) != 0) {
            func = nullptr;
            return false;
        }
        GW::Hook::EnableHooks(func);
        return true;
    }

    void Sample(const Kind kind, const void* track, const uint32_t count, const uint32_t time, float* out)
    {
        if (evaluating_thread != GetCurrentThreadId()) {
            sample_ret[kind](track, count, time, out);
            return;
        }
        auto held = false;
        auto prepared = false;
        if (cursor < cursor_end) {
            const auto& previous = previous_reads[cursor];
            held = previous.track == track && previous.time == time;
            if (dispatched && releases.load(std::memory_order_relaxed) == releases_seen) {
                const auto& job = jobs[cursor];
                prepared = job.done.load(std::memory_order_acquire) && job.read.track == track && job.read.time == time && job.read.count == count && job.read.kind == kind;
                if (prepared) memcpy(out, job.out, OutputBytes(kind));
            }
            ++cursor;
        }
        if (!prepared) sample_ret[kind](track, count, time, out);
        if (reads.size() < kMaxReads) reads.push_back({track, count, time, kind, held});
    }

    void __cdecl OnSampleRotation(const void* track, const uint32_t count, const uint32_t time, float* out)
    {
        GW::Hook::EnterHook();
        Sample(Rotation, track, count, time, out);
        GW::Hook::LeaveHook();
    }

    void __cdecl OnSampleVector(const void* track, const uint32_t count, const uint32_t time, float* out)
    {
        GW::Hook::EnterHook();
        Sample(Vector, track, count, time, out);
        GW::Hook::LeaveHook();
    }

    void __fastcall OnEvaluate(AnimatedModel* model, const uint32_t edx, const float weight)
    {
        GW::Hook::EnterHook();
        if (!(enabled && HookDestructor(model->anim_data, anim_destruct_func, anim_destruct_ret, OnAnimDestruct) && HookDestructor(model->geometry, geometry_destruct_func, geometry_destruct_ret, OnGeometryDestruct))) {
            Evaluate_Ret(model, edx, weight);
            GW::Hook::LeaveHook();
            return;
        }
        cursor = cursor_end = 0;
        if (const auto found = previous_segments.find(model); found != previous_segments.end()) {
            const auto& segment = found->second;
            cursor = segment.first;
            cursor_end = std::min(segment.first + segment.count, static_cast<uint32_t>(previous_reads.size()));
            const auto delta = model->time - segment.time;
            if (!dispatched && delta > 0 && delta <= kMaxFrameDelta) {
                // Looping and paused animations do not show the frame's time step, so wait for two models that agree.
                if (delta == delta_candidate) Dispatch(delta);
                delta_candidate = delta;
            }
        }
        const auto first = static_cast<uint32_t>(reads.size());
        evaluating_thread = GetCurrentThreadId();
        Evaluate_Ret(model, edx, weight);
        evaluating_thread = 0;
        segments[model] = {first, static_cast<uint32_t>(reads.size()) - first, model->time};
        GW::Hook::LeaveHook();
    }

    bool SamplesLikeAKeyframeReader(const Sample_pt sample, const Kind kind)
    {
        struct {
            uint32_t times[2] = {0, 10};
            float values[8]{};
        } track;
        float expected[4]{}, actual[4]{};
        if (kind == Rotation) {
            track.values[3] = track.values[7] = expected[3] = 1.f;
        }
        else {
            constexpr float values[6] = {1.f, 2.f, 3.f, 3.f, 4.f, 5.f};
            memcpy(track.values, values, sizeof(values));
            expected[0] = 2.f, expected[1] = 3.f, expected[2] = 4.f;
        }
        sample(&track, 2, 5, actual);
        return memcmp(expected, actual, OutputBytes(kind)) == 0;
    }
}

void ParallelAnimation::CreateHooks()
{
    const auto assertion = GW::Scanner::FindAssertion("MdlAnim.cpp", "skel1&&skel2", 0, 0);
    if (assertion) Evaluate_Func = (Evaluate_pt)GW::Scanner::ToFunctionStart(assertion, 0x200);

    // Neither sampler asserts; each pattern is the only place the game pushes that key size in this shape.
    constexpr const char* patterns[KindCount] = {"\x6a\x10\x8d\x56\x10", "\x6a\x0c\x8d\x34\x8f"};
    for (auto kind = 0; kind < KindCount; ++kind) {
        const auto found = GW::Scanner::Find(patterns[kind], "xxxxx");
        const auto start = found ? (Sample_pt)GW::Scanner::ToFunctionStart(found, 0x40) : nullptr;
        if (start && SamplesLikeAKeyframeReader(start, static_cast<Kind>(kind))) sample_func[kind] = start;
        SCAN_ASSERT(sample_func[kind]);
    }
    SCAN_ASSERT(Evaluate_Func);
    if (!(Evaluate_Func && sample_func[Rotation] && sample_func[Vector])) return;

    GW::Hook::CreateHook((void**)&sample_func[Rotation], OnSampleRotation, (void**)&sample_ret[Rotation]);
    GW::Hook::CreateHook((void**)&sample_func[Vector], OnSampleVector, (void**)&sample_ret[Vector]);
    GW::Hook::CreateHook((void**)&Evaluate_Func, OnEvaluate, (void**)&Evaluate_Ret);
}

void ParallelAnimation::Initialize()
{
    const auto cores = std::thread::hardware_concurrency();
    if (cores < 4 || !(Evaluate_Func && sample_func[Rotation] && sample_func[Vector])) return;

    jobs = std::make_unique<Job[]>(kMaxReads);
    reads.reserve(kMaxReads);
    previous_reads.reserve(kMaxReads);
    quit = false;
    for (auto i = 0u; i < std::min(cores - 2, 3u); ++i)
        workers.emplace_back(Work);
    GW::Hook::EnableHooks(sample_func[Rotation]);
    GW::Hook::EnableHooks(sample_func[Vector]);
    GW::Hook::EnableHooks(Evaluate_Func);
}

void ParallelAnimation::Terminate()
{
    enabled = false;
    Drain();
    if (Evaluate_Func) GW::Hook::RemoveHook(Evaluate_Func);
    {
        std::lock_guard lock(wake_lock);
        quit = true;
    }
    wake.notify_all();
    for (auto& worker : workers)
        worker.join();
    workers.clear();
    for (auto& func : sample_func) {
        if (func) GW::Hook::RemoveHook(func);
        func = nullptr;
    }
    for (auto destruct : {&anim_destruct_func, &geometry_destruct_func}) {
        if (*destruct) GW::Hook::RemoveHook(*destruct);
        *destruct = nullptr;
    }
    Evaluate_Func = nullptr;
    Forget();
}

void ParallelAnimation::NewFrame(const bool enable)
{
    enabled = enable && !workers.empty();
    Drain();
    previous_reads.swap(reads);
    previous_segments.swap(segments);
    reads.clear();
    segments.clear();
    if (!enabled || releases != releases_seen) Forget();
    releases_seen = releases;
    dispatched = false;
    delta_candidate = 0;
}
